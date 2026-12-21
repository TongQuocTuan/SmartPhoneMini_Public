// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Loi phat luong YTS1 tu YouTubeServer (MJPEG + PCM), dung chung cho cac trang phat video (ngang / doc).
//
//
// Moi lan phat / tua / doi video = 1 phien (ys_t) moi, mo bang yt_play_open(id, t):
//   - Task doc "yt_rd" (core 0, uu tien 5): yt_play_open roi doc ban ghi; khung JPEG doc THANG vao
//     muc ring buffer (khong chep), PCM vao stream buffer. May tinh gui het toc do TCP nen task doc
//     chan khi hang doi day (do la cach dieu toc).
//   - Task giai ma "yt_dec" (DEC_CORE, uu tien 3): khung tre hon 1 khung bi bo truoc khi giai ma,
//     con lai giai ma vao 1 trong NSLOT bo dem RGB565, doi toi thoi diem cua khung roi dua sang "ready".
//   - Task tieng "yt_au" (core 0, uu tien 6): ghi PCM s16 4 KB moi lan; dong ho bam theo so mau da ghi.
//   - Task LVGL: lv_timer 5 ms dua bo dem "ready" len canvas, cap nhat lop dieu khien.
// Phien cu dung bat dong bo (co stop + shutdown socket): bo nho cua phien duoc giai phong khi tham
// chieu cuoi cung (cac task / task LVGL) nha ra -> task LVGL khong bao gio phai cho mang.
// Quyen loa (audio_acquire) giu cho ca trang phat, khong theo phien.
#include "apps/yt_stream.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sys/audio.h"

static const char *TAG = "ytplay";

#define PSRAM_CAPS     (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define NSLOT          YS_NSLOT          // 1 dang hien + 1 cho hien + 1 dang giai ma + 1 du
#define VQ_SZ          (384 * 1024)      // hang doi khung JPEG (~6 KB/khung: ~2.5 s)
#define VQ_SZ_MIN      (96 * 1024)
#define SB_SZ          (256 * 1024)      // hang doi PCM 44.1 kHz stereo (176 KB/s): ~1.5 s
#define AU_CHUNK       4096              // ghi loa moi lan
#define RD_BUF         (8 * 1024)        // bo dem doc ban ghi tieng / bo qua
#define RD_STACK       (6 * 1024)
#define DEC_STACK      (6 * 1024)
#define AU_STACK       (8 * 1024)
#define RD_PRIO        5
#define DEC_PRIO       4                 // core 0: duoi doc mang (5) va tieng (6), tren worker app (3)
#define AU_PRIO        6
#define RD_CORE        0
#define AU_CORE        0
#ifndef DEC_CORE
#define DEC_CORE       0                 // core 1 = LVGL ve + day man hinh: chung core -> 40 ms/khung, IDLE1 doi
#endif
#define RD_TO_MS       15000             // cho du lieu mang toi da (may tinh co the cham luc bat dau)
#define MIN_FRAMES     8                 // nap dau: >= 8 khung + 0.5 s tieng
#define YIELD_US       100000            // nhuong IDLE (watchdog) it nhat moi 100 ms
#define STATS_US       5000000
#define AU_CLOSE_US    300000            // nap lai lau hon: dong loa (tranh I2S lap bo dem cu)

// ---------------------------------------------------------------- phien phat

typedef struct {
    uint32_t seq, vf, len, bad;   // 16 byte: du lieu JPEG ngay sau
} vq_hdr_t;


static uint32_t s_live;                   // so phien chua giai phong (atomic)
static const char *s_owner = "youtube";                   // so phien chua giai phong (atomic)
static SemaphoreHandle_t s_pre_mtx;       // s_cur + s_a_owned (preempt_cb chay o task khac)
static SemaphoreHandle_t s_au_lock;       // chi 1 task tieng ghi loa mot luc (phien cu / moi)
static SemaphoreHandle_t s_jpg_mtx;       // yt_jpeg_decode slot 0: 1 task mot luc (task giai ma cu / moi)
static volatile bool s_a_owned;
static ys_t *s_cur;                       // phien dang nhan tieng (preempt_cb)

static void *ps_alloc(size_t n)
{
    return heap_caps_malloc(n, PSRAM_CAPS);
}

// ---------------------------------------------------------------- dong ho

// Trong critical: dong ho dung khi tam dung hoac dang nap.
static void clk_apply(ys_t *v, int64_t now)
{
    bool want = v->paused || v->buffering;
    if (want && !v->clk_pause) {
        v->clk_pause = now ? now : 1;
    } else if (!want && v->clk_pause) {
        v->clk_base += now - v->clk_pause;
        v->clk_pause = 0;
    }
}

static int64_t vclock(ys_t *v)
{
    taskENTER_CRITICAL(&v->clk_mux);
    int64_t t = (v->clk_pause ? v->clk_pause : esp_timer_get_time()) - v->clk_base;
    taskEXIT_CRITICAL(&v->clk_mux);
    return t;
}

static void clock_set(ys_t *v, int64_t t)
{
    taskENTER_CRITICAL(&v->clk_mux);
    int64_t now = esp_timer_get_time();
    v->clk_base = now - t;
    if (v->clk_pause) {
        v->clk_pause = now;
    }
    clk_apply(v, now);
    taskEXIT_CRITICAL(&v->clk_mux);
}

static void set_buffering(ys_t *v, bool on)
{
    taskENTER_CRITICAL(&v->clk_mux);
    if (v->buffering != on) {
        int64_t now = esp_timer_get_time();
        v->buffering = on;
        if (on) {
            v->buf_t0 = now;
        }
        clk_apply(v, now);
    }
    taskEXIT_CRITICAL(&v->clk_mux);
}

void ys_set_paused(ys_t *v, bool on)
{
    taskENTER_CRITICAL(&v->clk_mux);
    v->paused = on;
    clk_apply(v, esp_timer_get_time());
    taskEXIT_CRITICAL(&v->clk_mux);
}

// Hinh bam theo tieng (thu nguoi xem nghe lien tuc): nhich dan, khong giat.
static void clock_follow_audio(ys_t *v)
{
    if (!v->a_on || v->rate == 0 || v->a_frames == 0 || v->paused || v->buffering) {
        return;
    }
    int64_t a_us = v->a_base_us + v->a_frames * 1000000LL / v->rate;
    int64_t drift = a_us - vclock(v);
    if (drift > 40000 || drift < -40000) {
        taskENTER_CRITICAL(&v->clk_mux);
        v->clk_base -= drift / 4;
        taskEXIT_CRITICAL(&v->clk_mux);
    }
}

// ---------------------------------------------------------------- vong doi phien

static void sess_free(ys_t *v)
{
    if (v->sb) {
        vStreamBufferDelete(v->sb);
    }
    free(v->sb_ctl);
    free(v->sb_mem);
    if (v->vq) {
        vRingbufferDelete(v->vq);
    }
    free(v->vq_ctl);
    free(v->vq_mem);
    if (v->mtx) {
        vSemaphoreDelete(v->mtx);
    }
    for (int i = 0; i < NSLOT; i++) {
        heap_caps_free(v->fb[i]);
    }
    ESP_LOGI(TAG, "session %s@%u freed: shown %u dropped %u rebuf %u", v->id, (unsigned)v->req_s,
             (unsigned)v->shown, (unsigned)v->dropped, (unsigned)v->rebuf);
    heap_caps_free(v);
    __atomic_fetch_sub(&s_live, 1, __ATOMIC_SEQ_CST);
    yt_jpeg_drop();   // cap trong ys_new: phien cuoi + worker da thoat -> dong bo giai ma
}

void ys_ref(ys_t *v)
{
    __atomic_fetch_add(&v->refs, 1, __ATOMIC_SEQ_CST);
}

// Nha tham chieu; tham chieu cuoi giai phong (co the o task bat ky).
void ys_unref(ys_t *v)
{
    if (v && __atomic_sub_fetch(&v->refs, 1, __ATOMIC_SEQ_CST) == 0) {
        sess_free(v);
    }
}

ys_t *ys_new(const char *path, uint32_t start_s, uint16_t max_w, uint16_t max_h)
{
    ys_t *v = heap_caps_calloc(1, sizeof(ys_t), PSRAM_CAPS);
    if (!v) {
        return NULL;
    }
    __atomic_fetch_add(&s_live, 1, __ATOMIC_SEQ_CST);
    yt_jpeg_hold();
    v->refs = 1;
    v->fd = -1;
    v->ready = -1;
    v->front = -1;
    v->eof_seq = UINT32_MAX;
    v->upf = 40000;
    v->req_s = start_s;
    snprintf(v->id, sizeof(v->id), "%s", path);
    v->fb_w = max_w;
    v->fb_h = max_h;
    portMUX_INITIALIZE(&v->clk_mux);

    bool ok = true;
    for (int i = 0; i < NSLOT; i++) {
        // bo giai ma JPEG can dau ra can 16 byte
        v->fb[i] = heap_caps_aligned_alloc(16, (size_t)max_w * max_h * 2, PSRAM_CAPS);
        ok = ok && v->fb[i];
    }
    v->mtx = xSemaphoreCreateMutex();
    v->vq_ctl = heap_caps_calloc(1, sizeof(StaticRingbuffer_t), PSRAM_CAPS);
    for (size_t sz = VQ_SZ; sz >= VQ_SZ_MIN && v->vq_ctl && !v->vq; sz /= 2) {
        v->vq_mem = ps_alloc(sz);
        if (v->vq_mem) {
            v->vq = xRingbufferCreateStatic(sz, RINGBUF_TYPE_NOSPLIT, v->vq_mem, v->vq_ctl);
            v->vq_sz = sz;
        }
    }
    v->sb_ctl = heap_caps_calloc(1, sizeof(StaticStreamBuffer_t), PSRAM_CAPS);
    v->sb_mem = ps_alloc(SB_SZ + 1);
    if (v->sb_ctl && v->sb_mem) {
        v->sb = xStreamBufferCreateStatic(SB_SZ, 1, v->sb_mem, v->sb_ctl);
    }
    if (!ok || !v->mtx || !v->vq || !v->sb) {
        sess_free(v);
        return NULL;
    }
    // Dong ho dung o thoi diem bat dau cho toi khi nap du
    v->buffering = true;
    clock_set(v, (int64_t)start_s * 1000000LL);
    v->a_base_us = (int64_t)start_s * 1000000LL;
    return v;
}

// ---------------------------------------------------------------- task tieng

static void au_task(void *arg)
{
    ys_t *v = (ys_t *)arg;
    uint8_t *buf = ps_alloc(AU_CHUNK);
    bool locked = false, opened = false;
    uint32_t have = 0;

    // Cho task tieng cua phien cu thoat (no dang dung, thuong < 50 ms)
    while (!v->a_stop && !v->stop) {
        if (xSemaphoreTake(s_au_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
            locked = true;
            break;
        }
    }
    if (!locked || !buf || !s_a_owned) {
        goto done;
    }
    while (!v->a_stop && !v->stop) {
        if (!v->hdr_ok) {
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        if (v->paused || v->buffering) {
            if (opened && (v->paused || esp_timer_get_time() - v->buf_t0 > AU_CLOSE_US)) {
                audio_close(s_owner);
                opened = false;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        size_t got = xStreamBufferReceive(v->sb, buf + have, AU_CHUNK - have, pdMS_TO_TICKS(20));
        have += (uint32_t)got;
        if (got == 0 && have == 0) {
            if (v->rd_eof) {
                if (opened) {
                    audio_close(s_owner);   // het video
                    opened = false;
                }
                vTaskDelay(pdMS_TO_TICKS(20));
            } else if (opened) {
                v->starve++;
                if (!v->paused && !v->buffering) {
                    set_buffering(v, true);   // het tieng: dung dong ho, nap lai
                    v->rebuf++;
                }
            }
            continue;
        }
        if (got > 0 && have < AU_CHUNK) {
            continue;   // gom du 4 KB
        }
        const uint32_t fbytes = 2u * v->ch;
        uint32_t n = have - have % fbytes;
        if (n == 0) {
            continue;
        }
        if (!opened) {
            if (!s_a_owned || audio_open(s_owner, v->rate, v->ch) != ESP_OK) {
                ESP_LOGW(TAG, "audio open failed: playing without sound");
                goto done;
            }
            opened = true;
        }
        audio_write(s_owner, (const int16_t *)buf, n, 0);
        v->a_frames += (int64_t)(n / fbytes);
        memmove(buf, buf + n, have - n);
        have -= n;
    }
done:
    if (opened) {
        audio_close(s_owner);
    }
    if (locked) {
        xSemaphoreGive(s_au_lock);
    }
    free(buf);
    v->a_on = false;
    ys_unref(v);
    vTaskDeleteWithCaps(NULL);
}

// Chu khac (Music, bao thuc...) lay loa: dung moi task tieng, tra quyen; hinh van chay (khong tieng).
static void preempt_cb(void *ctx)
{
    (void)ctx;
    xSemaphoreTake(s_pre_mtx, portMAX_DELAY);
    s_a_owned = false;
    if (s_cur) {
        s_cur->a_stop = true;
    }
    if (xSemaphoreTake(s_au_lock, pdMS_TO_TICKS(3000)) == pdTRUE) {   // khong task tieng nao dang ghi
        xSemaphoreGive(s_au_lock);
    }
    audio_release(s_owner);
    xSemaphoreGive(s_pre_mtx);
}

// ---------------------------------------------------------------- task doc mang

static bool rd_full(ys_t *v, void *buf, size_t n)
{
    return yt_read_full(v->fd, buf, n, RD_TO_MS, &v->stop) == 0;
}

static bool rd_skip(ys_t *v, uint8_t *buf, uint32_t len)
{
    while (len > 0) {
        uint32_t k = len > RD_BUF ? RD_BUF : len;
        if (!rd_full(v, buf, k)) {
            return false;
        }
        len -= k;
    }
    return true;
}

// Gui tieng vao hang doi; chan khi day (task tieng tieu thu theo thoi gian thuc).
static void send_audio(ys_t *v, const uint8_t *p, uint32_t len)
{
    while (len > 0 && v->a_on && !v->stop) {
        size_t n = xStreamBufferSend(v->sb, p, len, pdMS_TO_TICKS(20));
        p += n;
        len -= (uint32_t)n;
        if (len > 0 && v->buffering) {
            set_buffering(v, false);   // hang doi tieng day: phat luon
        }
    }
}

static void set_eof(ys_t *v, uint32_t seq)
{
    xSemaphoreTake(v->mtx, portMAX_DELAY);
    v->eof_seq = seq;
    if (v->turn >= seq) {
        v->ended = true;
    }
    xSemaphoreGive(v->mtx);
}

static void rd_task(void *arg)
{
    ys_t *v = (ys_t *)arg;
    uint8_t *buf = ps_alloc(RD_BUF);
    bool clean = false;
    yt_hdr_t hd;
    memset(&hd, 0, sizeof(hd));
    int fd = (buf && !v->stop) ? yt_stream_open(v->id, v->req_s, &hd, &v->stop) : -1;

    xSemaphoreTake(v->mtx, portMAX_DELAY);
    if (fd >= 0 && v->stop) {
        close(fd);   // da bi huy trong luc mo
        fd = -1;
    }
    v->fd = fd;
    xSemaphoreGive(v->mtx);
    if (fd < 0) {
        if (!v->stop) {
            ESP_LOGW(TAG, "yt_stream_open(%s, %u) failed (%d)", v->id, (unsigned)v->req_s, fd);
            v->bad_video = fd == -6;   // HTTP != 200: may tinh co, video loi
            v->err = true;
        }
        goto done;
    }
    if (hd.w == 0 || hd.h == 0 || (uint32_t)hd.w * hd.h > (uint32_t)v->fb_w * v->fb_h || hd.rate == 0 || hd.ch < 1 || hd.ch > 2) {
        ESP_LOGW(TAG, "bad stream header %ux%u %u Hz %u ch", hd.w, hd.h, (unsigned)hd.rate, hd.ch);
        v->err = true;
        goto done;
    }
    v->w = hd.w;
    v->h = hd.h;
    v->upf = 1000000u / (hd.fps ? hd.fps : 25u);
    v->rate = hd.rate;
    v->ch = hd.ch;
    v->dur_ms = hd.dur_ms;
    v->start_ms = hd.start_ms;
    v->a_base_us = (int64_t)hd.start_ms * 1000;
    clock_set(v, (int64_t)hd.start_ms * 1000);
    v->pos_ms = hd.start_ms;
    v->hdr_ok = true;
    ESP_LOGI(TAG, "%s@%u: %ux%u %u fps, %u Hz %u ch, dur %u ms start %u ms, vq %u KB", v->id,
             (unsigned)v->req_s, hd.w, hd.h, hd.fps, (unsigned)hd.rate, hd.ch, (unsigned)hd.dur_ms,
             (unsigned)hd.start_ms, (unsigned)(v->vq_sz / 1024));

    {
        const size_t vq_max = xRingbufferGetMaxItemSize(v->vq);
        const uint32_t half_s = hd.rate * hd.ch;   // byte cua 0.5 s tieng s16
        const int64_t t0 = (int64_t)hd.start_ms * 1000;
        uint32_t vf = 0, seq = 0;
        int64_t last_yield = esp_timer_get_time();

        while (!v->stop) {
            uint8_t rh[YT_REC_LEN];
            uint8_t type = 0;
            uint32_t len = 0;
            if (!rd_full(v, rh, sizeof(rh))) {
                break;
            }
            if (yt_parse_rec(rh, sizeof(rh), &type, &len) != YT_REC_LEN) {
                ESP_LOGW(TAG, "bad record");
                break;
            }
            if (type == 'V') {
                size_t need = sizeof(vq_hdr_t) + len;
                if (len == 0 || need > vq_max) {
                    if (!rd_skip(v, buf, len)) {
                        break;
                    }
                    v->dropped++;   // khung lon hon ca ring
                    vf++;
                    continue;
                }
                void *it = NULL;
                while (!v->stop) {
                    if (xRingbufferSendAcquire(v->vq, &it, need, pdMS_TO_TICKS(20)) == pdTRUE && it) {
                        break;
                    }
                    it = NULL;
                    if (v->buffering) {
                        set_buffering(v, false);   // ring day: phat luon
                    }
                }
                if (!it) {
                    break;
                }
                // doc thang JPEG vao muc ring (khong chep lai)
                bool ok = rd_full(v, (uint8_t *)it + sizeof(vq_hdr_t), len);
                vq_hdr_t h = {.seq = seq, .vf = vf, .len = len, .bad = ok ? 0u : 1u};
                memcpy(it, &h, sizeof(h));
                xRingbufferSendComplete(v->vq, it);
                if (!ok) {
                    break;
                }
                v->last_q_t = t0 + (int64_t)vf * v->upf;
                seq++;
                vf++;
                v->queued = seq;
            } else if (type == 'A') {
                uint32_t left = len;
                bool ok = true;
                while (left > 0) {
                    uint32_t k = left > RD_BUF ? RD_BUF : left;
                    if (!rd_full(v, buf, k)) {
                        ok = false;
                        break;
                    }
                    if (v->a_on) {
                        send_audio(v, buf, k);
                    }
                    left -= k;
                }
                if (!ok) {
                    break;
                }
            } else if (type == 'E') {
                if (seq == 0) {
                    v->bad_video = true;   // het ngay, khong co khung nao: bao loi, khong tu sang bai sau
                    v->err = true;
                    break;
                }
                v->rd_eof = true;
                set_eof(v, seq);
                set_buffering(v, false);
                clean = true;
                break;
            } else if (!rd_skip(v, buf, len)) {
                break;
            }
            if (v->buffering && seq - v->turn >= MIN_FRAMES &&
                (!v->a_on || xStreamBufferBytesAvailable(v->sb) >= half_s)) {
                set_buffering(v, false);   // nap du: cho dong ho chay
            }
            int64_t now = esp_timer_get_time();
            if (now - last_yield > YIELD_US) {
                vTaskDelay(1);
                last_yield = esp_timer_get_time();
            }
        }
    }
    if (!clean && !v->stop) {
        ESP_LOGW(TAG, "stream broken");
        v->err = true;
    }
done:
    xSemaphoreTake(v->mtx, portMAX_DELAY);
    if (v->fd >= 0) {
        close(v->fd);
        v->fd = -1;
    }
    xSemaphoreGive(v->mtx);
    free(buf);
    ys_unref(v);
    vTaskDeleteWithCaps(NULL);
}

// ---------------------------------------------------------------- task giai ma

static void dec_task(void *arg)
{
    ys_t *v = (ys_t *)arg;
    int64_t last_yield = esp_timer_get_time(), last_stats = last_yield;
    uint32_t st_shown = 0, st_drop = 0, st_starve = 0;

    while (!v->stop) {
        int64_t now = esp_timer_get_time();
        if (now - last_yield > YIELD_US) {
            vTaskDelay(1);   // IDLE (watchdog)
            last_yield = esp_timer_get_time();
        }
        if (now - last_stats > STATS_US) {
            float secs = (float)(now - last_stats) / 1e6f;
            uint32_t nd = v->n_dec ? v->n_dec : 1;
            ESP_LOGI(TAG, "fps %.1f drop %u dec %u ms q %u KB sb %u KB starve %u",
                     (double)((float)(v->shown - st_shown) / secs), (unsigned)(v->dropped - st_drop),
                     (unsigned)(v->t_dec / nd / 1000),
                     (unsigned)((v->vq_sz - xRingbufferGetCurFreeSize(v->vq)) / 1024),
                     (unsigned)(xStreamBufferBytesAvailable(v->sb) / 1024), (unsigned)(v->starve - st_starve));
            st_shown = v->shown;
            st_drop = v->dropped;
            st_starve = v->starve;
            v->t_dec = 0;
            v->n_dec = 0;
            last_stats = now;
        }
        size_t sz = 0;
        uint8_t *it = (uint8_t *)xRingbufferReceive(v->vq, &sz, pdMS_TO_TICKS(20));
        if (!it) {
            // het hinh khi dang phat (mang cham): dung dong ho, nap lai
            if (v->hdr_ok && !v->rd_eof && !v->paused && !v->buffering && v->queued > 0 &&
                vclock(v) > v->last_q_t + 2 * (int64_t)v->upf) {
                set_buffering(v, true);
                v->rebuf++;
            }
            continue;
        }
        vq_hdr_t hd;
        memcpy(&hd, it, sizeof(hd));
        int64_t t = (int64_t)v->start_ms * 1000 + (int64_t)hd.vf * v->upf;
        clock_follow_audio(v);
        int slot = -1;
        if (!hd.bad && t + (int64_t)v->upf >= vclock(v)) {   // tre hon 1 khung: bo, khong giai ma
            while (slot < 0 && !v->stop) {
                xSemaphoreTake(v->mtx, portMAX_DELAY);
                for (int i = 0; i < NSLOT; i++) {
                    if (!v->slot_busy[i]) {
                        v->slot_busy[i] = 1;
                        slot = i;
                        break;
                    }
                }
                xSemaphoreGive(v->mtx);
                if (slot < 0) {
                    vTaskDelay(1);
                }
            }
        }
        bool ok = false;
        int64_t td = 0;
        if (slot >= 0) {
            int64_t t0 = esp_timer_get_time();
            xSemaphoreTake(s_jpg_mtx, portMAX_DELAY);
            ok = yt_jpeg_decode(0, it + sizeof(hd), hd.len, v->fb[slot], v->w, v->h);
            xSemaphoreGive(s_jpg_mtx);
            td = esp_timer_get_time() - t0;
        }
        vRingbufferReturnItem(v->vq, it);

        // doi toi thoi diem cua khung va cho LVGL lay khung truoc
        while (ok && !v->stop && (v->ready >= 0 || vclock(v) < t)) {
            int64_t d = (t - vclock(v)) / 1000;
            vTaskDelay(pdMS_TO_TICKS(d > 10 ? 10 : (d < 1 ? 1 : d)));
        }
        last_yield = esp_timer_get_time();

        xSemaphoreTake(v->mtx, portMAX_DELAY);
        if (ok && !v->stop) {
            v->ready = slot;
            v->shown++;
            slot = -1;   // LVGL giu slot
        } else {
            v->dropped++;
        }
        v->pos_ms = (uint32_t)(t / 1000);
        v->pos_valid = true;
        v->turn++;
        if (v->turn >= v->eof_seq) {
            v->ended = true;
        }
        if (slot >= 0) {
            v->slot_busy[slot] = 0;
        }
        xSemaphoreGive(v->mtx);
        if (td) {
            v->t_dec += td;
            v->n_dec++;
        }
    }
    ys_unref(v);
    vTaskDeleteWithCaps(NULL);
}

// ---------------------------------------------------------------- dieu khien phien (task LVGL)

// Tao task cho phien; phien nay nhan tieng. false: khong tao duoc task giai ma / doc.
bool ys_start(ys_t *v)
{
    xSemaphoreTake(s_pre_mtx, portMAX_DELAY);
    s_cur = v;
    if (s_a_owned) {
        v->a_on = true;
        ys_ref(v);
        if (xTaskCreatePinnedToCoreWithCaps(au_task, "yt_au", AU_STACK, v, AU_PRIO, NULL, AU_CORE, PSRAM_CAPS) !=
            pdPASS) {
            v->a_on = false;
            __atomic_fetch_sub(&v->refs, 1, __ATOMIC_SEQ_CST);
        }
    }
    xSemaphoreGive(s_pre_mtx);
    ys_ref(v);
    if (xTaskCreatePinnedToCoreWithCaps(dec_task, "yt_dec", DEC_STACK, v, DEC_PRIO, NULL, DEC_CORE, PSRAM_CAPS) !=
        pdPASS) {
        __atomic_fetch_sub(&v->refs, 1, __ATOMIC_SEQ_CST);
        return false;
    }
    ys_ref(v);
    if (xTaskCreatePinnedToCoreWithCaps(rd_task, "yt_rd", RD_STACK, v, RD_PRIO, NULL, RD_CORE, PSRAM_CAPS) !=
        pdPASS) {
        __atomic_fetch_sub(&v->refs, 1, __ATOMIC_SEQ_CST);
        return false;
    }
    return true;
}

// Dung phien (khong cho): co stop, danh thuc recv bang shutdown; task tu thoat va nha tham chieu.
void ys_detach(ys_t *v)
{
    if (!v) {
        return;
    }
    xSemaphoreTake(s_pre_mtx, portMAX_DELAY);
    if (s_cur == v) {
        s_cur = NULL;
    }
    xSemaphoreGive(s_pre_mtx);
    v->stop = true;
    v->a_stop = true;
    xSemaphoreTake(v->mtx, portMAX_DELAY);
    if (v->fd >= 0) {
        shutdown(v->fd, SHUT_RDWR);   // task doc dong fd
    }
    xSemaphoreGive(v->mtx);
    ys_unref(v);
}

// ---------------------------------------------------------------- dung chung

static bool init_sync(void)
{
    if (!s_pre_mtx) {
        s_pre_mtx = xSemaphoreCreateMutex();
    }
    if (!s_au_lock) {
        s_au_lock = xSemaphoreCreateMutex();
    }
    if (!s_jpg_mtx) {
        s_jpg_mtx = xSemaphoreCreateMutex();
    }
    return s_pre_mtx && s_au_lock && s_jpg_mtx;
}

bool ys_init(const char *owner)
{
    if (!init_sync()) {
        return false;
    }
    s_owner = owner;
    // Nhan quyen loa cho ca trang phat.
    bool want = audio_ready();
    xSemaphoreTake(s_pre_mtx, portMAX_DELAY);
    s_a_owned = want;   // truoc acquire: cb den ngay sau acquire van thay dang giu loa
    xSemaphoreGive(s_pre_mtx);
    // Khong giu s_pre_mtx qua audio_acquire (cb cua chu khac co the cho no -> ket)
    if (want && !audio_acquire(s_owner, preempt_cb, NULL)) {
        xSemaphoreTake(s_pre_mtx, portMAX_DELAY);
        s_a_owned = false;
        xSemaphoreGive(s_pre_mtx);
    }
    return true;
}

void ys_deinit(void)
{
    if (!s_pre_mtx) {
        return;
    }
    // tra loa (cho task tieng thoat, co gioi han)
    xSemaphoreTake(s_pre_mtx, portMAX_DELAY);
    if (s_a_owned) {
        s_a_owned = false;
        if (xSemaphoreTake(s_au_lock, pdMS_TO_TICKS(1000)) == pdTRUE) {
            xSemaphoreGive(s_au_lock);
        }
        audio_release(s_owner);
    }
    xSemaphoreGive(s_pre_mtx);
}

uint32_t ys_live(void)
{
    return __atomic_load_n(&s_live, __ATOMIC_SEQ_CST);
}

int ys_flip(ys_t *v, bool same)
{
    xSemaphoreTake(v->mtx, portMAX_DELAY);
    int r = v->ready;
    if (r >= 0) {
        if (same && v->front >= 0) {
            v->slot_busy[v->front] = 0;
        }
        v->front = r;
        v->ready = -1;
    }
    xSemaphoreGive(v->mtx);
    return r;
}
