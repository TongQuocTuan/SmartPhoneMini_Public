// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Màn khoá: screen riêng, giờ lớn + ngày + "Swipe up to unlock". Kéo lên để mở.
// Mọi hàm gọi trong ngữ cảnh LVGL.
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void lockscreen_init(void);
void lockscreen_show(bool animate);            // khoá: nạp màn khoá (animate: trượt xuống từ trên)
bool lockscreen_is_active(void);               // true từ lúc khoá tới khi mở khoá xong
void lockscreen_unlock_animated(void);          // mở khoá như vuốt lên

#ifdef __cplusplus
}
#endif
