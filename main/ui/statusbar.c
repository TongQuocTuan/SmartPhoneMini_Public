// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Thanh trạng thái Dot-Matrix: trái giờ mono, giữa chấm AI, phải Wi-Fi 3 chấm + Pin %.
#include "ui/statusbar.h"
#include "ui/font_vi.h"
#include "ui/kit.h"
#include "ui/lockscreen.h"
#include "ui/theme.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "board.h"
#include "sys/timesync.h"
#include "sys/wifi_mgr.h"
#include "sys/xiaozhi.h"

static lv_obj_t *s_bar;
static lv_obj_t *s_time;
static lv_obj_t *s_ai_dot;
static lv_obj_t *s_wifi_dots;
static lv_obj_t *s_bat_pct;
static lv_obj_t *s_bat_gauge;
static lv_timer_t *s_timer;

static bool s_ai_active;
static bool s_ai_blink;
static int s_wifi_bars = -1;
static int s_bat_ema = -1;
static int s_bat_shown = -2;
static char s_time_cache[16];

static void wifi_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_width = 0;

    lv_color_t c_on  = theme_c_ink();
    lv_color_t c_off = theme_c_border();
    int bars = s_wifi_bars;

    // 3 cột chấm tăng dần (1, 2, 3 chấm theo cường độ sóng)
    for (int col = 0; col < 3; col++) {
        bool lit = (bars > col);
        dsc.bg_color = lit ? c_on : c_off;
        int dots = col + 1;
        for (int d = 0; d < dots; d++) {
            int32_t x = coords.x1 + col * 5;
            int32_t y = coords.y2 - 2 - d * 4;
            lv_area_t a = {x, y, x + 2, y + 2};
            lv_draw_rect(layer, &dsc, &a);
        }
    }
}

static void bat_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_width = 0;

    int pct = s_bat_shown < 0 ? 0 : s_bat_shown;
    int filled = (pct * 4 + 50) / 100;
    if (pct > 0 && filled == 0) filled = 1;

    lv_color_t c_on  = (pct <= 20) ? theme_c_accent() : theme_c_ink();
    lv_color_t c_off = theme_c_border();

    int32_t cy = (coords.y1 + coords.y2) / 2 - 1;
    for (int i = 0; i < 4; i++) {
        dsc.bg_color = (i < filled) ? c_on : c_off;
        int32_t x = coords.x1 + i * 5;
        lv_area_t a = {x, cy, x + 2, cy + 2};
        lv_draw_rect(layer, &dsc, &a);
    }
}

static void apply_palette(void)
{
    if (!s_bar) return;
    lv_obj_set_style_text_color(s_time, theme_c_ink(), 0);
    lv_obj_set_style_text_color(s_bat_pct, (s_bat_shown >= 0 && s_bat_shown <= 20) ? theme_c_accent() : theme_c_muted(), 0);
    lv_obj_set_style_bg_color(s_ai_dot, theme_c_accent(), 0);
    lv_obj_invalidate(s_wifi_dots);
    lv_obj_invalidate(s_bat_gauge);
}

static void refresh_now(void)
{
    if (!s_bar) return;

    // 1. Giờ (ẩn trên màn khóa vì màn khóa đã có đồng hồ lớn)
    bool lock = lockscreen_is_active();
    if (lock) {
        if (!lv_obj_has_flag(s_time, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(s_time, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        if (lv_obj_has_flag(s_time, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(s_time, LV_OBJ_FLAG_HIDDEN);
        }
        char buf[16];
        if (timesync_is_valid()) {
            time_t now = time(NULL);
            struct tm tm;
            localtime_r(&now, &tm);
            kit_format_time(buf, sizeof(buf), &tm, false);
        } else {
            strcpy(buf, "--:--");
        }
        if (strcmp(buf, s_time_cache) != 0) {
            strcpy(s_time_cache, buf);
            lv_label_set_text(s_time, buf);
        }
    }

    // 2. Chấm AI (tự đồng bộ từ xz_get_state hoặc cờ đặt tay)
    bool ai = s_ai_active || (xz_get_state() != XZ_ST_IDLE);
    if (ai) {
        lv_obj_remove_flag(s_ai_dot, LV_OBJ_FLAG_HIDDEN);
        s_ai_blink = !s_ai_blink;
        lv_obj_set_style_bg_opa(s_ai_dot, s_ai_blink ? LV_OPA_COVER : LV_OPA_40, 0);
    } else {
        lv_obj_add_flag(s_ai_dot, LV_OBJ_FLAG_HIDDEN);
    }

    // 3. Wi-Fi 3 cột chấm
    int bars = wifi_mgr_signal_bars();
    if (bars != s_wifi_bars) {
        s_wifi_bars = bars;
        lv_obj_invalidate(s_wifi_dots);
    }

    // 4. Pin EMA
    int raw = board_battery_percent();
    if (raw >= 0) {
        if (s_bat_ema < 0) s_bat_ema = raw * 8;
        else s_bat_ema = (s_bat_ema * 7 + raw * 8) / 8;
        int pct = (s_bat_ema + 4) / 8;
        if (pct > 100) pct = 100;
        if (pct != s_bat_shown) {
            s_bat_shown = pct;
            char b[8];
            snprintf(b, sizeof(b), "%d%%", pct);
            lv_label_set_text(s_bat_pct, b);
            lv_obj_set_style_text_color(s_bat_pct, pct <= 20 ? theme_c_accent() : theme_c_muted(), 0);
            lv_obj_invalidate(s_bat_gauge);
        }
    } else if (s_bat_shown != -1) {
        s_bat_shown = -1;
        lv_label_set_text(s_bat_pct, "--%");
        lv_obj_invalidate(s_bat_gauge);
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    refresh_now();
}

void statusbar_init(void)
{
    if (s_bar) return;

    s_bar = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_bar);
    lv_obj_set_size(s_bar, THEME_SCREEN_W, THEME_STATUSBAR_H);
    lv_obj_set_pos(s_bar, 0, 0);
    lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_time = lv_label_create(s_bar);
    lv_obj_set_style_text_font(s_time, &font_vi_12, 0);
    lv_obj_align(s_time, LV_ALIGN_LEFT_MID, 10, 0);
    lv_label_set_text(s_time, "--:--");

    s_ai_dot = lv_obj_create(s_bar);
    lv_obj_remove_style_all(s_ai_dot);
    lv_obj_set_size(s_ai_dot, 6, 6);
    lv_obj_set_style_radius(s_ai_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_ai_dot, LV_OPA_COVER, 0);
    lv_obj_align(s_ai_dot, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(s_ai_dot, LV_OBJ_FLAG_HIDDEN);

    s_bat_gauge = lv_obj_create(s_bar);
    lv_obj_remove_style_all(s_bat_gauge);
    lv_obj_set_size(s_bat_gauge, 20, 12);
    lv_obj_align(s_bat_gauge, LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_add_event_cb(s_bat_gauge, bat_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    s_bat_pct = lv_label_create(s_bar);
    lv_obj_set_style_text_font(s_bat_pct, &font_vi_12, 0);
    lv_obj_align_to(s_bat_pct, s_bat_gauge, LV_ALIGN_OUT_LEFT_MID, -4, 0);
    lv_label_set_text(s_bat_pct, "--%");

    s_wifi_dots = lv_obj_create(s_bar);
    lv_obj_remove_style_all(s_wifi_dots);
    lv_obj_set_size(s_wifi_dots, 15, 13);
    lv_obj_align_to(s_wifi_dots, s_bat_pct, LV_ALIGN_OUT_LEFT_MID, -8, 0);
    lv_obj_add_event_cb(s_wifi_dots, wifi_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    apply_palette();
    theme_add_listener(apply_palette);
    refresh_now();
    s_timer = lv_timer_create(timer_cb, 1000, NULL);
}

void statusbar_set_visible(bool v)
{
    if (!s_bar) return;
    if (v) lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
    else   lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
}

void statusbar_refresh(void)
{
    refresh_now();
}

void statusbar_set_ai_active(bool active)
{
    s_ai_active = active;
    refresh_now();
}
