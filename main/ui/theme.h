// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Theme "Liquid Glass": hình nền sinh bằng code (RGB565, PSRAM) + style kính dùng chung.
// Mọi hàm gọi trong ngữ cảnh LVGL (task LVGL hoặc đang giữ lvgl_port_lock).
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define THEME_ACCENT   lv_color_hex(0x0A84FF)
#define THEME_ORANGE   lv_color_hex(0xFF9F0A)
#define THEME_GREEN    lv_color_hex(0x30D158)
#define THEME_RED      lv_color_hex(0xFF453A)

#define THEME_SCREEN_W      240
#define THEME_SCREEN_H      320
#define THEME_STATUSBAR_H   20
#define THEME_WALLPAPER_COUNT 4

const char *theme_wallpaper_name(uint8_t idx);   // "Aurora", "Ocean", "Sunset", "Graphite"
uint8_t theme_wallpaper_index(void);
// Sinh lại hình nền vào cùng buffer PSRAM và vẽ lại màn hiện tại (mọi screen dùng chung ảnh).
void theme_set_wallpaper(uint8_t idx);
// Hinh nen tu anh (Photos -> Set as wallpaper): chi so luu trong settings (sau 4 hinh sinh bang code).
#define THEME_WALLPAPER_PHOTO THEME_WALLPAPER_COUNT
// Chep anh 240x320 RGB565 vao buffer hinh nen chung va ve lai; false neu chua co buffer.
bool theme_set_wallpaper_pixels(const uint16_t *px);

void theme_init(void);                         // tạo style dùng chung + sinh hình nền RGB565 240x320 vào PSRAM (heap_caps_malloc MALLOC_CAP_SPIRAM)
const lv_image_dsc_t *theme_wallpaper(void);   // NULL nếu không cấp phát được (khi đó screen dùng nền gradient)
// Hinh nen da phu den `opa` (tinh san trong PSRAM, tu tinh lai khi doi hinh nen). NULL neu khong co.
const lv_image_dsc_t *theme_wallpaper_dim(uint8_t opa);
void theme_apply_glass(lv_obj_t *obj);         // style glass: bg trắng opa ~25%, border 1px trắng opa ~50%, radius 20, không shadow
void theme_apply_glass_button(lv_obj_t *obj);  // như glass + trạng thái PRESSED opa cao hơn
lv_obj_t *theme_create_screen(void);           // screen có hình nền (lv_image) ở lớp dưới cùng, không cuộn

// Tiện ích: thêm hình nền (lv_image 240x320 tại 0,0, không clickable) làm con của parent.
// Dùng cho các lớp phủ toàn màn cần nền đục (vd. trang con của app). Trả về NULL nếu không có hình nền
// (khi đó parent được tô gradient dự phòng).
lv_obj_t *theme_add_wallpaper(lv_obj_t *parent);

#ifdef __cplusplus
}
#endif
