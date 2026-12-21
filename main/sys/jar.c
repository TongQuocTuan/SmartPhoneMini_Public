// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "sys/jar.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "miniz.h"
#include "lvgl.h"
#include "src/libs/lodepng/lodepng.h"

static const char *TAG = "jar";

#define EOCD_SIG 0x06054b50u
#define CDIR_SIG 0x02014b50u
#define LOCAL_SIG 0x04034b50u
#define EOCD_MIN 22
#define MAX_COMMENT 65535
#define MAX_MANIFEST 16384
#define MAX_ENTRY_NAME 255
#define MAX_PNG_DIM 256

typedef struct {
    uint16_t method;
    uint32_t csize, usize, lho;
} zent_t;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void *psram_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

// Doc dung n byte tai off.
static bool read_at(FILE *f, long off, void *buf, size_t n)
{
    return fseek(f, off, SEEK_SET) == 0 && fread(buf, 1, n, f) == n;
}

// Tim central directory; tra offset + so muc.
static bool find_cdir(FILE *f, long fsize, long *cd_off, long *cd_size, int *count)
{
    if (fsize < EOCD_MIN) return false;
    long span = EOCD_MIN + MAX_COMMENT;
    if (span > fsize) span = fsize;
    uint8_t *buf = psram_alloc((size_t)span);
    if (!buf) return false;
    bool ok = false;
    if (read_at(f, fsize - span, buf, (size_t)span)) {
        for (long i = span - EOCD_MIN; i >= 0; i--) {
            if (rd32(buf + i) != EOCD_SIG) continue;
            int n = rd16(buf + i + 10);
            long sz = (long)rd32(buf + i + 12);
            long off = (long)rd32(buf + i + 16);
            if (sz < 0 || off < 0 || off + sz > fsize) continue;
            *count = n;
            *cd_size = sz;
            *cd_off = off;
            ok = true;
            break;
        }
    }
    free(buf);
    return ok;
}

// Tim entry theo ten trong central directory.
static esp_err_t find_entry(FILE *f, long fsize, const char *name, zent_t *ent)
{
    long cd_off, cd_size;
    int count;
    if (!find_cdir(f, fsize, &cd_off, &cd_size, &count)) return ESP_ERR_NOT_FOUND;
    size_t want = strlen(name);
    if (want == 0 || want > MAX_ENTRY_NAME) return ESP_ERR_NOT_FOUND;
    long pos = cd_off, end = cd_off + cd_size;
    for (int i = 0; i < count; i++) {
        uint8_t h[46];
        if (pos + 46 > end || !read_at(f, pos, h, sizeof(h)) || rd32(h) != CDIR_SIG) return ESP_ERR_NOT_FOUND;
        size_t nlen = rd16(h + 28), elen = rd16(h + 30), clen = rd16(h + 32);
        long next = pos + 46 + (long)nlen + (long)elen + (long)clen;
        if (next > end) return ESP_ERR_NOT_FOUND;
        if (nlen == want) {
            char nm[MAX_ENTRY_NAME + 1];
            if (fread(nm, 1, nlen, f) != nlen) return ESP_ERR_NOT_FOUND;
            if (memcmp(nm, name, nlen) == 0) {
                if (rd16(h + 8) & 1) return ESP_ERR_NOT_FOUND;  // ma hoa
                ent->method = rd16(h + 10);
                ent->csize = rd32(h + 20);
                ent->usize = rd32(h + 24);
                ent->lho = rd32(h + 42);
                return ESP_OK;
            }
        }
        pos = next;
    }
    return ESP_ERR_NOT_FOUND;
}

static esp_err_t extract_from(FILE *f, long fsize, const char *entry, uint8_t **data, size_t *len, size_t max_len)
{
    zent_t e;
    esp_err_t r = find_entry(f, fsize, entry, &e);
    if (r != ESP_OK) return r;
    if (e.usize > max_len) return ESP_ERR_INVALID_SIZE;
    if (e.method != 0 && e.method != 8) return ESP_ERR_NOT_SUPPORTED;
    if (e.method == 0 && e.csize != e.usize) return ESP_ERR_INVALID_RESPONSE;
    if (e.csize > (size_t)e.usize + (e.usize >> 3) + 1024) return ESP_ERR_INVALID_SIZE;  // deflate khong phinh vay

    uint8_t lh[30];
    if (!read_at(f, (long)e.lho, lh, sizeof(lh)) || rd32(lh) != LOCAL_SIG) return ESP_ERR_INVALID_RESPONSE;
    long doff = (long)e.lho + 30 + rd16(lh + 26) + rd16(lh + 28);
    if (doff + (long)e.csize > fsize) return ESP_ERR_INVALID_RESPONSE;

    uint8_t *out = psram_alloc((size_t)e.usize + 1);
    if (!out) return ESP_ERR_NO_MEM;
    if (e.method == 0) {
        if (!read_at(f, doff, out, e.usize)) {
            free(out);
            return ESP_ERR_INVALID_RESPONSE;
        }
    } else {
        uint8_t *src = psram_alloc((size_t)e.csize + 1);
        if (!src) {
            free(out);
            return ESP_ERR_NO_MEM;
        }
        // tinfl_decompress_mem_to_mem dat bo giai nen ~11 KB tren stack -> tran stack cua task goi;
        // dung tinfl_decompress voi bo giai nen o PSRAM.
        bool good = false;
        tinfl_decompressor *dec = psram_alloc(sizeof(tinfl_decompressor));
        if (dec && read_at(f, doff, src, e.csize)) {
            tinfl_init(dec);
            size_t in_n = e.csize, out_n = e.usize;
            tinfl_status st = tinfl_decompress(dec, src, &in_n, out, out, &out_n,
                                               TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
            good = (st == TINFL_STATUS_DONE && out_n == e.usize);
        }
        free(dec);
        free(src);
        if (!good) {
            free(out);
            return ESP_ERR_INVALID_RESPONSE;
        }
    }
    out[e.usize] = 0;
    *data = out;
    *len = e.usize;
    return ESP_OK;
}

esp_err_t jar_extract(const char *jar_path, const char *entry, uint8_t **data, size_t *len, size_t max_len)
{
    if (!jar_path || !entry || !data || !len) return ESP_ERR_INVALID_ARG;
    *data = NULL;
    *len = 0;
    FILE *f = fopen(jar_path, "rb");
    if (!f) return ESP_ERR_NOT_FOUND;
    esp_err_t r = ESP_ERR_NOT_FOUND;
    if (fseek(f, 0, SEEK_END) == 0) {
        long fsize = ftell(f);
        if (fsize > 0) r = extract_from(f, fsize, entry, data, len, max_len);
    }
    fclose(f);
    return r;
}

// ---- manifest ----

static void copy_trim(char *dst, size_t dn, const char *s, size_t n)
{
    while (n && isspace((unsigned char)*s)) { s++; n--; }
    while (n && isspace((unsigned char)s[n - 1])) n--;
    if (n >= dn) n = dn - 1;
    memcpy(dst, s, n);
    dst[n] = 0;
}

// Go bo CR va noi dong ("\n " -> noi tiep), tra do dai moi.
static size_t unfold(char *d, size_t n)
{
    size_t w = 0;
    for (size_t r = 0; r < n; r++) {
        if (d[r] == '\r') continue;
        if (d[r] == '\n' && r + 1 < n && d[r + 1] == ' ') { r++; continue; }
        d[w++] = d[r];
    }
    d[w] = 0;
    return w;
}

static void parse_manifest(char *text, jar_info_t *out, bool *has_name, bool *has_m1)
{
    char icon_attr[96] = "", m1[256] = "";
    *has_name = *has_m1 = false;
    for (char *line = text; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *colon = strchr(line, ':');
        if (colon) {
            size_t kl = (size_t)(colon - line);
            const char *v = colon + 1;
            size_t vl = strlen(v);
            if (kl == 11 && strncasecmp(line, "MIDlet-Name", 11) == 0) {
                copy_trim(out->name, sizeof(out->name), v, vl);
                *has_name = out->name[0] != 0;
            } else if (kl == 13 && strncasecmp(line, "MIDlet-Vendor", 13) == 0) {
                copy_trim(out->vendor, sizeof(out->vendor), v, vl);
            } else if (kl == 14 && strncasecmp(line, "MIDlet-Version", 14) == 0) {
                copy_trim(out->version, sizeof(out->version), v, vl);
            } else if (kl == 11 && strncasecmp(line, "MIDlet-Icon", 11) == 0) {
                copy_trim(icon_attr, sizeof(icon_attr), v, vl);
            } else if (kl == 8 && strncasecmp(line, "MIDlet-1", 8) == 0) {
                copy_trim(m1, sizeof(m1), v, vl);
                *has_m1 = m1[0] != 0;
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    char icon2[96] = "";
    out->main_class[0] = 0;
    char *c1 = strchr(m1, ',');
    if (c1) {
        char *c2 = strchr(c1 + 1, ',');
        copy_trim(icon2, sizeof(icon2), c1 + 1, c2 ? (size_t)(c2 - c1 - 1) : strlen(c1 + 1));
        if (c2) copy_trim(out->main_class, sizeof(out->main_class), c2 + 1, strlen(c2 + 1));
    }
    const char *ic = icon_attr[0] ? icon_attr : icon2;
    while (*ic == '/') ic++;
    copy_trim(out->icon_path, sizeof(out->icon_path), ic, strlen(ic));
}

esp_err_t jar_read_info(const char *jar_path, jar_info_t *out)
{
    if (!jar_path || !out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    uint8_t *mf = NULL;
    size_t mlen = 0;
    esp_err_t r = jar_extract(jar_path, "META-INF/MANIFEST.MF", &mf, &mlen, MAX_MANIFEST);
    if (r != ESP_OK) {
        ESP_LOGW(TAG, "no manifest in %s (%s)", jar_path, esp_err_to_name(r));
        return ESP_ERR_NOT_FOUND;
    }
    mlen = unfold((char *)mf, mlen);
    bool has_name, has_m1;
    parse_manifest((char *)mf, out, &has_name, &has_m1);
    free(mf);
    return (has_name && has_m1) ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

// ---- icon ----

esp_err_t jar_icon_rgb565(const uint8_t *png, size_t len, uint16_t *out, int size)
{
    if (!png || !out || size < 1 || size > 256) return ESP_ERR_INVALID_ARG;
    LodePNGState st;
    lodepng_state_init(&st);
    unsigned w = 0, h = 0;
    unsigned err = lodepng_inspect(&w, &h, &st, png, len);
    lodepng_state_cleanup(&st);
    if (err || w == 0 || h == 0 || w > MAX_PNG_DIM || h > MAX_PNG_DIM) return ESP_FAIL;

    // LVGL lodepng tra ve lv_draw_buf_t* (khong phai mang byte); du lieu RGBA 8 bit/kenh, dong dac w*4.
    lv_draw_buf_t *dbuf = NULL;
    err = lodepng_decode32((unsigned char **)&dbuf, &w, &h, png, len);
    if (err || !dbuf) {
        if (dbuf) lv_draw_buf_destroy(dbuf);
        return ESP_FAIL;
    }
    const unsigned char *rgba = dbuf->data;
    unsigned m = w > h ? w : h;
    int dw = (int)((w * (unsigned)size) / m), dh = (int)((h * (unsigned)size) / m);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int ox = (size - dw) / 2, oy = (size - dh) / 2;
    for (int i = 0; i < size * size; i++) out[i] = 0;
    for (int y = 0; y < dh; y++) {
        unsigned sy = (unsigned)y * h / (unsigned)dh;
        for (int x = 0; x < dw; x++) {
            unsigned sx = (unsigned)x * w / (unsigned)dw;
            const unsigned char *p = rgba + 4 * ((size_t)sy * w + sx);
            unsigned a = p[3];
            unsigned r = p[0] * a / 255, g = p[1] * a / 255, b = p[2] * a / 255;
            out[(oy + y) * size + ox + x] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        }
    }
    lv_draw_buf_destroy(dbuf);
    return ESP_OK;
}
