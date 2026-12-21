// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic thuan cho app Photos / chup man hinh (khong LVGL, khong file).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IMG_MAX_DIM      4000            // canh dai toi da (JPEG/BMP)
#define IMG_PNG_MAX_PX   (1000u * 1000u) // PNG giai ma ca anh RGBA8888 -> gioi han so diem anh

typedef enum { IMG_NONE, IMG_JPEG, IMG_PNG, IMG_BMP } img_type_t;

img_type_t img_type_of(const char *name);
// 1..IMG_MAX_DIM moi canh (PNG con bi gioi han them IMG_PNG_MAX_PX).
bool img_dims_ok(img_type_t t, uint32_t w, uint32_t h);

// Kich thuoc lon nhat vua trong bw x bh, giu ti le, khong phong to; toi thieu 1x1.
void img_fit(uint32_t w, uint32_t h, uint32_t bw, uint32_t bh, uint32_t *ow, uint32_t *oh);
// Vung cat giua anh co ti le bw:bh (de phu kin bw x bh, vd hinh nen).
void img_cover_crop(uint32_t w, uint32_t h, uint32_t bw, uint32_t bh,
                    uint32_t *cx, uint32_t *cy, uint32_t *cw, uint32_t *ch);
// He so thu nho TJpgDec (0..3 = 1, 1/2, 1/4, 1/8): lon nhat ma anh sau thu nho van >= need_w x need_h.
int img_jpeg_scale(uint32_t w, uint32_t h, uint32_t need_w, uint32_t need_h);
// Kich thuoc anh JPEG sau thu nho 1/2^s (lam tron len, nhu TJpgDec).
static inline uint32_t img_scaled(uint32_t v, int s) { return (v + (1u << s) - 1u) >> s; }

// Lay mau gan nhat vung (cx,cy,cw,ch) cua src (stride tinh theo pixel) ra dst dw x dh, RGB565.
void img_resample565(const uint16_t *src, uint32_t sstride, uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
                     uint16_t *dst, uint32_t dw, uint32_t dh);

// BMP 24 bit, khong nen, hang tu duoi len. Header 54 byte. Moi hang canh 4 byte.
#define BMP_HDR_SIZE 54
uint32_t bmp_row_bytes24(uint32_t w);
void bmp_header24(uint8_t hdr[BMP_HDR_SIZE], uint32_t w, uint32_t h);

// Doc header BMP (>= 54 byte): w, h (duong), bpp (24/32), offset du lieu, bottom_up.
// false neu khong phai BMP 24/32 bit khong nen (BI_RGB hoac BI_BITFIELDS 32 bit).
bool bmp_parse(const uint8_t *hdr, size_t n, uint32_t *w, uint32_t *h, int *bpp, uint32_t *off, bool *bottom_up);
// PNG: doc w/h tu IHDR (>= 24 byte).
bool png_dims(const uint8_t *hdr, size_t n, uint32_t *w, uint32_t *h);

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

#ifdef __cplusplus
}
#endif
