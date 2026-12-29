// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// DOT OS Design System: 4 bảng màu đổi sống (Nothing Red, TE Orange, Amber Terminal, Paper Light)
// + hình nền lưới Dot-Matrix RGB565 trong PSRAM + style dùng chung.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define THEME_SCREEN_W      240
#define THEME_SCREEN_H      320
#define THEME_STATUSBAR_H   20
#define THEME_PALETTE_COUNT 4

typedef enum {
    DOT_PAL_NOTHING_RED = 0,
    DOT_PAL_TE_ORANGE   = 1,
    DOT_PAL_AMBER       = 2,
    DOT_PAL_PAPER       = 3,
} dot_palette_id_t;

typedef struct {
    const char *name;
    uint32_t bg_hex;
    uint32_t surface_hex;
    uint32_t surface_hi_hex;
    uint32_t dot_grid_hex;
    uint32_t border_hex;
    uint32_t ink_hex;
    uint32_t muted_hex;
    uint32_t accent_hex;
    uint32_t on_accent_hex;
    uint32_t good_hex;
    uint32_t warn_hex;
    bool     is_light;
} dot_palette_t;

void theme_init(void);

// Bảng màu động
uint8_t theme_palette_index(void);
const char *theme_palette_name(uint8_t idx);
const dot_palette_t *theme_palette_at(uint8_t idx);
const dot_palette_t *theme_pal(void);
void theme_set_palette(uint8_t idx);

// Đăng ký nhận thông báo khi đổi palette (tối đa 8 listener tĩnh)
typedef void (*theme_change_cb_t)(void);
void theme_add_listener(theme_change_cb_t cb);

// Tiện ích màu nhanh theo palette hiện tại
static inline lv_color_t theme_c_bg(void)         { return lv_color_hex(theme_pal()->bg_hex); }
static inline lv_color_t theme_c_surface(void)    { return lv_color_hex(theme_pal()->surface_hex); }
static inline lv_color_t theme_c_surface_hi(void) { return lv_color_hex(theme_pal()->surface_hi_hex); }
static inline lv_color_t theme_c_dot_grid(void)   { return lv_color_hex(theme_pal()->dot_grid_hex); }
static inline lv_color_t theme_c_border(void)     { return lv_color_hex(theme_pal()->border_hex); }
static inline lv_color_t theme_c_ink(void)        { return lv_color_hex(theme_pal()->ink_hex); }
static inline lv_color_t theme_c_muted(void)      { return lv_color_hex(theme_pal()->muted_hex); }
static inline lv_color_t theme_c_accent(void)     { return lv_color_hex(theme_pal()->accent_hex); }
static inline lv_color_t theme_c_on_accent(void)  { return lv_color_hex(theme_pal()->on_accent_hex); }
static inline lv_color_t theme_c_good(void)       { return lv_color_hex(theme_pal()->good_hex); }
static inline lv_color_t theme_c_warn(void)       { return lv_color_hex(theme_pal()->warn_hex); }

// Alias màu cho code cũ
#define THEME_ACCENT  theme_c_accent()
#define THEME_ORANGE  theme_c_warn()
#define THEME_GREEN   theme_c_good()
#define THEME_RED     theme_c_accent()

// Nền Dot-Matrix (RGB565 240x320 trong PSRAM)
const lv_image_dsc_t *theme_wallpaper(void);
const lv_image_dsc_t *theme_wallpaper_dim(uint8_t opa);
lv_obj_t *theme_add_wallpaper(lv_obj_t *parent);
lv_obj_t *theme_create_screen(void);

// Style dùng chung (tự đổi màu khi đổi palette!)
void theme_apply_card(lv_obj_t *obj);
void theme_apply_card_hi(lv_obj_t *obj);
void theme_apply_button(lv_obj_t *obj);
void theme_apply_accent_button(lv_obj_t *obj);
void theme_apply_ink(lv_obj_t *obj);
void theme_apply_muted(lv_obj_t *obj);
void theme_apply_accent_text(lv_obj_t *obj);

// Alias tương thích
static inline void theme_apply_glass(lv_obj_t *obj)        { theme_apply_card(obj); }
static inline void theme_apply_glass_button(lv_obj_t *obj) { theme_apply_button(obj); }

#ifdef __cplusplus
}
#endif
