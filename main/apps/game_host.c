// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/game_host.h"
#include "ui/font_vi.h"

#include "nvs.h"
#include "ui/alerts.h"
#include "ui/app_mgr.h"
#include "ui/ctrlcenter.h"
#include "ui/theme.h"

static const game_desc_t *s_cur;
static lv_timer_t *s_watch;   // game ngang: báo thức reo → thoát về dọc
static void (*s_exit_cb)(void);

void game_host_set_exit_cb(void (*cb)(void))
{
    s_exit_cb = cb;
}

uint32_t game_best_get(const char *key)
{
    uint32_t v = 0;
    nvs_handle_t h;
    if (key && nvs_open("games", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, key, &v);
        nvs_close(h);
    }
    return v;
}

bool game_best_submit(const char *key, best_kind_t kind, uint32_t value)
{
    if (!key || kind == BEST_NONE || value == 0) {
        return false;
    }
    uint32_t old = game_best_get(key);
    bool better = old == 0 || (kind == BEST_HIGH ? value > old : value < old);
    if (!better) {
        return false;
    }
    nvs_handle_t h;
    if (nvs_open("games", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, key, value);
        nvs_commit(h);
        nvs_close(h);
    }
    return true;
}

const game_desc_t *game_host_current(void)
{
    return s_cur;
}

static void set_landscape(bool on)
{
    lv_display_set_rotation(NULL, on ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
    if (on) {
        lv_obj_add_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_pop(void)
{
    const game_desc_t *g = s_cur;
    s_cur = NULL;
    if (s_watch) {
        lv_timer_delete(s_watch);
        s_watch = NULL;
    }
    if (g && g->destroy) {
        g->destroy();
    }
    if (g && g->landscape) {
        set_landscape(false);
    }
    if (s_exit_cb) {
        s_exit_cb();
    }
}

static void watch_cb(lv_timer_t *t)
{
    (void)t;
    if (alerts_ringing()) {
        app_mgr_back_page();   // → on_pop → xoay lại dọc, lớp phủ báo thức hiện ra
    }
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    app_mgr_back_page();
}

void game_host_launch(const game_desc_t *g)
{
    if (!g || s_cur) {
        return;
    }
    if (!g->landscape) {
        lv_obj_t *content = app_mgr_push_page_ex(g->name, on_pop);
        if (!content) {
            return;
        }
        s_cur = g;
        g->create(content);
        return;
    }
    ctrlcenter_close(false);
    set_landscape(true);
    lv_obj_t *root = app_mgr_push_fullscreen(on_pop);
    if (!root) {
        set_landscape(false);
        return;
    }
    s_cur = g;
    lv_obj_t *area = lv_obj_create(root);   // vùng game, nút X nằm trên cùng
    lv_obj_remove_style_all(area);
    // lv_pct: kich thuoc cua root chua duoc tinh (layout chua chay) -> lv_obj_get_width() = 0
    lv_obj_set_size(area, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(area, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(area, APP_MGR_NO_BACK_GESTURE);   // kéo từ mép trái là điều khiển game
    g->create(area);

    lv_obj_t *x = lv_obj_create(root);
    lv_obj_remove_style_all(x);
    lv_obj_set_size(x, 28, 28);
    lv_obj_set_pos(x, 4, 4);
    lv_obj_set_style_radius(x, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(x, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(x, 40, 0);
    lv_obj_set_ext_click_area(x, 6);
    lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(x, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(x, close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *xl = lv_label_create(x);
    lv_label_set_text(xl, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_font(xl, &font_vi_14, 0);
    lv_obj_center(xl);

    s_watch = lv_timer_create(watch_cb, 250, NULL);
}
