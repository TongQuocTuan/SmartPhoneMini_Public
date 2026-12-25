// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Thanh trạng thái dùng chung trên lv_layer_top(), cao 20 px, phong cách Dot-Matrix.
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void statusbar_init(void);
void statusbar_set_visible(bool v);
void statusbar_refresh(void);
void statusbar_set_ai_active(bool active);

#ifdef __cplusplus
}
#endif
