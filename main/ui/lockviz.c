// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Pho nhac man khoa. Xem lockviz.h.
//
// Canvas RGB565 240 x LV_H (PSRAM, cap lan dau hien) nam trong khoi noi dung man khoa. Moi khung: chep cac
// hang hinh nen dung sau canvas (theo vi tri tren man, ke ca khi dang keo de mo khoa -> khong lo mep), roi
// cong mau bao hoa 32 cot + dinh + phan chieu. Canvas duc nen LVGL khong ve hinh nen phia duoi.
// Khong ve khi man tat / da mo khoa (huy dang ky musicfx) hoac khi tam dung va cot da tat het.
#include "ui/lockviz.h"

#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sys/player.h"
#include "sys/settings.h"
#include "ui/font_vi.h"
#include "ui/idle.h"
#include "ui/musicfx.h"
#include "ui/theme.h"

static const char *TAG = "lockviz";

#define LV_W      240
#define LV_H      112
#define LV_Y      146                // vi tri canvas trong khoi noi dung (duoi gio + widget thoi tiet)
#define BASE      74                 // day cot (toa do canvas)
#define BAR_MAX   64.0f
#define BAR_W     5
#define BAR_STEP  7
#define BAR_X0    ((LV_W - MUSICFX_NB * BAR_STEP + (BAR_STEP - BAR_W)) / 2)
#define REFL      0.38f              // chieu dai phan chieu / chieu cao cot

static lv_obj_t *s_content, *s_canvas, *s_title;
static uint16_t *s_fb;
static bool s_on;
static bool s_quiet;                 // khung truoc da ve toan cot tat (tam dung): khong ve lai
static int32_t s_last_ty;
static uint32_t s_frames;
static char s_cur[120];

static inline void add_px(uint16_t *p, uint32_t rgb, int k)
{
    uint16_t d = *p;
    int r = (d >> 11) + (int)((((rgb >> 16) & 0xFF) * (uint32_t)k) >> 11);
    int g = ((d >> 5) & 0x3F) + (int)((((rgb >> 8) & 0xFF) * (uint32_t)k) >> 10);
    int b = (d & 0x1F) + (int)(((rgb & 0xFF) * (uint32_t)k) >> 11);
    *p = (uint16_t)(((r > 31 ? 31 : r) << 11) | ((g > 63 ? 63 : g) << 5) | (b > 31 ? 31 : b));
}

static void copy_background(void)
{
    // Vi tri that tren man = LV_Y + translate_y cua khoi noi dung
    int32_t y0 = LV_Y + lv_obj_get_style_translate_y(s_content, 0);
    const lv_image_dsc_t *wp = theme_wallpaper();
    for (int y = 0; y < LV_H; y++) {
        uint16_t *dst = s_fb + y * LV_W;
        int sy = (int)y0 + y;
        if (wp && sy >= 0 && sy < (int)wp->header.h) {
            memcpy(dst, wp->data + (size_t)sy * wp->header.stride, LV_W * 2);
        } else {
            memset(dst, 0, LV_W * 2);
        }
    }
}

static void title_update(void)
{
    char t[64], a[48], s[120];
    player_title(t, sizeof(t));
    player_artist(a, sizeof(a));
    snprintf(s, sizeof(s), LV_SYMBOL_AUDIO "  %s%s%s", t, a[0] ? " - " : "", a);
    if (strcmp(s, s_cur) != 0) {
        strcpy(s_cur, s);
        lv_label_set_text(s_title, s);
    }
}

static void on_fx(const musicfx_t *fx)
{
    if (!s_on || !s_fb || idle_screen_state() == IDLE_OFF) {
        return;
    }
    bool quiet = !fx->live;
    for (int b = 0; quiet && b < MUSICFX_NB; b++) {
        quiet = fx->band[b] < 0.004f && fx->peak[b] < 0.004f;
    }
    int32_t ty = lv_obj_get_style_translate_y(s_content, 0);
    if (quiet && s_quiet && ty == s_last_ty) {
        return;   // tam dung, da ve trang thai tat o dung vi tri: giu khung
    }
    s_quiet = quiet;
    s_last_ty = ty;

    copy_background();
    for (int b = 0; b < MUSICFX_NB; b++) {
        int x0 = BAR_X0 + b * BAR_STEP;
        uint32_t col = musicfx_hue_rgb(fx->hue + (float)b * 6.0f);
        int h = 2 + (int)(fx->band[b] * BAR_MAX);
        int boost = (int)(fx->pulse * 50.0f);
        for (int i = 0; i < h; i++) {
            uint16_t *row = s_fb + (BASE - 1 - i) * LV_W + x0;
            int k = 130 + (int)(126.0f * (float)i / BAR_MAX) + boost;
            for (int x = 0; x < BAR_W; x++) {
                add_px(row + x, col, (x == 0 || x == BAR_W - 1) ? k * 2 / 3 : k);
            }
        }
        int rl = (int)((float)h * REFL);
        for (int i = 0; i < rl; i++) {
            uint16_t *row = s_fb + (BASE + 1 + i) * LV_W + x0;
            int k = 80 * (rl - i) / rl;
            for (int x = 0; x < BAR_W; x++) {
                add_px(row + x, col, k);
            }
        }
        int py = BASE - 4 - (int)(fx->peak[b] * BAR_MAX);
        if (py >= 0 && fx->peak[b] > 0.01f) {
            for (int x = 0; x < BAR_W; x++) {
                add_px(s_fb + py * LV_W + x0 + x, 0xFFFFFF, 210);
                add_px(s_fb + (py + 1) * LV_W + x0 + x, 0xFFFFFF, 120);
            }
        }
    }
    lv_obj_invalidate(s_canvas);
    s_frames++;
    if ((s_frames & 15) == 0) {
        title_update();
    }
}

static void show(bool on)
{
    if (on == s_on) {
        return;
    }
    if (on && !s_fb) {
        s_fb = heap_caps_aligned_alloc(64, LV_W * LV_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_fb) {
            ESP_LOGW(TAG, "no PSRAM");
            return;
        }
        lv_canvas_set_buffer(s_canvas, s_fb, LV_W, LV_H, LV_COLOR_FORMAT_RGB565);
    }
    if (on && !musicfx_add(on_fx)) {
        return;
    }
    s_on = on;
    s_quiet = false;
    if (on) {
        s_cur[0] = '\0';
        title_update();
        copy_background();
        lv_obj_remove_flag(s_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_title, LV_OBJ_FLAG_HIDDEN);
    } else {
        musicfx_remove(on_fx);
        lv_obj_add_flag(s_canvas, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_title, LV_OBJ_FLAG_HIDDEN);
    }
}

void lockviz_attach(lv_obj_t *content)
{
    s_content = content;
    s_canvas = lv_canvas_create(content);
    lv_obj_remove_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_canvas, 0, LV_Y);
    lv_obj_add_flag(s_canvas, LV_OBJ_FLAG_HIDDEN);

    s_title = lv_label_create(content);
    lv_obj_set_style_text_font(s_title, &font_vi_14, 0);
    lv_obj_set_style_text_color(s_title, lv_color_white(), 0);
    lv_obj_set_style_text_opa(s_title, 230, 0);
    lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(s_title, LV_W - 32, 18);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_pos(s_title, 16, LV_Y + 102);   // ngay duoi phan chieu (day cot 74 + 24)
    lv_label_set_text(s_title, "");
    lv_obj_add_flag(s_title, LV_OBJ_FLAG_HIDDEN);
}

void lockviz_sync(bool lock_active)
{
    if (!s_canvas) {
        return;
    }
    show(lock_active && settings_get_lock_viz() && player_state() != PLAYER_STOPPED &&
         idle_screen_state() != IDLE_OFF);
}

