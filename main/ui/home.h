// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Màn hình chính: lưới app 3 cột x 2 hàng mỗi trang (vuốt ngang nếu > 6 app) + dock kính 3 app.
// Mọi hàm gọi trong ngữ cảnh LVGL.
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void home_init(void);
lv_obj_t *home_screen(void);
void home_rebuild(void);                       // dựng lại lưới + chấm trang từ app có sẵn + game đã cài; giữ trang hiện tại nếu còn
int home_page_count(void);
void home_set_page(int page, bool animate);    // chuyển trang lưới (như vuốt); bỏ qua nếu chỉ 1 trang

#ifdef __cplusplus
}
#endif
