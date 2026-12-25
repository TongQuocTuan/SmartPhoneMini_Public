// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Bộ widget thống nhất phong cách Nothing OS / Teenage Engineering Dot-Matrix.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// Thẻ Dot-Matrix (nền surface, viền 1px border, bo 10, rộng 100%, flex cột, không cuộn)
lv_obj_t *kit_card(lv_obj_t *parent);

// Nhãn tiêu đề nhóm uppercase kiểu Nothing/TE ("● APPEARANCE")
lv_obj_t *kit_section_label(lv_obj_t *parent, const char *txt);

// Nút DOT OS cao 36; bg = lv_color_black() -> nút viền dot thường; khác -> nút màu đặc
lv_obj_t *kit_button(lv_obj_t *parent, const char *txt, lv_color_t bg);
// Nút nhấn nổi bật dùng màu accent động theo palette hiện tại
lv_obj_t *kit_accent_button(lv_obj_t *parent, const char *txt);

// Nút hành động vuông bo nhẹ 32x32 trên thanh tiêu đề (căn phải)
lv_obj_t *kit_title_button(lv_obj_t *content, const char *sym, lv_color_t color, lv_event_cb_t cb, void *user);

// Công tắc bật/tắt tròn kiểu Nothing OS (đỏ accent khi ON)
lv_obj_t *kit_dot_switch(lv_obj_t *parent);

// Bàn phím phẳng theo palette + gõ Tiếng Việt Telex
void kit_style_keyboard(lv_obj_t *kb);

// Định dạng giờ theo cài đặt 12h/24h
void kit_format_time(char *buf, size_t n, const struct tm *tm, bool seconds);

// Thanh trượt chấm ngang kiểu TE/Nothing (cao 30 px) cho độ sáng & âm lượng
lv_obj_t *kit_pill_slider(lv_obj_t *parent, int32_t w, const char *sym, int32_t min, int32_t max);
lv_obj_t *kit_volume_slider(lv_obj_t *parent, int32_t w);
void kit_volume_slider_sync(lv_obj_t *slider);
// Cập nhật lại màu thanh trượt sau khi đổi palette
void kit_slider_refresh_style(lv_obj_t *slider);

#ifdef __cplusplus
}
#endif
