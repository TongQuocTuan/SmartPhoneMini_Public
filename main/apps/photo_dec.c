// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Giai ma anh: JPEG (TJpgDec ban rieng co scale 1/2/4/8), PNG (LodePNG cua LVGL), BMP 24/32 bit.
// Moi bo dem o PSRAM. JPEG/BMP doc dong (khong nap ca file); PNG nap ca file + giai ma RGBA nen
// bi gioi han IMG_PNG_MAX_PX.
#include "apps/photo_dec.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lvgl.h"
#include "apps/photo_util.h"
#include "sys/sdcard.h"
#include "sys/tjpgd/pj_tjpgd.h"

#define PSRAM_CAPS     (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define JPEG_POOL      12288             // TJpgDec R0.03, FASTDECODE=2 can ~3.5 KB + 6 KB bang tra Huffman
#define PNG_FILE_MAX   (6u * 1024u * 1024u)

// LodePNG di kem LVGL (LV_USE_LODEPNG); khai bao lai de khong keo header noi bo.
unsigned lodepng_decode32(unsigned char **out, unsigned *w, unsigned *h, const unsigned char *in, size_t insize);

static const char *TAG = "photo_dec";

static void *ps_alloc(size_t n)
{
    return heap_caps_malloc(n, PSRAM_CAPS);
}

const char *photo_err_text(pd_err_t e)
{
    switch (e) {
    case PD_OK:            return "";
    case PD_ERR_OPEN:      return "Cannot open image";
    case PD_ERR_FORMAT:    return "Unsupported image";
    case PD_ERR_TOO_LARGE: return "Image too large";
    case PD_ERR_NOMEM:     return "Not enough memory";
    }
    return "Error";
}

// Kich thuoc toi thieu anh nguon sau thu nho can co de ra duoc bw x bh theo mode.
static void need_dims(uint32_t w, uint32_t h, uint32_t bw, uint32_t bh, pd_mode_t mode, uint32_t *nw, uint32_t *nh)
{
    if (mode == PD_FIT) {
        img_fit(w, h, bw, bh, nw, nh);
        return;
    }
    if ((uint64_t)w * bh > (uint64_t)h * bw) {   // rong hon: chieu cao quyet dinh
        *nh = bh;
        *nw = (uint32_t)(((uint64_t)w * bh + h - 1) / h);
    } else {
        *nw = bw;
        *nh = (uint32_t)(((uint64_t)h * bw + w - 1) / w);
    }
}

// Tu anh trung gian src (sw x sh, RGB565) ra ket qua cuoi. Tra lai src neu khong can doi (khong copy).
static pd_err_t finish(uint16_t *src, uint32_t sw, uint32_t sh, uint32_t bw, uint32_t bh, pd_mode_t mode,
                       uint16_t **out, uint32_t *ow, uint32_t *oh)
{
    uint32_t dw, dh, cx = 0, cy = 0, cw = sw, ch = sh;
    if (mode == PD_FIT) {
        img_fit(sw, sh, bw, bh, &dw, &dh);
    } else {
        dw = bw;
        dh = bh;
        img_cover_crop(sw, sh, bw, bh, &cx, &cy, &cw, &ch);
    }
    if (dw == sw && dh == sh && cx == 0 && cy == 0) {
        *out = src;
        *ow = sw;
        *oh = sh;
        return PD_OK;
    }
    uint16_t *dst = ps_alloc((size_t)dw * dh * 2);
    if (!dst) {
        free(src);
        return PD_ERR_NOMEM;
    }
    img_resample565(src, sw, cx, cy, cw, ch, dst, dw, dh);
    free(src);
    *out = dst;
    *ow = dw;
    *oh = dh;
    return PD_OK;
}

// ---------------------------------------------------------------- JPEG

typedef struct {
    FILE *f;
    uint16_t *buf;
    uint32_t w, h;   // kich thuoc buf (anh da thu nho)
} jctx_t;

static size_t j_in(JDEC *jd, uint8_t *buf, size_t n)
{
    jctx_t *c = (jctx_t *)jd->device;
    if (buf) {
        return fread(buf, 1, n, c->f);
    }
    return fseek(c->f, (long)n, SEEK_CUR) == 0 ? n : 0;
}

static int j_out(JDEC *jd, void *bitmap, JRECT *r)
{
    jctx_t *c = (jctx_t *)jd->device;
    const uint16_t *src = (const uint16_t *)bitmap;
    uint32_t rw = (uint32_t)(r->right - r->left + 1);
    for (uint32_t y = r->top; y <= r->bottom; y++, src += rw) {
        if (y >= c->h) {
            break;
        }
        uint32_t n = rw;
        if (r->left + n > c->w) {
            n = r->left < c->w ? c->w - r->left : 0;
        }
        memcpy(c->buf + (size_t)y * c->w + r->left, src, n * 2);
    }
    return 1;
}

static pd_err_t dec_jpeg(FILE *f, uint32_t bw, uint32_t bh, pd_mode_t mode,
                         uint16_t **out, uint32_t *ow, uint32_t *oh, uint32_t *sw, uint32_t *sh)
{
    void *pool = ps_alloc(JPEG_POOL);
    JDEC *jd = ps_alloc(sizeof(JDEC));
    if (!pool || !jd) {
        free(pool);
        free(jd);
        return PD_ERR_NOMEM;
    }
    jctx_t c = {.f = f};
    pd_err_t err = PD_OK;
    JRESULT r = jd_prepare(jd, j_in, pool, JPEG_POOL, &c);
    if (r != JDR_OK) {
        err = (r == JDR_MEM1) ? PD_ERR_NOMEM : PD_ERR_FORMAT;   // FMT3 = progressive
        goto done;
    }
    *sw = jd->width;
    *sh = jd->height;
    if (!img_dims_ok(IMG_JPEG, jd->width, jd->height)) {
        err = PD_ERR_TOO_LARGE;
        goto done;
    }
    uint32_t nw, nh;
    need_dims(jd->width, jd->height, bw, bh, mode, &nw, &nh);
    int s = img_jpeg_scale(jd->width, jd->height, nw, nh);
    c.w = img_scaled(jd->width, s);
    c.h = img_scaled(jd->height, s);
    c.buf = ps_alloc((size_t)c.w * c.h * 2);
    if (!c.buf) {
        err = PD_ERR_NOMEM;
        goto done;
    }
    memset(c.buf, 0, (size_t)c.w * c.h * 2);
    r = jd_decomp(jd, j_out, (uint8_t)s);
    if (r != JDR_OK && r != JDR_INP) {   // INP: file cut ngan -> van hien phan da giai ma
        free(c.buf);
        err = PD_ERR_FORMAT;
        goto done;
    }
    // TJpgDec lam tron xuong o MCU cuoi khi thu nho -> cot/hang cuoi (toi da 1) chua ghi: lap lai canh
    uint32_t fw = jd->width >> s, fh = jd->height >> s;
    if (fw >= 1 && fw < c.w) {
        for (uint32_t y = 0; y < c.h; y++) {
            for (uint32_t x = fw; x < c.w; x++) {
                c.buf[(size_t)y * c.w + x] = c.buf[(size_t)y * c.w + fw - 1];
            }
        }
    }
    if (fh >= 1 && fh < c.h) {
        for (uint32_t y = fh; y < c.h; y++) {
            memcpy(c.buf + (size_t)y * c.w, c.buf + (size_t)(fh - 1) * c.w, (size_t)c.w * 2);
        }
    }
    err = finish(c.buf, c.w, c.h, bw, bh, mode, out, ow, oh);
done:
    free(pool);
    free(jd);
    return err;
}

// ---------------------------------------------------------------- PNG

static pd_err_t dec_png(FILE *f, uint32_t bw, uint32_t bh, pd_mode_t mode,
                        uint16_t **out, uint32_t *ow, uint32_t *oh, uint32_t *sw, uint32_t *sh)
{
    uint8_t hdr[24];
    uint32_t w, h;
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) || !png_dims(hdr, sizeof(hdr), &w, &h)) {
        return PD_ERR_FORMAT;
    }
    *sw = w;
    *sh = h;
    if (!img_dims_ok(IMG_PNG, w, h)) {
        return PD_ERR_TOO_LARGE;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        return PD_ERR_OPEN;
    }
    long len = ftell(f);
    if (len <= 0 || (unsigned long)len > PNG_FILE_MAX) {
        return len <= 0 ? PD_ERR_OPEN : PD_ERR_TOO_LARGE;
    }
    rewind(f);
    uint8_t *data = ps_alloc((size_t)len);
    if (!data) {
        return PD_ERR_NOMEM;
    }
    if (fread(data, 1, (size_t)len, f) != (size_t)len) {
        free(data);
        return PD_ERR_OPEN;
    }
    // LVGL lodepng tra ve lv_draw_buf_t* (khong phai mang byte, xem sys/jar.c): du lieu RGBA
    // 8 bit/kenh trong dbuf->data, dong dac w*4.
    lv_draw_buf_t *dbuf = NULL;
    unsigned dw = 0, dh = 0;
    unsigned e = lodepng_decode32((unsigned char **)&dbuf, &dw, &dh, data, (size_t)len);
    free(data);
    if (e || !dbuf || dw != w || dh != h) {
        ESP_LOGW(TAG, "PNG %ux%u: lodepng error %u (%ux%u)", (unsigned)w, (unsigned)h, e, dw, dh);
        if (dbuf) {
            lv_draw_buf_destroy(dbuf);
        }
        return e == 83 ? PD_ERR_NOMEM : PD_ERR_FORMAT;   // 83 = loi cap phat cua LodePNG
    }
    size_t n = (size_t)w * h;
    uint16_t *own = ps_alloc(n * 2);
    if (!own) {
        lv_draw_buf_destroy(dbuf);
        return PD_ERR_NOMEM;
    }
    // RGBA8888 -> RGB565, tron alpha tren nen den.
    const uint8_t *rgba = dbuf->data;
    for (size_t k = 0; k < n; k++) {
        const uint8_t *p = rgba + k * 4;
        uint32_t a = p[3];
        own[k] = rgb565((uint8_t)(p[0] * a / 255), (uint8_t)(p[1] * a / 255), (uint8_t)(p[2] * a / 255));
    }
    lv_draw_buf_destroy(dbuf);
    return finish(own, w, h, bw, bh, mode, out, ow, oh);
}

// ---------------------------------------------------------------- BMP

#define BMP_SKIP_MAX (64L * 1024L)   // bo qua <= 64 KB bang fread thay vi fseek

static pd_err_t dec_bmp(FILE *f, uint32_t bw, uint32_t bh, pd_mode_t mode,
                        uint16_t **out, uint32_t *ow, uint32_t *oh, uint32_t *sw, uint32_t *sh)
{
    uint8_t hdr[BMP_HDR_SIZE];
    uint32_t w, h, off;
    int bpp;
    bool bottom_up;
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) || !bmp_parse(hdr, sizeof(hdr), &w, &h, &bpp, &off, &bottom_up)) {
        return PD_ERR_FORMAT;
    }
    *sw = w;
    *sh = h;
    if (!img_dims_ok(IMG_BMP, w, h)) {
        return PD_ERR_TOO_LARGE;
    }
    uint32_t dw, dh, cx = 0, cy = 0, cw = w, ch = h;
    if (mode == PD_FIT) {
        img_fit(w, h, bw, bh, &dw, &dh);
    } else {
        dw = bw;
        dh = bh;
        img_cover_crop(w, h, bw, bh, &cx, &cy, &cw, &ch);
    }
    uint32_t bpx = (uint32_t)bpp / 8;
    uint32_t row_bytes = (w * bpx + 3u) & ~3u;
    uint8_t *row = ps_alloc(row_bytes);
    uint16_t *dst = ps_alloc((size_t)dw * dh * 2);
    if (!row || !dst) {
        free(row);
        free(dst);
        return PD_ERR_NOMEM;
    }
    uint32_t stx = (uint32_t)(((uint64_t)cw << 16) / dw);
    uint32_t sty = (uint32_t)(((uint64_t)ch << 16) / dh);
    // Doc hang theo thu tu trong file (BMP bottom-up: duyet hang dich tu duoi len) va bo qua hang
    // thua bang fread: fseek tren SPIFFS (/data) phai quet bang tra, moi hang 1 lan seek lam treo
    // CPU toi watchdog. Chi seek khi nhay xa (the nho FAT seek re).
    long last = -1, pos = -1;   // pos: hang file se doc tiep theo (-1: chua biet)
    for (uint32_t i = 0; i < dh; i++) {
        uint32_t y = bottom_up ? dh - 1 - i : i;
        uint32_t yy = cy + (uint32_t)(((uint64_t)sty / 2 + (uint64_t)y * sty) >> 16);
        if (yy >= h) {
            yy = h - 1;
        }
        uint32_t fr = bottom_up ? (h - 1 - yy) : yy;
        if ((long)fr != last) {
            bool ok = true;
            if (pos < 0 || (long)fr < pos || ((long)fr - pos) * (long)row_bytes > BMP_SKIP_MAX) {
                ok = fseek(f, (long)off + (long)fr * (long)row_bytes, SEEK_SET) == 0;
                pos = (long)fr;
            }
            while (ok && pos < (long)fr) {
                ok = fread(row, 1, row_bytes, f) == row_bytes;
                pos++;
            }
            if (ok && fread(row, 1, row_bytes, f) == row_bytes) {
                pos = (long)fr + 1;
            } else {
                memset(row, 0, row_bytes);   // file cut: hang den
                pos = -1;
            }
            last = (long)fr;
        }
        uint16_t *o = dst + (size_t)y * dw;
        uint32_t fx = stx / 2;
        for (uint32_t x = 0; x < dw; x++, fx += stx) {
            uint32_t xx = cx + (fx >> 16);
            if (xx >= w) {
                xx = w - 1;
            }
            const uint8_t *p = row + xx * bpx;
            o[x] = rgb565(p[2], p[1], p[0]);   // BMP: B, G, R
        }
    }
    free(row);
    *out = dst;
    *ow = dw;
    *oh = dh;
    return PD_OK;
}

// ---------------------------------------------------------------- chung

pd_err_t photo_decode(const char *path, uint32_t bw, uint32_t bh, pd_mode_t mode,
                      uint16_t **out, uint32_t *ow, uint32_t *oh, uint32_t *sw, uint32_t *sh)
{
    uint32_t dsw = 0, dsh = 0;
    if (!sw) sw = &dsw;
    if (!sh) sh = &dsh;
    *out = NULL;
    *ow = *oh = 0;
    *sw = *sh = 0;
    img_type_t t = img_type_of(path);
    if (t == IMG_NONE || bw == 0 || bh == 0) {
        return PD_ERR_FORMAT;
    }
    bool sd = strncmp(path, SDCARD_ROOT, strlen(SDCARD_ROOT)) == 0;
    if (sd && !sdcard_io_begin()) {
        return PD_ERR_OPEN;
    }
    pd_err_t err = PD_ERR_OPEN;
    // Bo dem stdio tu cap o PSRAM (malloc <= 4 KB mac dinh roi vao RAM noi)
    char *vbuf = ps_alloc(8192);
    FILE *f = fopen(path, "rb");
    if (f) {
        if (vbuf) {
            setvbuf(f, vbuf, _IOFBF, 8192);
        }
        switch (t) {
        case IMG_JPEG: err = dec_jpeg(f, bw, bh, mode, out, ow, oh, sw, sh); break;
        case IMG_PNG:  err = dec_png(f, bw, bh, mode, out, ow, oh, sw, sh); break;
        case IMG_BMP:  err = dec_bmp(f, bw, bh, mode, out, ow, oh, sw, sh); break;
        default:       err = PD_ERR_FORMAT; break;
        }
        fclose(f);
    }
    free(vbuf);
    if (sd) {
        sdcard_io_end();
    }
    if (err != PD_OK) {
        ESP_LOGW(TAG, "%s: %s (%ux%u)", path, photo_err_text(err), (unsigned)*sw, (unsigned)*sh);
    }
    return err;
}
