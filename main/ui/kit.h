// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Bộ widget dùng chung cho các app (kính, nút, bàn phím, định dạng giờ theo cài đặt 12/24h).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// Thẻ kính bo 16, rộng 100 %, flex cột, không cuộn.
lv_obj_t *kit_card(lv_obj_t *parent);
// Nút pill cao 36; bg đục, hoặc lv_color_black() = kính.
lv_obj_t *kit_button(lv_obj_t *parent, const char *txt, lv_color_t bg);
// Nút kính tròn 34 px trên thanh tiêu đề của trang chứa content (căn phải).
lv_obj_t *kit_title_button(lv_obj_t *content, const char *sym, lv_color_t color, lv_event_cb_t cb, void *user);
// Style bàn phím kính tối (như Notes).
void kit_style_keyboard(lv_obj_t *kb);
// 24h: "14:05" / "14:05:09"; 12h: "2:05 PM" / "2:05:09 PM" (theo settings_get_24h()).
void kit_format_time(char *buf, size_t n, const struct tm *tm, bool seconds);

// Thanh pill ngang cao 30 px kieu Control Center (nen trang opa 64, phan chon trang opa 230,
// khong knob, icon `sym` ben trai). Dung chung cho do sang va am luong.
lv_obj_t *kit_pill_slider(lv_obj_t *parent, int32_t w, const char *sym, int32_t min, int32_t max);
// Thanh am luong (0..100): keo -> audio_set_volume ngay, tha -> settings_set_volume; icon MUTE khi 0.
lv_obj_t *kit_volume_slider(lv_obj_t *parent, int32_t w);
// Dong bo gia tri + icon tu audio_get_volume() (khi am luong doi o cho khac).
void kit_volume_slider_sync(lv_obj_t *slider);

#ifdef __cplusplus
}
#endif
