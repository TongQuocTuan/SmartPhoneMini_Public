// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Dinh dang media thuan: WAV, ID3v2, playlist (xem media.h).
#include "sys/media.h"

#include <string.h>
#include <strings.h>
#include "esp_heap_caps.h"

// ---- Loai file ----

media_kind_t media_kind_of(const char *name)
{
    if (!name) {
        return MEDIA_UNKNOWN;
    }
    const char *dot = strrchr(name, '.');
    if (!dot) {
        return MEDIA_UNKNOWN;
    }
    if (strcasecmp(dot, ".wav") == 0) {
        return MEDIA_WAV;
    }
    if (strcasecmp(dot, ".mp3") == 0) {
        return MEDIA_MP3;
    }
    if (strcasecmp(dot, ".avi") == 0) {
        return MEDIA_AVI;
    }
    return MEDIA_UNKNOWN;
}

// ---- WAV ----

static uint32_t rd16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return rd16(p) | (rd16(p + 2) << 16);
}

esp_err_t wav_parse(const uint8_t *buf, size_t len, wav_info_t *out)
{
    if (!buf || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (len < 12) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    bool have_fmt = false;
    uint64_t off = 12;
    while (off + 8 <= len) {
        const uint8_t *c = buf + off;
        uint64_t sz = rd32(c + 4);
        uint64_t body = off + 8;
        if (memcmp(c, "fmt ", 4) == 0) {
            if (sz < 16 || body + 16 > len) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            const uint8_t *f = buf + body;
            uint32_t tag = rd16(f), ch = rd16(f + 2), rate = rd32(f + 4), bits = rd16(f + 14);
            if (tag != 1 || bits != 16 || ch < 1 || ch > 2 || rate < 8000 || rate > 48000) {
                return ESP_ERR_NOT_SUPPORTED;
            }
            out->rate = rate;
            out->channels = (uint8_t)ch;
            out->bits = (uint8_t)bits;
            have_fmt = true;
        } else if (memcmp(c, "data", 4) == 0) {
            if (!have_fmt || body > UINT32_MAX) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            out->data_off = (uint32_t)body;
            out->data_len = (uint32_t)sz;
            return ESP_OK;
        }
        off = body + sz + (sz & 1);   // chunk la: bo qua (64 bit nen khong tran)
    }
    return ESP_ERR_INVALID_RESPONSE;   // het buffer ma chua thay data
}

// ---- ID3v2 ----

static uint32_t syncsafe(const uint8_t *p)
{
    return ((uint32_t)p[0] << 21) | ((uint32_t)p[1] << 14) | ((uint32_t)p[2] << 7) | p[3];
}

// Giai ma text frame (enc byte + du lieu) thanh chuoi C trong dst[cap].
static void id3_text(const uint8_t *d, size_t n, char *dst, size_t cap)
{
    dst[0] = '\0';
    if (n < 1 || cap < 2) {
        return;
    }
    uint8_t enc = d[0];
    d++;
    n--;
    size_t o = 0;
    if (enc == 0 || enc == 3) {
        size_t i = 0;
        for (; i < n && o + 1 < cap && d[i]; i++) {
            dst[o++] = (enc == 0 && d[i] >= 0x80) ? '?' : (char)d[i];
        }
        if (enc == 3 && i < n && d[i]) {   // bi cat do day bo dem: khong de nua ky tu UTF-8
            while (o > 0 && (((uint8_t)dst[o - 1]) & 0xC0) == 0x80) {
                o--;
            }
            if (o > 0 && ((uint8_t)dst[o - 1]) >= 0xC0) {
                o--;
            }
        }
    } else if (enc == 1 || enc == 2) {
        bool be = (enc == 2);
        if (enc == 1 && n >= 2) {
            if (d[0] == 0xFF && d[1] == 0xFE) {
                be = false;
                d += 2;
                n -= 2;
            } else if (d[0] == 0xFE && d[1] == 0xFF) {
                be = true;
                d += 2;
                n -= 2;
            }
        }
        for (size_t i = 0; i + 1 < n && o + 1 < cap; i += 2) {
            uint8_t lo = be ? d[i + 1] : d[i], hi = be ? d[i] : d[i + 1];
            if (lo == 0 && hi == 0) {
                break;
            }
            if (hi == 0 && lo < 0x80) {
                dst[o++] = (char)lo;
            }
        }
    }
    dst[o] = '\0';
}

void id3_parse(const uint8_t *buf, size_t len, id3_info_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!buf || len < 10 || memcmp(buf, "ID3", 3) != 0) {
        return;
    }
    uint8_t major = buf[3], flags = buf[5];
    if (major < 2 || major > 4 || (buf[6] | buf[7] | buf[8] | buf[9]) & 0x80) {
        return;
    }
    uint32_t body = syncsafe(buf + 6);
    out->tag_len = 10 + body + ((major == 4 && (flags & 0x10)) ? 10 : 0);   // footer v2.4
    if (major < 3) {
        return;   // v2.2: chi bo qua tag
    }
    size_t end = (size_t)10 + body;
    if (end > len) {
        end = len;
    }
    size_t pos = 10;
    if (flags & 0x40) {   // extended header: bo qua
        if (pos + 4 > end) {
            return;
        }
        uint32_t ext = (major == 4) ? syncsafe(buf + pos)
                                    : (((uint32_t)buf[pos] << 24) | ((uint32_t)buf[pos + 1] << 16) |
                                       ((uint32_t)buf[pos + 2] << 8) | buf[pos + 3]) + 4;
        if (ext < 4 || ext > end - pos) {
            return;
        }
        pos += ext;
    }
    while (pos + 10 <= end) {
        const uint8_t *fr = buf + pos;
        if (fr[0] == 0) {
            break;   // padding
        }
        uint32_t sz = (major == 4) ? syncsafe(fr + 4)
                                   : (((uint32_t)fr[4] << 24) | ((uint32_t)fr[5] << 16) |
                                      ((uint32_t)fr[6] << 8) | fr[7]);
        if (sz > end - pos - 10) {
            break;   // vuot buffer/tag: dung
        }
        bool skip = (major == 4) ? (fr[9] & 0x0C) != 0 : (fr[9] & 0xC0) != 0;   // nen/ma hoa
        if (!skip) {
            if (memcmp(fr, "TIT2", 4) == 0) {
                id3_text(fr + 10, sz, out->title, sizeof(out->title));
            } else if (memcmp(fr, "TPE1", 4) == 0) {
                id3_text(fr + 10, sz, out->artist, sizeof(out->artist));
            }
        }
        pos += 10 + (size_t)sz;
    }
}

// ---- Playlist ----

static uint32_t pl_rand(playlist_t *p)
{
    uint32_t x = p->seed ? p->seed : 0x2545F491u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    p->seed = x;
    return x;
}

static int pl_pos(const playlist_t *p, int idx)
{
    for (int i = 0; i < p->n; i++) {
        if (p->order[i] == idx) {
            return i;
        }
    }
    return 0;
}

void pl_init(playlist_t *p, int n, int start)
{
    memset(p, 0, sizeof(*p));
    p->seed = 0x2545F491u;
    p->cur = -1;
    if (n <= 0 || n > 65535) {
        return;
    }
    p->order = heap_caps_malloc(sizeof(uint16_t) * (size_t)n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p->order) {
        return;
    }
    p->n = n;
    for (int i = 0; i < n; i++) {
        p->order[i] = (uint16_t)i;
    }
    p->cur = (start >= 0 && start < n) ? start : 0;
}

int pl_next(playlist_t *p, bool user)
{
    if (p->n <= 0 || !p->order) {
        return -1;
    }
    if (p->repeat == 2 && !user) {
        return p->cur;
    }
    int pos = pl_pos(p, p->cur);
    if (pos + 1 < p->n) {
        p->cur = p->order[pos + 1];
    } else if (p->repeat != 0) {
        p->cur = p->order[0];
    } else {
        return -1;
    }
    return p->cur;
}

int pl_prev(playlist_t *p)
{
    if (p->n <= 0 || !p->order) {
        return -1;
    }
    int pos = pl_pos(p, p->cur);
    if (pos > 0) {
        p->cur = p->order[pos - 1];
    } else if (p->repeat == 1) {
        p->cur = p->order[p->n - 1];
    }
    return p->cur;
}

void pl_set_shuffle(playlist_t *p, bool on)
{
    if (p->n <= 0 || !p->order) {
        return;
    }
    p->shuffle = on;
    for (int i = 0; i < p->n; i++) {
        p->order[i] = (uint16_t)i;
    }
    if (!on) {
        return;
    }
    for (int i = p->n - 1; i > 0; i--) {   // Fisher-Yates
        int j = (int)(pl_rand(p) % (uint32_t)(i + 1));
        uint16_t t = p->order[i];
        p->order[i] = p->order[j];
        p->order[j] = t;
    }
    int pos = pl_pos(p, p->cur);   // dua bai hien tai ve dau
    uint16_t t = p->order[0];
    p->order[0] = p->order[pos];
    p->order[pos] = t;
}

void pl_free(playlist_t *p)
{
    if (p->order) {
        heap_caps_free(p->order);
    }
    memset(p, 0, sizeof(*p));
    p->cur = -1;
}

// ---- AVI ----

#define FCC(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

// Doc chunk tai pos trong [pos, end): tag, size, data_off. false neu header khong vua.
static bool avi_hdr(const uint8_t *buf, size_t end, size_t pos, uint32_t *tag, uint32_t *size)
{
    if (pos > end || end - pos < 8) {
        return false;
    }
    *tag = rd32(buf + pos);
    *size = rd32(buf + pos + 4);
    return true;
}

typedef struct {
    bool avih, vid, aud;
    uint32_t w, h;
} avi_acc_t;

static esp_err_t avi_strl(const uint8_t *buf, size_t pos, size_t end, avi_info_t *o, avi_acc_t *acc)
{
    uint32_t type = 0, handler = 0;
    bool have_type = false;
    while (pos < end) {
        uint32_t tag, size;
        if (!avi_hdr(buf, end, pos, &tag, &size)) {
            break;   // 1-7 byte le cuoi list
        }
        if (size > end - pos - 8) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        const uint8_t *d = buf + pos + 8;
        if (tag == FCC('s', 't', 'r', 'h')) {
            if (size < 48) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            type = rd32(d);
            handler = rd32(d + 4);
            have_type = true;
        } else if (tag == FCC('s', 't', 'r', 'f') && have_type) {
            if (type == FCC('v', 'i', 'd', 's')) {
                if (size < 40) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                uint32_t comp = rd32(d + 16);
                int32_t bh = (int32_t)rd32(d + 8);
                uint32_t hh = bh < 0 ? (uint32_t)(-(int64_t)bh) : (uint32_t)bh;
                uint32_t h4 = handler | 0x20202020u;   // chu thuong
                uint32_t c4 = comp | 0x20202020u;
                uint32_t want = FCC('m', 'j', 'p', 'g');
                if (handler ? h4 != want : c4 != want) {
                    return ESP_ERR_NOT_SUPPORTED;
                }
                acc->vid = true;
                acc->w = rd32(d + 4);
                acc->h = hh;
            } else if (type == FCC('a', 'u', 'd', 's') && !acc->aud) {
                if (size < 16) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                uint32_t tagf = rd16(d), ch = rd16(d + 2), rate = rd32(d + 4), bits = rd16(d + 14);
                if (tagf == 1 || tagf == 0x55) {   // codec khac (AAC...): bo qua, coi nhu chi co video
                    if (rate == 0 || ch < 1 || ch > 2 || (tagf == 1 && bits != 8 && bits != 16)) {
                        return ESP_ERR_NOT_SUPPORTED;
                    }
                    acc->aud = true;
                    o->a_fmt = (uint16_t)tagf;
                    o->a_ch = (uint8_t)ch;
                    o->a_rate = rate;
                    o->a_bits = (uint8_t)bits;
                }
            }
        }
        size_t adv = 8 + (size_t)size + (size & 1);
        if (adv > end - pos) {
            break;   // byte dem cuoi list co the thieu
        }
        pos += adv;
    }
    return ESP_OK;
}

static esp_err_t avi_hdrl(const uint8_t *buf, size_t pos, size_t end, avi_info_t *o, avi_acc_t *acc)
{
    while (pos < end) {
        uint32_t tag, size;
        if (!avi_hdr(buf, end, pos, &tag, &size)) {
            break;   // 1-7 byte le cuoi list
        }
        if (size > end - pos - 8) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        const uint8_t *d = buf + pos + 8;
        if (tag == FCC('a', 'v', 'i', 'h')) {
            if (size < 40) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            o->us_per_frame = rd32(d);
            o->frames = rd32(d + 16);
            acc->w = rd32(d + 32);
            acc->h = rd32(d + 36);
            acc->avih = true;
        } else if (tag == FCC('L', 'I', 'S', 'T') && size >= 4 && rd32(d) == FCC('s', 't', 'r', 'l')) {
            esp_err_t e = avi_strl(buf, pos + 12, pos + 8 + size, o, acc);
            if (e != ESP_OK) {
                return e;
            }
        }
        size_t adv = 8 + (size_t)size + (size & 1);
        if (adv > end - pos) {
            break;
        }
        pos += adv;
    }
    return ESP_OK;
}

esp_err_t avi_parse_header(const uint8_t *buf, size_t len, avi_info_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!buf) {
        return ESP_ERR_INVALID_ARG;
    }
    if (len < 12) {   // chua du de ket luan: tien to khop thi can them byte
        static const uint8_t magic[12] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'A', 'V', 'I', ' '};
        for (size_t i = 0; i < len; i++) {
            if ((i < 4 || i >= 8) && buf[i] != magic[i]) {
                return ESP_ERR_NOT_SUPPORTED;
            }
        }
        return ESP_ERR_INVALID_SIZE;
    }
    if (rd32(buf) != FCC('R', 'I', 'F', 'F') || rd32(buf + 8) != FCC('A', 'V', 'I', ' ')) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    avi_acc_t acc = {0};
    bool have_hdrl = false, have_movi = false;
    size_t pos = 12;
    while (pos < len) {
        uint32_t tag, size;
        if (!avi_hdr(buf, len, pos, &tag, &size)) {
            break;
        }
        if (tag == FCC('L', 'I', 'S', 'T')) {
            if (size < 4) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            if (len - pos < 12) {
                break;
            }
            uint32_t lt = rd32(buf + pos + 8);
            if (lt == FCC('h', 'd', 'r', 'l')) {
                if (size > len - pos - 8) {
                    return ESP_ERR_INVALID_SIZE;   // hdrl bi cat: doc them
                }
                esp_err_t e = avi_hdrl(buf, pos + 12, pos + 8 + size, out, &acc);
                if (e != ESP_OK) {
                    return e;
                }
                have_hdrl = true;
            } else if (lt == FCC('m', 'o', 'v', 'i')) {
                if (!have_hdrl) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                out->movi_off = (uint32_t)(pos + 12);
                out->movi_len = size - 4;
                have_movi = true;
            }
        } else if (tag == FCC('i', 'd', 'x', '1') && have_movi) {
            out->idx_off = (uint32_t)(pos + 8);
            out->idx_len = size;
            break;
        }
        uint64_t next = (uint64_t)pos + 8 + size + (size & 1);
        if (next >= len) {
            break;
        }
        pos = (size_t)next;
    }
    if (!have_movi) {
        return ESP_ERR_INVALID_SIZE;   // het buffer ma chua toi movi, cau truc hop le toi day
    }
    if (!acc.avih || !acc.vid) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (acc.w == 0 || acc.h == 0 || acc.w > 320 || acc.h > 240) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (out->us_per_frame == 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    out->w = (uint16_t)acc.w;
    out->h = (uint16_t)acc.h;
    return ESP_OK;
}

int avi_next_chunk(const uint8_t *buf, size_t len, size_t *pos, avi_chunk_t *out)
{
    size_t p = *pos;
    for (;;) {
        uint32_t tag, size;
        if (p >= len || !avi_hdr(buf, len, p, &tag, &size)) {
            *pos = len;
            return 0;
        }
        if (tag == FCC('i', 'd', 'x', '1')) {   // bo qua, con du lieu sau no thi (OpenDML) duyet tiep
            if (size > len - p - 8) {
                *pos = len;
                return 0;
            }
            p += 8 + (size_t)size + (size & 1);
            continue;
        }
        if (tag == FCC('L', 'I', 'S', 'T') || tag == FCC('R', 'I', 'F', 'F')) {
            if (size < 4 || len - p < 12) {
                return -1;
            }
            uint32_t lt = rd32(buf + p + 8);
            if (lt == FCC('r', 'e', 'c', ' ') || lt == FCC('m', 'o', 'v', 'i') || lt == FCC('A', 'V', 'I', 'X')) {
                p += 12;   // di vao trong (rec, movi cua OpenDML, RIFF AVIX)
                continue;
            }
        }
        if (size > len - p - 8) {
            return -1;
        }
        size_t next = p + 8 + (size_t)size + (size & 1);
        if (next > len) {
            next = len;   // thieu byte dem o cuoi file
        }
        uint8_t k = 0;
        if ((tag >> 16 & 0xFF) == 'd' && ((tag >> 24) == 'c' || (tag >> 24) == 'b')) {
            k = 'v';
        } else if ((tag >> 16 & 0xFF) == 'w' && (tag >> 24) == 'b') {
            k = 'a';
        }
        if (k) {
            out->kind = k;
            out->off = (uint32_t)(p + 8);
            out->len = size;
            *pos = next;
            return 1;
        }
        p = next;
    }
}
