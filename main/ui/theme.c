// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// DOT OS Design System: 4 bảng màu đổi sống + nền lưới Dot-Matrix RGB565 trong PSRAM.
#include "ui/theme.h"
#include "ui/font_vi.h"

#include <stdint.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "theme";

#define WP_W THEME_SCREEN_W
#define WP_H THEME_SCREEN_H
#define MAX_LISTENERS 8

static const dot_palette_t k_palettes[THEME_PALETTE_COUNT] = {
    [DOT_PAL_NOTHING_RED] = {
        .name           = "Nothing Red",
        .bg_hex         = 0x000000,
        .surface_hex    = 0x0E0E10,
        .surface_hi_hex = 0x1A1A1E,
        .dot_grid_hex   = 0x1F1F24,
        .border_hex     = 0x2E2E35,
        .ink_hex        = 0xF5F5F5,
        .muted_hex      = 0x8E8E93,
        .accent_hex     = 0xD71921,
        .on_accent_hex  = 0xFFFFFF,
        .good_hex       = 0x30D158,
        .warn_hex       = 0xFF9F0A,
        .is_light       = false,
    },
    [DOT_PAL_TE_ORANGE] = {
        .name           = "TE Orange",
        .bg_hex         = 0x0B0B0D,
        .surface_hex    = 0x151519,
        .surface_hi_hex = 0x222228,
        .dot_grid_hex   = 0x25252C,
        .border_hex     = 0x3A3A44,
        .ink_hex        = 0xF4F1EA,
        .muted_hex      = 0x9A9890,
        .accent_hex     = 0xFF5500,
        .on_accent_hex  = 0xFFFFFF,
        .good_hex       = 0x00C853,
        .warn_hex       = 0xFFD600,
        .is_light       = false,
    },
    [DOT_PAL_AMBER] = {
        .name           = "Amber Terminal",
        .bg_hex         = 0x080600,
        .surface_hex    = 0x141004,
        .surface_hi_hex = 0x221B08,
        .dot_grid_hex   = 0x2A2006,
        .border_hex     = 0x4D3B0C,
        .ink_hex        = 0xFFB000,
        .muted_hex      = 0x9E6E00,
        .accent_hex     = 0xFFD54F,
        .on_accent_hex  = 0x080600,
        .good_hex       = 0xFFB000,
        .warn_hex       = 0xFF6D00,
        .is_light       = false,
    },
    [DOT_PAL_PAPER] = {
        .name           = "Paper Light",
        .bg_hex         = 0xF2F1EC,
        .surface_hex    = 0xE6E4DC,
        .surface_hi_hex = 0xD8D5CC,
        .dot_grid_hex   = 0xCBC8BE,
        .border_hex     = 0xB2AFA4,
        .ink_hex        = 0x141414,
        .muted_hex      = 0x66645C,
        .accent_hex     = 0xD71921,
        .on_accent_hex  = 0xFFFFFF,
        .good_hex       = 0x1B8A3D,
        .warn_hex       = 0xD97706,
        .is_light       = true,
    },
};

static uint8_t s_pal_idx;
static uint16_t *s_wp_buf;
static lv_image_dsc_t s_wp_dsc;
static bool s_wp_ok;
static uint16_t *s_dim_buf;
static lv_image_dsc_t s_dim_dsc;
static uint8_t s_dim_opa;

static lv_style_t s_style_screen;
static lv_style_t s_style_card;
static lv_style_t s_style_card_hi;
static lv_style_t s_style_btn;
static lv_style_t s_style_btn_pressed;
static lv_style_t s_style_btn_accent;
static lv_style_t s_style_btn_accent_pressed;
static lv_style_t s_style_ink;
static lv_style_t s_style_muted;
static lv_style_t s_style_accent_txt;
static bool s_inited;

static theme_change_cb_t s_listeners[MAX_LISTENERS];
static int s_listener_cnt;

void lv_image_cache_drop(const void *src);

static inline uint16_t hex_to_565(uint32_t hex)
{
    uint32_t r = (hex >> 16) & 0xFF;
    uint32_t g = (hex >> 8) & 0xFF;
    uint32_t b = hex & 0xFF;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static void dot_bg_generate(uint16_t *dst, const dot_palette_t *p)
{
    const uint16_t c_bg = hex_to_565(p->bg_hex);
    const uint16_t c_dot = hex_to_565(p->dot_grid_hex);
    const uint16_t c_tick = hex_to_565(p->border_hex);

    for (int i = 0; i < WP_W * WP_H; i++) {
        dst[i] = c_bg;
    }

    // Lưới chấm vi mô chu kỳ 8 px (bắt đầu từ y=24 dưới thanh trạng thái)
    for (int y = 24; y < WP_H - 4; y += 8) {
        uint16_t *row0 = dst + y * WP_W;
        uint16_t *row1 = (y + 1 < WP_H) ? dst + (y + 1) * WP_W : NULL;
        for (int x = 8; x < WP_W - 4; x += 8) {
            row0[x] = c_dot;
            // Mỗi giao điểm lớn (bội số 32 px) vẽ chấm 2x2 nhẹ tạo cảm giác giấy kỹ thuật TE/Nothing
            if (((x & 31) == 8) && (((y - 24) & 31) == 0) && row1 && x + 1 < WP_W) {
                row0[x + 1] = c_dot;
                row1[x]     = c_dot;
                row1[x + 1] = c_dot;
            }
        }
    }

    // 4 dấu căn góc nhỏ tinh tế
    const int m = 4;
    for (int i = 0; i < 4; i++) {
        dst[(22) * WP_W + (m + i)] = c_tick;
        dst[(22 + i) * WP_W + m]   = c_tick;
        dst[(22) * WP_W + (WP_W - 1 - m - i)] = c_tick;
        dst[(22 + i) * WP_W + (WP_W - 1 - m)] = c_tick;
        dst[(WP_H - 1 - m) * WP_W + (m + i)] = c_tick;
        dst[(WP_H - 1 - m - i) * WP_W + m]   = c_tick;
        dst[(WP_H - 1 - m) * WP_W + (WP_W - 1 - m - i)] = c_tick;
        dst[(WP_H - 1 - m - i) * WP_W + (WP_W - 1 - m)] = c_tick;
    }
}

static void styles_apply_palette(const dot_palette_t *p)
{
    lv_color_t c_bg      = lv_color_hex(p->bg_hex);
    lv_color_t c_surf    = lv_color_hex(p->surface_hex);
    lv_color_t c_surf_hi = lv_color_hex(p->surface_hi_hex);
    lv_color_t c_border  = lv_color_hex(p->border_hex);
    lv_color_t c_ink     = lv_color_hex(p->ink_hex);
    lv_color_t c_muted   = lv_color_hex(p->muted_hex);
    lv_color_t c_accent  = lv_color_hex(p->accent_hex);
    lv_color_t c_on_acc  = lv_color_hex(p->on_accent_hex);

    lv_style_set_bg_color(&s_style_screen, c_bg);
    lv_style_set_text_color(&s_style_screen, c_ink);

    lv_style_set_bg_color(&s_style_card, c_surf);
    lv_style_set_border_color(&s_style_card, c_border);
    lv_style_set_text_color(&s_style_card, c_ink);

    lv_style_set_bg_color(&s_style_card_hi, c_surf_hi);
    lv_style_set_border_color(&s_style_card_hi, c_accent);
    lv_style_set_text_color(&s_style_card_hi, c_ink);

    lv_style_set_bg_color(&s_style_btn, c_surf);
    lv_style_set_border_color(&s_style_btn, c_border);
    lv_style_set_text_color(&s_style_btn, c_ink);

    lv_style_set_bg_color(&s_style_btn_pressed, c_surf_hi);
    lv_style_set_border_color(&s_style_btn_pressed, c_ink);

    lv_style_set_bg_color(&s_style_btn_accent, c_accent);
    lv_style_set_border_color(&s_style_btn_accent, c_accent);
    lv_style_set_text_color(&s_style_btn_accent, c_on_acc);

    lv_style_set_bg_color(&s_style_btn_accent_pressed, c_ink);
    lv_style_set_border_color(&s_style_btn_accent_pressed, c_ink);
    lv_style_set_text_color(&s_style_btn_accent_pressed, c_bg);

    lv_style_set_text_color(&s_style_ink, c_ink);
    lv_style_set_text_color(&s_style_muted, c_muted);
    lv_style_set_text_color(&s_style_accent_txt, c_accent);

    lv_display_t *disp = lv_display_get_default();
    if (disp) {
        lv_theme_t *th = lv_theme_default_init(disp, c_accent, c_ink, !p->is_light, &font_vi_14);
        lv_display_set_theme(disp, th);
        lv_obj_set_style_text_font(lv_display_get_layer_top(disp), &font_vi_14, 0);
        lv_obj_set_style_text_font(lv_display_get_layer_sys(disp), &font_vi_14, 0);
        lv_obj_set_style_text_color(lv_display_get_layer_top(disp), c_ink, 0);
        lv_obj_set_style_text_color(lv_display_get_layer_sys(disp), c_ink, 0);
    }

    lv_obj_report_style_change(&s_style_screen);
    lv_obj_report_style_change(&s_style_card);
    lv_obj_report_style_change(&s_style_card_hi);
    lv_obj_report_style_change(&s_style_btn);
    lv_obj_report_style_change(&s_style_btn_pressed);
    lv_obj_report_style_change(&s_style_btn_accent);
    lv_obj_report_style_change(&s_style_btn_accent_pressed);
    lv_obj_report_style_change(&s_style_ink);
    lv_obj_report_style_change(&s_style_muted);
    lv_obj_report_style_change(&s_style_accent_txt);
}

static void styles_init(void)
{
    lv_style_init(&s_style_screen);
    lv_style_set_bg_opa(&s_style_screen, LV_OPA_COVER);
    lv_style_set_text_font(&s_style_screen, &font_vi_14);

    lv_style_init(&s_style_card);
    lv_style_set_bg_opa(&s_style_card, LV_OPA_COVER);
    lv_style_set_border_width(&s_style_card, 1);
    lv_style_set_border_opa(&s_style_card, LV_OPA_COVER);
    lv_style_set_radius(&s_style_card, 10);
    lv_style_set_shadow_width(&s_style_card, 0);
    lv_style_set_outline_width(&s_style_card, 0);

    lv_style_init(&s_style_card_hi);
    lv_style_set_bg_opa(&s_style_card_hi, LV_OPA_COVER);
    lv_style_set_border_width(&s_style_card_hi, 1);
    lv_style_set_border_opa(&s_style_card_hi, LV_OPA_COVER);
    lv_style_set_radius(&s_style_card_hi, 10);
    lv_style_set_shadow_width(&s_style_card_hi, 0);
    lv_style_set_outline_width(&s_style_card_hi, 0);

    lv_style_init(&s_style_btn);
    lv_style_set_bg_opa(&s_style_btn, LV_OPA_COVER);
    lv_style_set_border_width(&s_style_btn, 1);
    lv_style_set_border_opa(&s_style_btn, LV_OPA_COVER);
    lv_style_set_radius(&s_style_btn, 8);
    lv_style_set_shadow_width(&s_style_btn, 0);
    lv_style_set_outline_width(&s_style_btn, 0);

    lv_style_init(&s_style_btn_pressed);
    lv_style_set_bg_opa(&s_style_btn_pressed, LV_OPA_COVER);
    lv_style_set_border_width(&s_style_btn_pressed, 1);

    lv_style_init(&s_style_btn_accent);
    lv_style_set_bg_opa(&s_style_btn_accent, LV_OPA_COVER);
    lv_style_set_border_width(&s_style_btn_accent, 1);
    lv_style_set_radius(&s_style_btn_accent, 8);
    lv_style_set_shadow_width(&s_style_btn_accent, 0);
    lv_style_set_outline_width(&s_style_btn_accent, 0);

    lv_style_init(&s_style_btn_accent_pressed);
    lv_style_set_bg_opa(&s_style_btn_accent_pressed, LV_OPA_COVER);

    lv_style_init(&s_style_ink);
    lv_style_init(&s_style_muted);
    lv_style_init(&s_style_accent_txt);

    styles_apply_palette(&k_palettes[0]);
}

static void dim_refresh(void);

void theme_init(void)
{
    if (s_inited) return;
    s_inited = true;
    styles_init();

    const size_t sz = (size_t)WP_W * WP_H * sizeof(uint16_t);
    s_wp_buf = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_wp_buf) {
        ESP_LOGE(TAG, "PSRAM alloc failed for dot background (%u B)", (unsigned)sz);
        return;
    }
    dot_bg_generate(s_wp_buf, &k_palettes[0]);

    s_wp_dsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
    s_wp_dsc.header.cf     = LV_COLOR_FORMAT_RGB565;
    s_wp_dsc.header.flags  = 0;
    s_wp_dsc.header.w      = WP_W;
    s_wp_dsc.header.h      = WP_H;
    s_wp_dsc.header.stride = WP_W * sizeof(uint16_t);
    s_wp_dsc.data_size     = sz;
    s_wp_dsc.data          = (const uint8_t *)s_wp_buf;
    s_wp_ok = true;
    ESP_LOGI(TAG, "DOT OS theme ready (%s)", k_palettes[0].name);
}

uint8_t theme_palette_index(void)
{
    return s_pal_idx;
}

const char *theme_palette_name(uint8_t idx)
{
    return idx < THEME_PALETTE_COUNT ? k_palettes[idx].name : "";
}

const dot_palette_t *theme_palette_at(uint8_t idx)
{
    return &k_palettes[idx < THEME_PALETTE_COUNT ? idx : 0];
}

const dot_palette_t *theme_pal(void)
{
    return &k_palettes[s_pal_idx];
}

void theme_add_listener(theme_change_cb_t cb)
{
    if (!cb || s_listener_cnt >= MAX_LISTENERS) return;
    for (int i = 0; i < s_listener_cnt; i++) {
        if (s_listeners[i] == cb) return;
    }
    s_listeners[s_listener_cnt++] = cb;
}

void theme_set_palette(uint8_t idx)
{
    if (idx >= THEME_PALETTE_COUNT) idx = 0;
    bool changed = (idx != s_pal_idx);
    s_pal_idx = idx;

    const dot_palette_t *p = &k_palettes[idx];
    if (s_wp_ok) {
        dot_bg_generate(s_wp_buf, p);
        lv_image_cache_drop(&s_wp_dsc);
        dim_refresh();
    }
    styles_apply_palette(p);

    if (changed) {
        for (int i = 0; i < s_listener_cnt; i++) {
            s_listeners[i]();
        }
    }
    lv_obj_t *act = lv_screen_active();
    if (act) lv_obj_invalidate(act);
    lv_obj_t *top = lv_layer_top();
    if (top) lv_obj_invalidate(top);
}

const lv_image_dsc_t *theme_wallpaper(void)
{
    return s_wp_ok ? &s_wp_dsc : NULL;
}

const lv_image_dsc_t *theme_wallpaper_dim(uint8_t opa)
{
    if (!s_wp_ok) return NULL;
    const size_t n = (size_t)WP_W * WP_H;
    if (!s_dim_buf) {
        s_dim_buf = heap_caps_malloc(n * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_dim_buf) return NULL;
        s_dim_dsc = s_wp_dsc;
        s_dim_dsc.data = (const uint8_t *)s_dim_buf;
    }
    if (s_dim_opa != opa) {
        const dot_palette_t *p = &k_palettes[s_pal_idx];
        if (p->is_light) {
            // Với nền sáng Paper Light, dùng chính bề mặt nền dot chuẩn (hơi trầm hơn nhẹ)
            uint16_t c_bg  = hex_to_565(p->surface_hex);
            uint16_t c_dot = hex_to_565(p->border_hex);
            for (size_t i = 0; i < n; i++) s_dim_buf[i] = c_bg;
            for (int y = 8; y < WP_H; y += 8) {
                for (int x = 8; x < WP_W; x += 8) {
                    s_dim_buf[y * WP_W + x] = c_dot;
                }
            }
        } else {
            uint32_t keep = 32 - (((uint32_t)opa + 4) >> 3);
            for (size_t i = 0; i < n; i++) {
                uint32_t c = s_wp_buf[i];
                uint32_t px = (c | (c << 16)) & 0x07E0F81Fu;
                px = ((px * keep) >> 5) & 0x07E0F81Fu;
                s_dim_buf[i] = (uint16_t)((px >> 16) | px);
            }
        }
        s_dim_opa = opa;
        lv_image_cache_drop(&s_dim_dsc);
    }
    return &s_dim_dsc;
}

static void dim_refresh(void)
{
    if (s_dim_opa) {
        uint8_t o = s_dim_opa;
        s_dim_opa = 0;
        theme_wallpaper_dim(o);
    }
}

void theme_apply_card(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_card, 0);
}

void theme_apply_card_hi(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_card_hi, 0);
}

void theme_apply_button(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_btn, 0);
    lv_obj_add_style(obj, &s_style_btn_pressed, LV_STATE_PRESSED);
}

void theme_apply_accent_button(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_btn_accent, 0);
    lv_obj_add_style(obj, &s_style_btn_accent_pressed, LV_STATE_PRESSED);
}

void theme_apply_ink(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_ink, 0);
}

void theme_apply_muted(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_muted, 0);
}

void theme_apply_accent_text(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_accent_txt, 0);
}

lv_obj_t *theme_add_wallpaper(lv_obj_t *parent)
{
    if (!s_wp_ok) {
        lv_obj_add_style(parent, &s_style_screen, 0);
        return NULL;
    }
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, &s_wp_dsc);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(img, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_move_to_index(img, 0);
    return img;
}

lv_obj_t *theme_create_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(scr);
    lv_obj_add_style(scr, &s_style_screen, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    theme_add_wallpaper(scr);
    return scr;
}
