// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Màn hình chính DOT OS: Trang 1 Widget Hub (Clock, Weather, XiaoZhi AI) + Trang 2 App Grid + Dot Dock.
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void home_init(void);
lv_obj_t *home_screen(void);
void home_rebuild(void);
int  home_page_count(void);
void home_set_page(int page, bool animate);

#ifdef __cplusplus
}
#endif
