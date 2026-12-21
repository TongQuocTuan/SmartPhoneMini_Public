// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Giai ma anh JPEG/PNG/BMP tu file thanh RGB565 (PSRAM), thu nho ngay khi giai ma.
// Chay trong task nen (doc the nho, co the mat vai giay voi anh lon). Khong goi LVGL.
// Tu giu sdcard_io_begin/end khi duong dan nam tren /sdcard.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PD_OK = 0,
    PD_ERR_OPEN,        // khong mo / doc duoc file (hoac khong co the)
    PD_ERR_FORMAT,      // khong ho tro (JPEG progressive, BMP nen...)
    PD_ERR_TOO_LARGE,   // vuot IMG_MAX_DIM / IMG_PNG_MAX_PX
    PD_ERR_NOMEM,
} pd_err_t;

typedef enum {
    PD_FIT,     // vua trong bw x bh, giu ti le, khong phong to
    PD_COVER,   // dung bw x bh, cat giua (hinh nen, thumbnail vuong)
} pd_mode_t;

// *out: buffer RGB565 PSRAM (*ow x *oh), nguoi goi free(). *sw/*sh (co the NULL): kich thuoc goc.
pd_err_t photo_decode(const char *path, uint32_t bw, uint32_t bh, pd_mode_t mode,
                      uint16_t **out, uint32_t *ow, uint32_t *oh, uint32_t *sw, uint32_t *sh);
const char *photo_err_text(pd_err_t e);

#ifdef __cplusplus
}
#endif
