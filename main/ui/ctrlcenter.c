// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Control Center phong cách Nothing OS / Teenage Engineering Dot-Matrix.
// Đã sửa thiếu lv_image_cache_drop() trước lv_draw_buf_destroy() trên s_under/s_snap.
#include "ui/ctrlcenter.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/alerts.h"
#include "ui/kit.h"
#include "ui/notify.h"
#include "ui/theme.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "apps/apps.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "sys/settings.h"
#include "sys/timesync.h"
#include "sys/wifi_mgr.h"

void lv_image_cache_drop(const void *src);

#define SCR_W         THEME_SCREEN_W
#define SCR_H         THEME_SCREEN_H
#define OPEN_PX       (SCR_H / 4)
#define FLICK_V       4
#define CLOSE_DRAG_PX 50
#define ANIM_MS       220
#define PANEL_TINT    120

#define TILE_D        42
#define TILE_GAP      14
#define TILE_Y        66
#define N_TILES       4
#define BRIGHT_Y      132
#define VOL_Y         170
#define HDR_Y         214
#define LIST_BOTTOM   308
#define ROW_H         20

enum { T_WIFI, T_TORCH, T_LOCK, T_DND };

static lv_obj_t *s_panel;
static lv_obj_t *s_bg_img;
static lv_obj_t *s_time;
static lv_obj_t *s_date;
static lv_obj_t *s_tiles[N_TILES];
static lv_obj_t *s_tile_syms[N_TILES];
static lv_obj_t *s_slider;
static lv_obj_t *s_vslider;
static lv_obj_t *s_hdr;
static lv_obj_t *s_clr;
static lv_obj_t *s_list;
static lv_obj_t *s_empty;
static lv_obj_t *s_handle;
static lv_timer_t *s_timer;
static bool s_open;
static int32_t s_press_y;
static uint16_t s_prev_lock = 30;
static int8_t s_tile_cache[N_TILES] = {-1, -1, -1, -1};

static lv_draw_buf_t *s_snap;
static lv_obj_t *s_snap_img;
static uint64_t s_snap_hid;
static lv_draw_buf_t *s_under;
static lv_obj_t *s_under_img;

static void under_begin(void)
{
    lv_obj_t *scr = lv_screen_active();
    if (s_under || !scr) return;
    s_under = lv_snapshot_take(scr, LV_COLOR_FORMAT_RGB565);
    if (!s_under) return;
    s_under_img = lv_image_create(scr);
    lv_obj_remove_style_all(s_under_img);
    lv_obj_add_flag(s_under_img, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
    lv_obj_remove_flag(s_under_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_under_img, 0, 0);
    lv_obj_set_style_bg_color(s_under_img, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_under_img, LV_OPA_COVER, 0);
    lv_image_set_src(s_under_img, s_under);
}

static void under_end(void)
{
    if (s_under_img && lv_obj_is_valid(s_under_img)) {
        lv_obj_delete(s_under_img);
    }
    s_under_img = NULL;
    if (s_under) {
        lv_image_cache_drop(s_under);
        lv_draw_buf_destroy(s_under);
        s_under = NULL;
    }
}

static void snap_begin(void)
{
    if (s_snap || !s_panel) return;
    bool hidden = lv_obj_has_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    s_snap = lv_snapshot_take(s_panel, LV_COLOR_FORMAT_RGB565);
    if (hidden) lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    if (!s_snap) return;

    under_begin();
    uint32_t n = lv_obj_get_child_count(s_panel);
    s_snap_hid = 0;
    for (uint32_t i = 0; i < n && i < 64; i++) {
        lv_obj_t *c = lv_obj_get_child(s_panel, (int32_t)i);
        if (!lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) {
            s_snap_hid |= 1ULL << i;
            lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
        }
    }
    s_snap_img = lv_image_create(s_panel);
    lv_obj_remove_style_all(s_snap_img);
    lv_obj_set_pos(s_snap_img, 0, 0);
    lv_obj_remove_flag(s_snap_img, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(s_snap_img, s_snap);
}

static void snap_end(void)
{
    under_end();
    if (!s_snap) return;
    lv_obj_delete(s_snap_img);
    s_snap_img = NULL;
    lv_image_cache_drop(s_snap);
    lv_draw_buf_destroy(s_snap);
    s_snap = NULL;
    uint32_t n = lv_obj_get_child_count(s_panel);
    for (uint32_t i = 0; i < n && i < 64; i++) {
        if (s_snap_hid & (1ULL << i)) {
            lv_obj_remove_flag(lv_obj_get_child(s_panel, (int32_t)i), LV_OBJ_FLAG_HIDDEN);
        }
    }
    s_snap_hid = 0;
}

static void anim_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

static void set_panel_y(int32_t y)
{
    if (y > 0) y = 0;
    if (y < -SCR_H) y = -SCR_H;
    lv_obj_set_style_translate_y(s_panel, y, 0);
}

static void tile_set(int i, bool on)
{
    if (s_tile_cache[i] == (int8_t)on) return;
    s_tile_cache[i] = (int8_t)on;
    const dot_palette_t *p = theme_pal();
    lv_obj_t *t = s_tiles[i];
    lv_obj_set_style_bg_color(t, lv_color_hex(on ? p->accent_hex : p->surface_hex), 0);
    lv_obj_set_style_border_color(t, lv_color_hex(on ? p->accent_hex : p->border_hex), 0);
    lv_obj_set_style_text_color(s_tile_syms[i], lv_color_hex(on ? p->on_accent_hex : p->ink_hex), 0);
}

static void refresh_tiles(void)
{
    tile_set(T_WIFI,  wifi_mgr_is_enabled());
    tile_set(T_TORCH, torch_is_on());
    tile_set(T_LOCK,  settings_get_autolock_s() != 0);
    tile_set(T_DND,   notify_dnd());
}

static void refresh_clock(void)
{
    char t[16], d[48];
    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        kit_format_time(t, sizeof(t), &tm, false);
        i18n_date(d, sizeof(d), &tm, I18N_DATE_LONG);
    } else {
        strcpy(t, "--:--");
        strcpy(d, TR("Not synced"));
    }
    if (strcmp(lv_label_get_text(s_time), t) != 0) lv_label_set_text(s_time, t);
    if (strcmp(lv_label_get_text(s_date), d) != 0) lv_label_set_text(s_date, d);
}

static void list_rebuild(void)
{
    if (!s_list) return;
    lv_obj_clean(s_list);
    int n = notify_count();
    time_t now = time(NULL);
    for (int i = 0; i < n; i++) {
        const notify_item_t *it = notify_get(i);
        lv_obj_t *row = lv_obj_create(s_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), ROW_H);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *ic = lv_label_create(row);
        lv_label_set_text(ic, it->icon);
        theme_apply_accent_text(ic);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t *tx = lv_label_create(row);
        lv_label_set_text(tx, it->text);
        lv_label_set_long_mode(tx, LV_LABEL_LONG_MODE_DOTS);
        theme_apply_ink(tx);
        lv_obj_set_style_text_font(tx, &font_vi_12, 0);
        lv_obj_set_size(tx, 140, ROW_H);
        lv_obj_align(tx, LV_ALIGN_LEFT_MID, 22, 2);

        char ago[24];
        long s = (long)(now - it->when);
        if (s < 60) snprintf(ago, sizeof(ago), "%s", TR("now"));
        else if (s < 3600) snprintf(ago, sizeof(ago), TR("%ldm"), s / 60);
        else snprintf(ago, sizeof(ago), TR("%ldh"), s / 3600);

        lv_obj_t *ag = lv_label_create(row);
        lv_label_set_text(ag, ago);
        theme_apply_muted(ag);
        lv_obj_set_style_text_font(ag, &font_vi_12, 0);
        lv_obj_align(ag, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (n == 0) lv_obj_remove_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
}

static void on_theme_change(void)
{
    if (!s_panel) return;
    const lv_image_dsc_t *dim = theme_wallpaper_dim(PANEL_TINT);
    if (s_bg_img && dim) {
        lv_image_set_src(s_bg_img, dim);
    }
    for (int i = 0; i < N_TILES; i++) s_tile_cache[i] = -1;
    refresh_tiles();
    kit_slider_refresh_style(s_slider);
    kit_slider_refresh_style(s_vslider);
    lv_obj_set_style_bg_color(s_handle, theme_c_border(), 0);
    list_rebuild();
}

static void refresh_all(void)
{
    refresh_clock();
    refresh_tiles();
    lv_slider_set_value(s_slider, settings_get_brightness(), LV_ANIM_OFF);
    kit_volume_slider_sync(s_vslider);
    list_rebuild();
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    refresh_clock();
    refresh_tiles();
    kit_volume_slider_sync(s_vslider);
}

static void tile_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    switch (i) {
    case T_WIFI:
        wifi_mgr_set_enabled(!wifi_mgr_is_enabled());
        break;
    case T_TORCH:
        torch_set(!torch_is_on());
        if (!torch_is_on()) lv_slider_set_value(s_slider, settings_get_brightness(), LV_ANIM_OFF);
        break;
    case T_LOCK: {
        uint16_t cur = settings_get_autolock_s();
        if (cur != 0) {
            s_prev_lock = cur;
            settings_set_autolock_s(0);
        } else {
            settings_set_autolock_s(s_prev_lock ? s_prev_lock : 30);
        }
        break;
    }
    case T_DND:
        notify_set_dnd(!notify_dnd());
        break;
    default:
        break;
    }
    refresh_tiles();
}

static void slider_cb(lv_event_t *e)
{
    int32_t v = lv_slider_get_value(s_slider);
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) board_backlight_set((uint8_t)v);
    else settings_set_brightness((uint8_t)v);
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    notify_clear();
}

static void notify_changed(void)
{
    if (s_open) list_rebuild();
}

static void closed_cb(lv_anim_t *a)
{
    (void)a;
    snap_end();
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    s_open = false;
    lv_timer_pause(s_timer);
}

static void opened_cb(lv_anim_t *a)
{
    (void)a;
    snap_end();
}

static void slide_to(int32_t target)
{
    int32_t from = lv_obj_get_style_translate_y(s_panel, 0);
    lv_anim_delete(s_panel, anim_y_cb);
    if (from == target) {
        if (target != 0) closed_cb(NULL);
        else snap_end();
        return;
    }
    snap_begin();
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_panel);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_values(&a, from, target);
    lv_anim_set_duration(&a, ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, target != 0 ? closed_cb : opened_cb);
    lv_anim_start(&a);
}

static void show_panel(int32_t y)
{
    if (!s_open) {
        if (alerts_ringing()) return;
        s_open = true;
        refresh_all();
        lv_timer_resume(s_timer);
    }
    lv_anim_delete(s_panel, anim_y_cb);
    set_panel_y(y);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_panel);
}

bool ctrlcenter_is_open(void) { return s_open; }

void ctrlcenter_open(bool animate)
{
    if (!s_panel) return;
    if (!s_open) {
        show_panel(animate ? -SCR_H : 0);
        if (!s_open) return;
    }
    if (animate) {
        slide_to(0);
    } else {
        lv_anim_delete(s_panel, anim_y_cb);
        set_panel_y(0);
        snap_end();
    }
}

void ctrlcenter_close(bool animate)
{
    if (!s_panel || !s_open) return;
    if (animate) {
        slide_to(-SCR_H);
    } else {
        lv_anim_delete(s_panel, anim_y_cb);
        set_panel_y(-SCR_H);
        closed_cb(NULL);
    }
}

void ctrlcenter_pull(int phase, int32_t y, int32_t vy)
{
    if (!s_panel) return;
    if (phase == 0) {
        show_panel(y - SCR_H);
        if (s_open) snap_begin();
    } else if (!s_open) {
        return;
    } else if (phase == 1) {
        set_panel_y(y - SCR_H);
    } else if (y > OPEN_PX || vy >= FLICK_V) {
        slide_to(0);
    } else {
        slide_to(-SCR_H);
    }
}

void ctrlcenter_push(int phase, int32_t dy, int32_t vy)
{
    if (!s_panel || !s_open) return;
    if (phase == 0) {
        lv_anim_delete(s_panel, anim_y_cb);
        snap_begin();
    }
    if (phase < 2) {
        set_panel_y(dy < 0 ? dy : 0);
    } else if (dy < -CLOSE_DRAG_PX || vy <= -FLICK_V) {
        slide_to(-SCR_H);
    } else {
        slide_to(0);
    }
}

bool ctrlcenter_push_allowed(int32_t x, int32_t y)
{
    if (!s_open || !s_list) return false;
    lv_area_t a;
    lv_obj_get_coords(s_list, &a);
    bool in_list = !lv_obj_has_flag(s_list, LV_OBJ_FLAG_HIDDEN) &&
                   x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
    return !in_list || lv_obj_get_scroll_bottom(s_list) <= 0;
}

static void panel_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev || lv_event_get_target(e) != s_panel) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        s_press_y = p.y;
    } else if (code == LV_EVENT_PRESSING) {
        int32_t dy = p.y - s_press_y;
        if (dy < 0) snap_begin();
        set_panel_y(dy < 0 ? dy : 0);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        int32_t dy = p.y - s_press_y;
        if (dy < -CLOSE_DRAG_PX || v.y <= -FLICK_V) slide_to(-SCR_H);
        else slide_to(0);
    }
}

static const char *const k_tile_sym[N_TILES] = {LV_SYMBOL_WIFI, LV_SYMBOL_CHARGE, LV_SYMBOL_EYE_OPEN, LV_SYMBOL_MUTE};
static const char *const k_tile_txt[N_TILES] = {"Wi-Fi", "Torch", "Auto-lock", "Silent"};

static void build_panel(void)
{
    s_panel = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_panel);
    lv_obj_set_size(s_panel, SCR_W, SCR_H);
    lv_obj_set_pos(s_panel, 0, 0);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);

    const lv_image_dsc_t *dim = theme_wallpaper_dim(PANEL_TINT);
    if (dim) {
        s_bg_img = lv_image_create(s_panel);
        lv_image_set_src(s_bg_img, dim);
        lv_obj_set_pos(s_bg_img, 0, 0);
        lv_obj_remove_flag(s_bg_img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_bg_img, LV_OBJ_FLAG_IGNORE_LAYOUT);
    } else {
        lv_obj_set_style_bg_color(s_panel, theme_c_bg(), 0);
        lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    }

    lv_obj_add_event_cb(s_panel, panel_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_panel, panel_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_panel, panel_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_panel, panel_cb, LV_EVENT_PRESS_LOST, NULL);

    s_time = lv_label_create(s_panel);
    lv_obj_set_style_text_font(s_time, &font_dot_24, 0);
    theme_apply_ink(s_time);
    lv_obj_set_pos(s_time, 16, 12);

    s_date = lv_label_create(s_panel);
    lv_obj_set_style_text_font(s_date, &font_vi_12, 0);
    theme_apply_muted(s_date);
    lv_obj_set_pos(s_date, 16, 42);

    const int x0 = (SCR_W - N_TILES * TILE_D - (N_TILES - 1) * TILE_GAP) / 2;
    for (int i = 0; i < N_TILES; i++) {
        int x = x0 + i * (TILE_D + TILE_GAP);
        lv_obj_t *t = lv_obj_create(s_panel);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, TILE_D, TILE_D);
        lv_obj_set_pos(t, x, TILE_Y);
        lv_obj_set_style_radius(t, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(t, 1, 0);
        lv_obj_set_style_border_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_transform_scale(t, 235, LV_STATE_PRESSED);
        lv_obj_set_style_transform_pivot_x(t, TILE_D / 2, 0);
        lv_obj_set_style_transform_pivot_y(t, TILE_D / 2, 0);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *sym = lv_label_create(t);
        lv_label_set_text(sym, k_tile_sym[i]);
        lv_obj_set_style_text_font(sym, &font_vi_20, 0);
        lv_obj_center(sym);
        s_tiles[i] = t;
        s_tile_syms[i] = sym;

        lv_obj_t *l = lv_label_create(s_panel);
        lv_label_set_text(l, k_tile_txt[i]);
        lv_obj_set_width(l, TILE_D + TILE_GAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(l, &font_vi_12, 0);
        theme_apply_muted(l);
        lv_obj_set_pos(l, x - TILE_GAP / 2, TILE_Y + TILE_D + 4);
    }

    const int sw = SCR_W - 2 * x0;
    s_slider = kit_pill_slider(s_panel, sw, LV_SYMBOL_IMAGE, 5, 100);
    lv_obj_set_pos(s_slider, x0, BRIGHT_Y);
    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_PRESS_LOST, NULL);

    s_vslider = kit_volume_slider(s_panel, sw);
    lv_obj_set_pos(s_vslider, x0, VOL_Y);

    lv_obj_t *div = dot_divider_create(s_panel, sw);
    lv_obj_set_pos(div, x0, VOL_Y + 36);

    s_hdr = lv_label_create(s_panel);
    lv_label_set_text(s_hdr, "Notifications");
    lv_obj_set_style_text_font(s_hdr, &font_vi_12, 0);
    theme_apply_muted(s_hdr);
    lv_obj_set_pos(s_hdr, x0, HDR_Y);

    s_clr = lv_label_create(s_panel);
    lv_label_set_text(s_clr, "Clear all");
    lv_obj_set_style_text_font(s_clr, &font_vi_12, 0);
    theme_apply_accent_text(s_clr);
    lv_obj_add_flag(s_clr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_clr, 10);
    lv_obj_align(s_clr, LV_ALIGN_TOP_RIGHT, -x0, HDR_Y);
    lv_obj_add_event_cb(s_clr, clear_cb, LV_EVENT_CLICKED, NULL);

    s_list = lv_obj_create(s_panel);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, sw, LIST_BOTTOM - HDR_Y - 18);
    lv_obj_set_pos(s_list, x0, HDR_Y + 18);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);

    s_empty = lv_label_create(s_panel);
    lv_label_set_text(s_empty, "No notifications");
    lv_obj_set_style_text_font(s_empty, &font_vi_12, 0);
    theme_apply_muted(s_empty);
    lv_obj_set_pos(s_empty, x0, HDR_Y + 22);

    s_handle = lv_obj_create(s_panel);
    lv_obj_remove_style_all(s_handle);
    lv_obj_set_size(s_handle, 40, 4);
    lv_obj_set_style_radius(s_handle, 2, 0);
    lv_obj_set_style_bg_color(s_handle, theme_c_border(), 0);
    lv_obj_set_style_bg_opa(s_handle, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_handle, LV_ALIGN_BOTTOM_MID, 0, -5);
}

void ctrlcenter_init(void)
{
    if (s_panel) return;
    build_panel();
    s_timer = lv_timer_create(tick_cb, 1000, NULL);
    lv_timer_pause(s_timer);
    notify_set_listener(notify_changed);
    theme_add_listener(on_theme_change);
}
