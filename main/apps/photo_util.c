// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/photo_util.h"

#include <string.h>
#include <strings.h>

img_type_t img_type_of(const char *name)
{
    const char *dot = name ? strrchr(name, '.') : NULL;
    if (!dot) return IMG_NONE;
    if (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg")) return IMG_JPEG;
    if (!strcasecmp(dot, ".png")) return IMG_PNG;
    if (!strcasecmp(dot, ".bmp")) return IMG_BMP;
    return IMG_NONE;
}

bool img_dims_ok(img_type_t t, uint32_t w, uint32_t h)
{
    if (w == 0 || h == 0 || w > IMG_MAX_DIM || h > IMG_MAX_DIM) return false;
    if (t == IMG_PNG && (uint64_t)w * h > IMG_PNG_MAX_PX) return false;
    return true;
}

void img_fit(uint32_t w, uint32_t h, uint32_t bw, uint32_t bh, uint32_t *ow, uint32_t *oh)
{
    if (w == 0 || h == 0) {
        *ow = *oh = 1;
        return;
    }
    if (w <= bw && h <= bh) {
        *ow = w;
        *oh = h;
        return;
    }
    // so sanh w/bw voi h/bh bang nhan cheo (khong dung float)
    if ((uint64_t)w * bh >= (uint64_t)h * bw) {
        *ow = bw;
        *oh = (uint32_t)(((uint64_t)h * bw + w / 2) / w);
    } else {
        *oh = bh;
        *ow = (uint32_t)(((uint64_t)w * bh + h / 2) / h);
    }
    if (*ow == 0) *ow = 1;
    if (*oh == 0) *oh = 1;
}

void img_cover_crop(uint32_t w, uint32_t h, uint32_t bw, uint32_t bh,
                    uint32_t *cx, uint32_t *cy, uint32_t *cw, uint32_t *ch)
{
    if ((uint64_t)w * bh > (uint64_t)h * bw) {   // anh rong hon -> cat hai ben
        *ch = h;
        *cw = (uint32_t)(((uint64_t)h * bw + bh / 2) / bh);
        if (*cw == 0) *cw = 1;
        if (*cw > w) *cw = w;
        *cx = (w - *cw) / 2;
        *cy = 0;
    } else {                                      // anh cao hon -> cat tren duoi
        *cw = w;
        *ch = (uint32_t)(((uint64_t)w * bh + bw / 2) / bw);
        if (*ch == 0) *ch = 1;
        if (*ch > h) *ch = h;
        *cx = 0;
        *cy = (h - *ch) / 2;
    }
}

int img_jpeg_scale(uint32_t w, uint32_t h, uint32_t need_w, uint32_t need_h)
{
    int s = 0;
    while (s < 3 && img_scaled(w, s + 1) >= need_w && img_scaled(h, s + 1) >= need_h) {
        s++;
    }
    return s;
}

void img_resample565(const uint16_t *src, uint32_t sstride, uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
                     uint16_t *dst, uint32_t dw, uint32_t dh)
{
    if (!src || !dst || !dw || !dh || !cw || !ch) return;
    // Buoc co dinh 16.16, lay mau o tam o dich
    uint32_t sx = (uint32_t)(((uint64_t)cw << 16) / dw);
    uint32_t sy = (uint32_t)(((uint64_t)ch << 16) / dh);
    uint32_t fy = sy / 2;
    for (uint32_t y = 0; y < dh; y++, fy += sy) {
        uint32_t yy = fy >> 16;
        if (yy >= ch) yy = ch - 1;
        const uint16_t *row = src + (size_t)(cy + yy) * sstride + cx;
        uint16_t *out = dst + (size_t)y * dw;
        uint32_t fx = sx / 2;
        for (uint32_t x = 0; x < dw; x++, fx += sx) {
            uint32_t xx = fx >> 16;
            if (xx >= cw) xx = cw - 1;
            out[x] = row[xx];
        }
    }
}

uint32_t bmp_row_bytes24(uint32_t w)
{
    return (w * 3u + 3u) & ~3u;
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

void bmp_header24(uint8_t hdr[BMP_HDR_SIZE], uint32_t w, uint32_t h)
{
    uint32_t img = bmp_row_bytes24(w) * h;
    memset(hdr, 0, BMP_HDR_SIZE);
    hdr[0] = 'B';
    hdr[1] = 'M';
    put32(hdr + 2, BMP_HDR_SIZE + img);   // kich thuoc file
    put32(hdr + 10, BMP_HDR_SIZE);        // offset du lieu
    put32(hdr + 14, 40);                  // BITMAPINFOHEADER
    put32(hdr + 18, w);
    put32(hdr + 22, h);                   // duong = tu duoi len
    put16(hdr + 26, 1);                   // planes
    put16(hdr + 28, 24);                  // bpp
    put32(hdr + 30, 0);                   // BI_RGB
    put32(hdr + 34, img);
    put32(hdr + 38, 2835);                // 72 dpi
    put32(hdr + 42, 2835);
}

bool bmp_parse(const uint8_t *hdr, size_t n, uint32_t *w, uint32_t *h, int *bpp, uint32_t *off, bool *bottom_up)
{
    if (!hdr || n < BMP_HDR_SIZE || hdr[0] != 'B' || hdr[1] != 'M') return false;
    uint32_t dib = get32(hdr + 14);
    if (dib < 40) return false;
    int32_t iw = (int32_t)get32(hdr + 18);
    int32_t ih = (int32_t)get32(hdr + 22);
    uint16_t planes = get16(hdr + 26);
    uint16_t b = get16(hdr + 28);
    uint32_t comp = get32(hdr + 30);
    if (planes != 1 || iw <= 0 || ih == 0 || ih == INT32_MIN) return false;
    if (!(b == 24 && comp == 0) && !(b == 32 && (comp == 0 || comp == 3))) return false;
    *w = (uint32_t)iw;
    *bottom_up = ih > 0;
    *h = (uint32_t)(ih > 0 ? ih : -ih);
    *bpp = b;
    *off = get32(hdr + 10);
    return *off >= BMP_HDR_SIZE;
}

bool png_dims(const uint8_t *hdr, size_t n, uint32_t *w, uint32_t *h)
{
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!hdr || n < 24 || memcmp(hdr, sig, 8) != 0 || memcmp(hdr + 12, "IHDR", 4) != 0) return false;
    *w = ((uint32_t)hdr[16] << 24) | ((uint32_t)hdr[17] << 16) | ((uint32_t)hdr[18] << 8) | hdr[19];
    *h = ((uint32_t)hdr[20] << 24) | ((uint32_t)hdr[21] << 16) | ((uint32_t)hdr[22] << 8) | hdr[23];
    return true;
}
