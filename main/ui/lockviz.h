// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Pho nhac tren man khoa: 32 cot phat sang (cong mau len hinh nen) + phan chieu + ten bai, khi dang phat /
// tam dung nhac va Settings bat. Chay theo ui/musicfx (cung nhip, cung mau voi LED). Goi trong task LVGL.
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// Tao object (an) trong khoi noi dung man khoa (dich theo ngon tay khi vuot mo).
void lockviz_attach(lv_obj_t *content);
// Hien/an + dang ky musicfx theo trang thai hien tai. Man khoa goi khi khoa, mo khoa va moi giay.
void lockviz_sync(bool lock_active);

#ifdef __cplusplus
}
#endif
