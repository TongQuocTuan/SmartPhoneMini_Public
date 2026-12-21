// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Dich vu phat nhac nen: WAV (PCM thang) + MP3 (esp_audio_codec). Task rieng, stack PSRAM.
// Task khong bao gio ghi flash/NVS/SPIFFS. Moi lan doc /sdcard mo-doc-dong trong sdcard_io_begin/end
// (khong giu FILE* qua the rut).
#include "sys/player.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "decoder/esp_audio_dec.h"
#include "decoder/impl/esp_mp3_dec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "sys/audio.h"
#include "sys/media.h"
#include "sys/sdcard.h"

static const char *TAG = "player";

#define OWNER          "music"
#define MAX_LISTENERS  4
#define CHUNK          16384
#define WRITE_CHUNK    4096
#define HEAD_WAV       4096
#define HEAD_ID3       65536
#define MP3_IN         (CHUNK + 4096)
#define MP3_OUT_INIT   4608
#define MP3_REFILL_AT  2048
#define MP3_BAD_MAX    65536
#define SEEK_NONE      0xFFFFFFFFu
#define PATH_MAX_LEN   192
#define PREEMPT_WAIT_MS 2000

enum { PR_OK = 0, PR_END, PR_ERR, PR_NEXT, PR_PREV, PR_STOP, PR_PREEMPT, PR_NEWLIST, PR_CARD };

// --- Trang thai dung chung (bao ve boi s_mtx) ---
static SemaphoreHandle_t s_mtx;
static SemaphoreHandle_t s_lmtx;
static SemaphoreHandle_t s_ack;       // cb nhuong quyen cho task xac nhan da roi audio_*
static TaskHandle_t s_task;
static player_state_t s_state = PLAYER_STOPPED;
static uint32_t s_pos_ms, s_dur_ms;
static char s_title[64], s_artist[48];
static const char *s_err = "";
static bool s_shuffle;
static uint8_t s_repeat;
static player_listener_t s_listeners[MAX_LISTENERS];
static volatile bool s_dirty;         // co thay doi chua giao cho UI (UI co the hoi bang player_take_dirty)
static volatile bool s_cur_sd;        // bai dang phat nam tren /sdcard
static uint32_t t_written;            // byte PCM da ghi cua bai hien tai

// Danh sach cho task nhan (dat boi player_play_list)
static char **s_pend_paths;
static int s_pend_n, s_pend_start;

// Co lenh (dat boi API/cb, task tieu thu)
static volatile bool s_newlist, s_stop, s_next, s_prev, s_pause, s_preempt, s_cardgone, s_shuf_dirty;
static volatile uint32_t s_seek = SEEK_NONE;

// --- Bien rieng cua task ---
static char **t_paths;
static int t_n;
static playlist_t t_pl;
static bool t_owned;
static uint32_t t_rate;
static uint8_t t_ch;
static bool t_out_open;

static bool is_sd(const char *p)
{
    return strncmp(p, SDCARD_ROOT, strlen(SDCARD_ROOT)) == 0;
}

static void *psram_alloc(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}

static void free_paths(char **p, int n)
{
    if (p) {
        for (int i = 0; i < n; i++) {
            free(p[i]);
        }
        free(p);
    }
}

// --- Thong bao listener (task LVGL) ---
static void notify_async(void *arg)
{
    (void)arg;
    s_dirty = false;
    player_listener_t copy[MAX_LISTENERS];
    xSemaphoreTake(s_lmtx, portMAX_DELAY);
    memcpy(copy, s_listeners, sizeof(copy));
    xSemaphoreGive(s_lmtx);
    for (int i = 0; i < MAX_LISTENERS; i++) {
        if (copy[i]) {
            copy[i]();
        }
    }
}

// Danh dau thay doi; giao qua lv_async_call neu lay duoc khoa LVGL NGAY (1 ms, khong cho trong task am
// thanh: cho lau lam I2S DMA het du lieu). Khong lay duoc -> s_dirty van bat, UI timer hoi lai bang
// player_take_dirty().
static void notify(void)
{
    s_dirty = true;
    if (lvgl_port_lock(1)) {
        lv_async_call(notify_async, NULL);
        lvgl_port_unlock();
    }
}

bool player_take_dirty(void)
{
    bool d = s_dirty;
    s_dirty = false;
    return d;
}

static void set_state(player_state_t st)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool ch = s_state != st;
    s_state = st;
    xSemaphoreGive(s_mtx);
    if (ch) {
        notify();
    }
}

static void set_error(const char *e)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_err = e;
    xSemaphoreGive(s_mtx);
}

static void set_pos(uint32_t ms)
{
    s_pos_ms = ms;
}

// --- Doc file ---
// >= 0: so byte doc duoc; -1: loi; -2: the nho da rut
static int read_at(const char *path, uint32_t off, void *buf, size_t n)
{
    bool sd = is_sd(path);
    if (sd && !sdcard_io_begin()) {
        return -2;
    }
    int ret = -1;
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        if (lseek(fd, (off_t)off, SEEK_SET) == (off_t)off) {
            ret = read(fd, buf, n);
        }
        close(fd);
    }
    if (sd) {
        sdcard_io_end();
    }
    return ret;
}

static int file_size(const char *path, uint32_t *size)
{
    bool sd = is_sd(path);
    if (sd && !sdcard_io_begin()) {
        return -2;
    }
    struct stat st;
    int ret = stat(path, &st);
    if (sd) {
        sdcard_io_end();
    }
    if (ret != 0) {
        return -1;
    }
    *size = (uint32_t)st.st_size;
    return 0;
}

// --- Lenh ---
static int poll_flags(void)
{
    if (s_preempt) {
        return PR_PREEMPT;
    }
    if (s_newlist) {
        return PR_NEWLIST;
    }
    if (s_stop) {
        return PR_STOP;
    }
    if (s_cardgone) {
        return PR_CARD;
    }
    if (s_next) {
        return PR_NEXT;
    }
    if (s_prev) {
        return PR_PREV;
    }
    return PR_OK;
}

static esp_err_t out_open(uint32_t rate, uint8_t ch)
{
    t_rate = rate;
    t_ch = ch;
    esp_err_t e = audio_open(OWNER, rate, ch);
    t_out_open = e == ESP_OK;
    return e;
}

// Tam dung: tat ampli, giu quyen; tra ve khi het tam dung hoac co lenh khac
static void do_pause(void)
{
    audio_close(OWNER);
    t_out_open = false;
    set_state(PLAYER_PAUSED);
    while (s_pause && poll_flags() == PR_OK) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
    }
    s_pause = false;
    int pf = poll_flags();
    if (pf == PR_OK) {
        if (t_rate) {
            out_open(t_rate, t_ch);
        }
        set_state(PLAYER_PLAYING);
    } else if (pf == PR_NEXT || pf == PR_PREV) {
        set_state(PLAYER_PLAYING);   // bai ke tu mo luong
    }
}

// 0 = tiep tuc; khac 0 = ket thuc bai theo ma R_*
static int poll(void)
{
    if (s_pause && poll_flags() == PR_OK) {
        do_pause();
    }
    return poll_flags();
}

static uint32_t take_seek(void)
{
    uint32_t v = s_seek;
    s_seek = SEEK_NONE;
    return v;
}

// Ghi PCM theo tung doan nho de phan ung nhanh voi lenh
static int out_write(const uint8_t *pcm, size_t bytes)
{
    while (bytes) {
        int r = poll();
        if (r) {
            return r;
        }
        size_t n = bytes > WRITE_CHUNK ? WRITE_CHUNK : bytes;
        if (audio_write(OWNER, (const int16_t *)pcm, n, 1000) != ESP_OK) {
            return s_preempt ? PR_PREEMPT : PR_ERR;
        }
        pcm += n;
        bytes -= n;
        t_written += (uint32_t)n;
    }
    return PR_OK;
}

static void set_meta(const char *title, const char *artist, uint32_t dur)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    snprintf(s_title, sizeof(s_title), "%s", title);
    snprintf(s_artist, sizeof(s_artist), "%s", artist);
    s_dur_ms = dur;
    s_pos_ms = 0;
    xSemaphoreGive(s_mtx);
}

static void stem_of(const char *path, char *out, size_t n)
{
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    snprintf(out, n, "%s", b);
    char *dot = strrchr(out, '.');
    if (dot && dot != out) {
        *dot = '\0';
    }
}

// --- WAV ---
static int play_wav(const char *path, uint32_t fsize)
{
    uint8_t *head = psram_alloc(HEAD_WAV);
    uint8_t *buf = psram_alloc(CHUNK);
    int ret = PR_ERR;
    if (!head || !buf) {
        set_error("Out of memory");
        goto done;
    }
    int hl = read_at(path, 0, head, HEAD_WAV);
    if (hl == -2) {
        ret = PR_CARD;
        goto done;
    }
    wav_info_t w;
    if (hl < 0 || wav_parse(head, (size_t)hl, &w) != ESP_OK) {
        set_error(hl < 0 ? "Cannot open file" : "Unsupported file");
        goto done;
    }
    uint32_t block = (uint32_t)w.channels * 2;
    uint32_t avail = fsize > w.data_off ? fsize - w.data_off : 0;
    uint32_t len = w.data_len;
    if (len == 0 || len == 0xFFFFFFFFu || len > avail) {
        len = avail;
    }
    len -= len % block;
    if (len == 0) {
        set_error("Unsupported file");
        goto done;
    }
    char title[64];
    stem_of(path, title, sizeof(title));
    uint32_t dur = (uint32_t)((uint64_t)len * 1000 / ((uint64_t)w.rate * block));
    set_meta(title, "", dur);
    if (out_open(w.rate, w.channels) != ESP_OK) {
        set_error(s_preempt ? "" : "Audio output error");
        ret = s_preempt ? PR_PREEMPT : PR_ERR;
        goto done;
    }
    set_error("");
    notify();
    uint32_t off = 0;
    for (;;) {
        int r = poll();
        if (r) {
            ret = r;
            goto done;
        }
        uint32_t sk = take_seek();
        if (sk != SEEK_NONE) {
            uint64_t o = (uint64_t)sk * w.rate / 1000 * block;
            off = o > len ? len : (uint32_t)o;
            set_pos(sk > dur ? dur : sk);
        }
        if (off >= len) {
            ret = PR_END;
            goto done;
        }
        uint32_t n = len - off;
        if (n > CHUNK) {
            n = CHUNK;
        }
        int got = read_at(path, w.data_off + off, buf, n);
        if (got == -2) {
            ret = PR_CARD;
            goto done;
        }
        if (got < 0) {
            set_error("Cannot read file");
            goto done;
        }
        got -= got % (int)block;
        if (got == 0) {
            ret = PR_END;   // file cut ngan hon khai bao
            goto done;
        }
        for (int done_b = 0; done_b < got; done_b += WRITE_CHUNK) {
            int piece = got - done_b > WRITE_CHUNK ? WRITE_CHUNK : got - done_b;
            r = out_write(buf + done_b, (size_t)piece);
            if (r) {
                ret = r;
                goto done;
            }
            off += (uint32_t)piece;
            set_pos((uint32_t)((uint64_t)(off / block) * 1000 / w.rate));
        }
    }
done:
    free(head);
    free(buf);
    return ret;
}

// --- MP3 ---
static const uint16_t k_br1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
static const uint16_t k_br2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};

typedef struct {
    uint32_t rate, bitrate;   // bitrate bps
    uint8_t ch;
    uint16_t spf;             // sample moi frame
    uint32_t frame_len;
    uint8_t side;             // offset tag Xing sau header 4 byte
} mp3_hdr_t;

static bool mp3_hdr(const uint8_t *p, mp3_hdr_t *h)
{
    if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0) {
        return false;
    }
    int ver = (p[1] >> 3) & 3;   // 0 = 2.5, 1 = reserved, 2 = MPEG2, 3 = MPEG1
    int layer = (p[1] >> 1) & 3;
    int bi = p[2] >> 4;
    int si = (p[2] >> 2) & 3;
    if (ver == 1 || layer != 1 || bi == 0 || bi == 15 || si == 3) {
        return false;
    }
    static const uint32_t r1[3] = {44100, 48000, 32000};
    uint32_t rate = r1[si];
    if (ver == 2) {
        rate /= 2;
    } else if (ver == 0) {
        rate /= 4;
    }
    bool m1 = ver == 3;
    h->rate = rate;
    h->bitrate = (uint32_t)(m1 ? k_br1[bi] : k_br2[bi]) * 1000;
    h->ch = ((p[3] >> 6) == 3) ? 1 : 2;
    h->spf = m1 ? 1152 : 576;
    h->frame_len = (m1 ? 144u : 72u) * h->bitrate / rate + ((p[2] >> 1) & 1);
    h->side = m1 ? (h->ch == 1 ? 17 : 32) : (h->ch == 1 ? 9 : 17);
    return h->frame_len >= 24;
}

// Vi tri frame hop le dau tien (xac nhan bang header ke tiep neu co trong buffer), -1 neu khong co
static int mp3_find(const uint8_t *b, size_t len, mp3_hdr_t *out)
{
    for (size_t i = 0; i + 4 <= len; i++) {
        mp3_hdr_t h;
        if (b[i] != 0xFF || !mp3_hdr(b + i, &h)) {
            continue;
        }
        size_t nx = i + h.frame_len;
        if (nx + 4 <= len) {
            mp3_hdr_t h2;
            if (!mp3_hdr(b + nx, &h2) || h2.rate != h.rate) {
                continue;
            }
        } else if (nx < len) {
            continue;   // cat o giua header ke tiep: doi them du lieu
        }
        if (out) {
            *out = h;
        }
        return (int)i;
    }
    return -1;
}

// Thoi luong (ms): Xing/Info neu co, khong thi CBR theo bitrate frame dau; 0 neu khong biet
static uint32_t mp3_duration(const uint8_t *b, size_t len, const mp3_hdr_t *h, uint32_t audio_bytes)
{
    size_t x = 4 + h->side;
    if (x + 12 <= len && (!memcmp(b + x, "Xing", 4) || !memcmp(b + x, "Info", 4)) && (b[x + 7] & 1)) {
        uint32_t frames = ((uint32_t)b[x + 8] << 24) | ((uint32_t)b[x + 9] << 16) | ((uint32_t)b[x + 10] << 8) | b[x + 11];
        if (frames) {
            return (uint32_t)((uint64_t)frames * h->spf * 1000 / h->rate);
        }
    }
    if (h->bitrate) {
        return (uint32_t)((uint64_t)audio_bytes * 8 * 1000 / h->bitrate);
    }
    return 0;
}

static esp_audio_dec_handle_t mp3_open(void)
{
    static bool reg;
    if (!reg) {
        esp_mp3_dec_register();   // ALREADY_EXIST la binh thuong
        reg = true;
    }
    esp_audio_dec_cfg_t cfg = {.type = ESP_AUDIO_TYPE_MP3};
    esp_audio_dec_handle_t h = NULL;
    if (esp_audio_dec_open(&cfg, &h) != ESP_AUDIO_ERR_OK) {
        return NULL;
    }
    return h;
}

static int play_mp3(const char *path, uint32_t fsize)
{
    int ret = PR_ERR;
    uint8_t *head = psram_alloc(HEAD_ID3);
    uint8_t *in = psram_alloc(MP3_IN);
    uint32_t out_sz = MP3_OUT_INIT;
    uint8_t *out = psram_alloc(out_sz);
    esp_audio_dec_handle_t dec = NULL;
    if (!head || !in || !out) {
        set_error("Out of memory");
        goto done;
    }
    // ID3v2 (tag co the lon vi anh bia: chi doc toi 64 KB)
    size_t hl = 0;
    size_t want = 10;   // truoc het chi doc header 10 byte; co tag moi doc tiep toi het tag (toi da 64 KB)
    while (hl < want) {
        size_t ask = want - hl > CHUNK ? CHUNK : want - hl;
        int g = read_at(path, (uint32_t)hl, head + hl, ask);
        if (g == -2) {
            ret = PR_CARD;
            goto done;
        }
        if (g < 0) {
            set_error("Cannot open file");
            goto done;
        }
        hl += (size_t)g;
        if (hl >= 10 && want == 10 && !memcmp(head, "ID3", 3)) {
            size_t sz = ((size_t)(head[6] & 0x7F) << 21) | ((size_t)(head[7] & 0x7F) << 14) |
                        ((size_t)(head[8] & 0x7F) << 7) | (head[9] & 0x7F);
            want = 10 + sz + ((head[5] & 0x10) ? 10 : 0);
            if (want > HEAD_ID3) {
                want = HEAD_ID3;
            }
            if (want < hl) {
                want = hl;
            }
        }
        if ((size_t)g < ask) {
            break;
        }
    }
    id3_info_t id;
    id3_parse(head, hl, &id);
    uint32_t audio_start = id.tag_len;
    if (audio_start >= fsize) {
        set_error("Unsupported file");
        goto done;
    }
    free(head);
    head = NULL;
    dec = mp3_open();
    if (!dec) {
        set_error("Decoder error");
        goto done;
    }

    uint32_t fpos = audio_start, inpos = 0, inlen = 0;
    bool eof = false, need_sync = true, got_frame = false, probed = false;
    uint32_t bad_run = 0, base_ms = 0;
    uint64_t played = 0;
    uint32_t dur = 0;
    uint32_t rate = 0;
    uint8_t ch = 0;

    for (;;) {
        int r = poll();
        if (r) {
            ret = r;
            goto done;
        }
        uint32_t sk = take_seek();
        if (sk != SEEK_NONE && probed && dur) {
            if (sk >= dur) {
                ret = PR_END;
                goto done;
            }
            fpos = audio_start + (uint32_t)((uint64_t)sk * (fsize - audio_start) / dur);
            inpos = inlen = 0;
            eof = false;
            need_sync = true;
            base_ms = sk;
            played = 0;
            esp_audio_dec_reset(dec);
            set_pos(sk);
        }
        if (inlen - inpos < MP3_REFILL_AT && !eof) {
            uint32_t rem = inlen - inpos;
            memmove(in, in + inpos, rem);
            inpos = 0;
            inlen = rem;
            uint32_t want = MP3_IN - inlen;
            if (want > CHUNK) {
                want = CHUNK;
            }
            int g = read_at(path, fpos, in + inlen, want);
            if (g == -2) {
                ret = PR_CARD;
                goto done;
            }
            if (g < 0) {
                set_error("Cannot read file");
                goto done;
            }
            if (g == 0) {
                eof = true;
            }
            fpos += (uint32_t)g;
            inlen += (uint32_t)g;
        }
        if (need_sync) {
            mp3_hdr_t h;
            int at = mp3_find(in + inpos, inlen - inpos, &h);
            if (at < 0) {
                if (eof) {
                    break;
                }
                // giu lai 3 byte cuoi (co the la dau header)
                uint32_t keep = (inlen - inpos > 3) ? inlen - 3 : inpos;
                bad_run += keep - inpos + 1;
                inpos = keep;
                if (bad_run > MP3_BAD_MAX) {
                    set_error("Unsupported file");
                    goto done;
                }
                continue;
            }
            inpos += (uint32_t)at;
            need_sync = false;
            if (!probed) {
                probed = true;
                uint32_t abytes = fsize - audio_start;
                dur = mp3_duration(in + inpos, inlen - inpos, &h, abytes);
                char title[64];
                stem_of(path, title, sizeof(title));
                set_meta(id.title[0] ? id.title : title, id.artist, dur);
                set_error("");
                notify();
            }
        }
        if (inpos >= inlen) {
            if (eof) {
                break;
            }
            continue;
        }
        esp_audio_dec_in_raw_t raw = {.buffer = in + inpos, .len = inlen - inpos};
        esp_audio_dec_out_frame_t fr = {.buffer = out, .len = out_sz};
        esp_audio_err_t e = esp_audio_dec_process(dec, &raw, &fr);
        if (e == ESP_AUDIO_ERR_OK) {
            inpos += raw.consumed;
            if (fr.decoded_size > 0) {
                if (!got_frame) {
                    esp_audio_dec_info_t info;
                    if (esp_audio_dec_get_info(dec, &info) != ESP_AUDIO_ERR_OK || info.channel < 1 || info.channel > 2) {
                        set_error("Unsupported file");
                        goto done;
                    }
                    rate = info.sample_rate;
                    ch = info.channel;
                    if (out_open(rate, ch) != ESP_OK) {
                        set_error(s_preempt ? "" : "Audio output error");
                        ret = s_preempt ? PR_PREEMPT : PR_ERR;
                        goto done;
                    }
                    got_frame = true;
                }
                bad_run = 0;
                r = out_write(out, fr.decoded_size);
                if (r) {
                    ret = r;
                    goto done;
                }
                played += fr.decoded_size / (2u * ch);
                set_pos(base_ms + (uint32_t)(played * 1000 / rate));
            } else if (raw.consumed == 0) {
                inpos++;
            }
        } else if (e == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
            uint32_t ns = fr.needed_size;
            if (ns <= out_sz || ns > 32768) {
                set_error("Unsupported file");
                goto done;
            }
            uint8_t *nb = psram_alloc(ns);
            if (!nb) {
                set_error("Out of memory");
                goto done;
            }
            free(out);
            out = nb;
            out_sz = ns;
        } else if (e == ESP_AUDIO_ERR_DATA_LACK) {
            if (eof) {
                break;
            }
            if (inpos == 0 && inlen >= MP3_IN) {
                inpos++;   // buffer day ma van thieu: header gia
                need_sync = true;
            } else {
                // het du lieu trong buffer: ep nap them
                if (inlen - inpos >= MP3_REFILL_AT) {
                    uint32_t rem = inlen - inpos;
                    memmove(in, in + inpos, rem);
                    inpos = 0;
                    inlen = rem;
                    uint32_t want = MP3_IN - inlen;
                    int g = read_at(path, fpos, in + inlen, want > CHUNK ? CHUNK : want);
                    if (g == -2) {
                        ret = PR_CARD;
                        goto done;
                    }
                    if (g <= 0) {
                        eof = true;
                    } else {
                        fpos += (uint32_t)g;
                        inlen += (uint32_t)g;
                    }
                }
            }
        } else {
            // Frame hong: bo qua va tim lai dong bo
            uint32_t skip = raw.consumed ? raw.consumed : 1;
            inpos += skip;
            bad_run += skip;
            need_sync = true;
            if (bad_run > MP3_BAD_MAX) {
                set_error("Unsupported file");
                goto done;
            }
        }
    }
    if (!got_frame) {
        set_error("Unsupported file");
        goto done;
    }
    ret = PR_END;
done:
    if (dec) {
        esp_audio_dec_close(dec);
    }
    free(head);
    free(in);
    free(out);
    return ret;
}

static int play_track(const char *path)
{
    uint32_t fsize = 0;
    int fr = file_size(path, &fsize);
    if (fr == -2) {
        return PR_CARD;
    }
    if (fr != 0) {
        set_error("Cannot open file");
        return PR_ERR;
    }
    media_kind_t k = media_kind_of(path);
    if (k == MEDIA_WAV) {
        return play_wav(path, fsize);
    }
    if (k == MEDIA_MP3) {
        return play_mp3(path, fsize);
    }
    set_error("Unsupported file");
    return PR_ERR;
}

// --- Vong chinh cua task ---
static void stop_all(const char *err)
{
    if (t_owned) {
        audio_close(OWNER);
        audio_release(OWNER);
        t_owned = false;
    }
    t_out_open = false;
    t_rate = 0;
    pl_free(&t_pl);
    free_paths(t_paths, t_n);
    t_paths = NULL;
    t_n = 0;
    s_cur_sd = false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (err) {
        s_err = err;
    }
    bool pending = s_newlist;
    if (!pending) {
        s_state = PLAYER_STOPPED;
        s_stop = s_next = s_prev = s_pause = s_cardgone = false;   // lenh sau play_list moi con giu
        s_seek = SEEK_NONE;
    }
    xSemaphoreGive(s_mtx);
    if (!pending) {
        notify();
    }
}

// Chu moi cho di: ack truoc roi moi thong bao (tranh ket voi task LVGL dang cho cb)
static void do_preempt(void)
{
    t_out_open = false;
    t_owned = false;   // cb tu audio_release
    t_rate = 0;
    pl_free(&t_pl);
    free_paths(t_paths, t_n);
    t_paths = NULL;
    t_n = 0;
    s_cur_sd = false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (!s_newlist) {
        s_state = PLAYER_STOPPED;
        s_stop = s_next = s_prev = s_pause = s_cardgone = false;
        s_seek = SEEK_NONE;
    }
    xSemaphoreGive(s_mtx);
    s_preempt = false;
    xSemaphoreGive(s_ack);
    notify();
}

static void preempt_cb(void *ctx)
{
    (void)ctx;
    xSemaphoreTake(s_ack, 0);
    s_preempt = true;
    // Danh sach dang cho (play_list truoc luc nay) bi huy: khong duoc gianh lai audio tu chu moi
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_newlist) {
        free_paths(s_pend_paths, s_pend_n);
        s_pend_paths = NULL;
        s_pend_n = 0;
        s_newlist = false;
    }
    xSemaphoreGive(s_mtx);
    if (s_task) {
        xTaskNotifyGive(s_task);
        xSemaphoreTake(s_ack, pdMS_TO_TICKS(PREEMPT_WAIT_MS));
    }
    audio_release(OWNER);
}

static bool setup_list(void)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    char **paths = s_pend_paths;
    int n = s_pend_n, start = s_pend_start;
    s_pend_paths = NULL;
    s_pend_n = 0;
    s_newlist = false;
    bool shuf = s_shuffle;
    uint8_t rep = s_repeat;
    xSemaphoreGive(s_mtx);
    pl_free(&t_pl);
    free_paths(t_paths, t_n);
    t_paths = paths;
    t_n = n;
    s_shuf_dirty = false;
    if (!paths || n <= 0) {
        stop_all("Out of memory");
        return false;
    }
    if (s_preempt) {
        // Chu khac vua gianh audio: bo danh sach nay (do_preempt don dep o dau vong)
        return false;
    }
    // Da la chu thi khong acquire lai: acquire co the cho khoa cua mot acquire khac dang cho ack cua ta
    if (!t_owned && !audio_acquire(OWNER, preempt_cb, NULL)) {
        stop_all("Audio unavailable");
        return false;
    }
    t_owned = true;
    pl_init(&t_pl, n, start);
    t_pl.seed = esp_random();
    t_pl.repeat = rep;
    if (shuf) {
        pl_set_shuffle(&t_pl, true);
    }
    return true;
}

static void player_task(void *arg)
{
    (void)arg;
    bool active = false;
    int fails = 0;
    for (;;) {
        if (s_preempt) {
            do_preempt();
            active = false;
            continue;
        }
        if (s_newlist) {
            active = setup_list();
            fails = 0;
            continue;
        }
        if (!active) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (s_shuf_dirty) {
            s_shuf_dirty = false;
            pl_set_shuffle(&t_pl, s_shuffle);
        }
        t_pl.repeat = s_repeat;
        char path[PATH_MAX_LEN];
        strncpy(path, t_paths[t_pl.cur], sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        set_state(PLAYER_PLAYING);
        t_written = 0;
        s_cur_sd = is_sd(path);
        int r = play_track(path);
        if (r == PR_END && t_written == 0) {
            set_error("Unsupported file");   // khong ra mau nao: tinh la loi (tranh quay vong voi repeat one)
            r = PR_ERR;
        }
        switch (r) {
        case PR_END:
            fails = 0;
            if (pl_next(&t_pl, false) < 0) {
                stop_all(NULL);
                active = false;
            }
            break;
        case PR_ERR:
            if (!s_err[0]) {
                set_error("Playback error");
            }
            ESP_LOGW(TAG, "track failed: %s (%s)", path, s_err);
            if (++fails >= t_n) {
                stop_all(NULL);
                active = false;
            } else if (pl_next(&t_pl, true) < 0) {
                stop_all(NULL);
                active = false;
            }
            break;
        case PR_NEXT:
            s_next = false;
            fails = 0;
            if (pl_next(&t_pl, true) < 0) {
                stop_all(NULL);
                active = false;
            }
            break;
        case PR_PREV:
            s_prev = false;
            fails = 0;
            pl_prev(&t_pl);
            break;
        case PR_STOP:
            stop_all("");
            active = false;
            break;
        case PR_CARD:
            ESP_LOGW(TAG, "SD card removed during playback");
            stop_all("SD card removed");
            active = false;
            break;
        default:   // PR_PREEMPT, PR_NEWLIST: dau vong xu ly
            break;
        }
    }
}

// --- API ---
static void on_card(bool present)
{
    if (present || !t_owned || !s_cur_sd) {
        return;   // chi dung khi bai hien tai nam tren the
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool playing = s_state != PLAYER_STOPPED;
    xSemaphoreGive(s_mtx);
    if (playing && s_task) {
        s_cardgone = true;
        xTaskNotifyGive(s_task);
    }
}

void player_init(void)
{
    if (s_task) {
        return;
    }
    s_mtx = xSemaphoreCreateMutex();
    s_lmtx = xSemaphoreCreateMutex();
    s_ack = xSemaphoreCreateBinary();
    if (!s_mtx || !s_lmtx || !s_ack) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    // Stack RAM noi: task doc ca file /data (SPIFFS). Code chay tu flash (khong XIP PSRAM): doc flash
    // tat cache, task stack PSRAM lam viec do se assert.
    // 6 KB: do (giai ma tu the, MP3 + WAV) dung toi da ~3.3 KB khi giai ma MP3; truoc la 10 KB.
    if (xTaskCreatePinnedToCoreWithCaps(player_task, "player", 6144, NULL, 5, &s_task, 0,
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
        s_task = NULL;
        return;
    }
    sdcard_add_listener(on_card);
}

static void wake(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

esp_err_t player_play_list(const char *const *paths, int n, int start)
{
    if (!s_task) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!paths || n <= 0 || start < 0 || start >= n) {
        return ESP_ERR_INVALID_ARG;
    }
    char **cp = psram_alloc(sizeof(char *) * (size_t)n);
    if (!cp) {
        return ESP_ERR_NO_MEM;
    }
    for (int i = 0; i < n; i++) {
        size_t l = strlen(paths[i]);
        cp[i] = psram_alloc(l + 1);
        if (!cp[i]) {
            free_paths(cp, i);
            return ESP_ERR_NO_MEM;
        }
        memcpy(cp[i], paths[i], l + 1);
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    free_paths(s_pend_paths, s_pend_n);
    s_pend_paths = cp;
    s_pend_n = n;
    s_pend_start = start;
    s_newlist = true;
    s_stop = s_next = s_prev = s_pause = s_cardgone = false;   // lenh cu hon danh sach nay
    s_seek = SEEK_NONE;
    s_err = "";
    s_pos_ms = 0;
    s_dur_ms = 0;
    bool ch = s_state != PLAYER_PLAYING;
    s_state = PLAYER_PLAYING;
    xSemaphoreGive(s_mtx);
    wake();
    if (ch) {
        notify();
    }
    return ESP_OK;
}

void player_toggle(void)
{
    player_state_t st = player_state();
    if (st == PLAYER_PLAYING) {
        player_pause();
    } else if (st == PLAYER_PAUSED) {
        player_resume();
    }
}

void player_pause(void)
{
    if (player_state() == PLAYER_PLAYING) {
        s_pause = true;
        wake();
    }
}

void player_resume(void)
{
    if (s_pause || player_state() == PLAYER_PAUSED) {
        s_pause = false;
        wake();
    }
}

void player_stop(void)
{
    if (player_state() != PLAYER_STOPPED) {
        s_stop = true;
        wake();
    }
}

void player_next(void)
{
    if (player_state() != PLAYER_STOPPED) {
        s_next = true;
        wake();
    }
}

void player_prev(void)
{
    if (player_state() == PLAYER_STOPPED) {
        return;
    }
    if (player_pos_ms() > 3000) {
        s_seek = 0;
    } else {
        s_prev = true;
    }
    wake();
}

void player_seek(uint32_t ms)
{
    if (player_state() != PLAYER_STOPPED) {
        s_seek = ms == SEEK_NONE ? SEEK_NONE - 1 : ms;
        wake();
    }
}

void player_set_shuffle(bool on)
{
    s_shuffle = on;
    s_shuf_dirty = true;
}

void player_set_repeat(uint8_t mode)
{
    s_repeat = mode > 2 ? 0 : mode;
}

player_state_t player_state(void)
{
    return s_state;
}

uint32_t player_pos_ms(void)
{
    return s_pos_ms;
}

uint32_t player_dur_ms(void)
{
    return s_dur_ms;
}

void player_title(char *buf, size_t n)
{
    if (!buf || n == 0) {
        return;
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    snprintf(buf, n, "%s", s_title);
    xSemaphoreGive(s_mtx);
}

void player_artist(char *buf, size_t n)
{
    if (!buf || n == 0) {
        return;
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    snprintf(buf, n, "%s", s_artist);
    xSemaphoreGive(s_mtx);
}

bool player_shuffle(void)
{
    return s_shuffle;
}

uint8_t player_repeat(void)
{
    return s_repeat;
}

const char *player_last_error(void)
{
    return s_err;
}

void player_add_listener(player_listener_t cb)
{
    if (!cb || !s_lmtx) {
        return;
    }
    xSemaphoreTake(s_lmtx, portMAX_DELAY);
    for (int i = 0; i < MAX_LISTENERS; i++) {
        if (s_listeners[i] == cb) {
            break;
        }
        if (!s_listeners[i]) {
            s_listeners[i] = cb;
            break;
        }
    }
    xSemaphoreGive(s_lmtx);
}

void player_remove_listener(player_listener_t cb)
{
    if (!s_lmtx) {
        return;
    }
    xSemaphoreTake(s_lmtx, portMAX_DELAY);
    for (int i = 0; i < MAX_LISTENERS; i++) {
        if (s_listeners[i] == cb) {
            s_listeners[i] = NULL;
        }
    }
    xSemaphoreGive(s_lmtx);
}
