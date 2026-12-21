// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Thông báo + banner.
// Banner: tấm kính 224x44 trên lv_layer_top, trượt y -50 → 24 (ease_out 220 ms), tự ẩn sau 3 s,
// banner mới thay nội dung banner đang hiện. Chạm banner → ẩn ngay.
// Nguồn có sẵn: lv_timer 1 s theo dõi wifi_mgr_get_state() đổi sang CONNECTED / FAILED
// (wifi_mgr chỉ có một khe callback, đã dùng cho Settings).
#include "ui/notify.h"
#include "ui/i18n.h"

#include <stdlib.h>
#include <string.h>
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "sys/wifi_mgr.h"
#include "ui/theme.h"

#define BANNER_W        224
#define BANNER_H        44
#define BANNER_Y        24
#define BANNER_HIDE_Y   (-50)
#define BANNER_ANIM_MS  220
#define BANNER_SHOW_MS  3000

static notify_item_t s_items[NOTIFY_MAX];
static int s_count;
static bool s_dnd;
static void (*s_listener)(void);

static lv_obj_t *s_banner;
static lv_obj_t *s_banner_icon;
static lv_obj_t *s_banner_text;
static lv_timer_t *s_hide_timer;
static wifi_mgr_state_t s_wifi_prev = WIFI_MGR_OFF;

static void anim_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

static void banner_hidden_cb(lv_anim_t *a)
{
    lv_obj_add_flag((lv_obj_t *)a->var, LV_OBJ_FLAG_HIDDEN);
}

static void banner_slide(bool show)
{
    int32_t from = lv_obj_get_style_translate_y(s_banner, 0);
    lv_anim_delete(s_banner, anim_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_banner);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_values(&a, from, show ? 0 : BANNER_HIDE_Y - BANNER_Y);
    lv_anim_set_duration(&a, BANNER_ANIM_MS);
    lv_anim_set_path_cb(&a, show ? lv_anim_path_ease_out : lv_anim_path_ease_in);
    if (!show) {
        lv_anim_set_completed_cb(&a, banner_hidden_cb);
    }
    lv_anim_start(&a);
}

static void banner_hide(void)
{
    if (s_hide_timer) {
        lv_timer_pause(s_hide_timer);
    }
    if (s_banner && !lv_obj_has_flag(s_banner, LV_OBJ_FLAG_HIDDEN)) {
        banner_slide(false);
    }
}

static void hide_timer_cb(lv_timer_t *t)
{
    (void)t;
    banner_hide();
}

static void banner_click_cb(lv_event_t *e)
{
    (void)e;
    banner_hide();
}

static void banner_show(const notify_item_t *it)
{
    if (!s_banner) {
        return;
    }
    lv_label_set_text(s_banner_icon, it->icon);
    lv_label_set_text(s_banner_text, it->text);
    bool was_hidden = lv_obj_has_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
    if (was_hidden) {
        lv_obj_set_style_translate_y(s_banner, BANNER_HIDE_Y - BANNER_Y, 0);
        lv_obj_remove_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_move_foreground(s_banner);
    banner_slide(true);
    lv_timer_reset(s_hide_timer);
    lv_timer_resume(s_hide_timer);
}

static void wifi_watch_cb(lv_timer_t *t)
{
    (void)t;
    wifi_mgr_state_t st = wifi_mgr_get_state();
    if (st != s_wifi_prev) {
        if (st == WIFI_MGR_CONNECTED) {
            char buf[64];
            snprintf(buf, sizeof(buf), TR("Connected to %s"), wifi_mgr_get_ssid());
            notify_post(LV_SYMBOL_WIFI, buf);
        } else if (st == WIFI_MGR_FAILED) {
            notify_post(LV_SYMBOL_WARNING, "Wi-Fi connection failed");
        }
        s_wifi_prev = st;
    }
}

void notify_init(void)
{
    if (s_banner) {
        return;
    }
    s_banner = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_banner);
    theme_apply_glass(s_banner);
    lv_obj_set_style_bg_color(s_banner, lv_color_hex(0x202028), 0);
    lv_obj_set_style_bg_opa(s_banner, 215, 0);   // đọc được trên mọi nền
    lv_obj_set_style_radius(s_banner, 16, 0);
    lv_obj_set_size(s_banner, BANNER_W, BANNER_H);
    lv_obj_align(s_banner, LV_ALIGN_TOP_MID, 0, BANNER_Y);
    lv_obj_remove_flag(s_banner, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_banner, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_banner, banner_click_cb, LV_EVENT_CLICKED, NULL);

    s_banner_icon = lv_label_create(s_banner);
    lv_obj_set_style_text_color(s_banner_icon, THEME_ACCENT, 0);
    lv_obj_align(s_banner_icon, LV_ALIGN_LEFT_MID, 12, 0);

    s_banner_text = lv_label_create(s_banner);
    lv_obj_set_width(s_banner_text, BANNER_W - 48);
    lv_label_set_long_mode(s_banner_text, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(s_banner_text, lv_color_white(), 0);
    lv_obj_align(s_banner_text, LV_ALIGN_LEFT_MID, 38, 0);

    s_hide_timer = lv_timer_create(hide_timer_cb, BANNER_SHOW_MS, NULL);
    lv_timer_pause(s_hide_timer);

    s_wifi_prev = wifi_mgr_get_state();
    lv_timer_create(wifi_watch_cb, 1000, NULL);
}

void notify_post(const char *icon, const char *text)
{
    if (s_count == NOTIFY_MAX) {
        s_count--;
    }
    memmove(&s_items[1], &s_items[0], sizeof(s_items[0]) * s_count);
    notify_item_t *it = &s_items[0];
    memset(it, 0, sizeof(*it));
    strncpy(it->icon, icon ? icon : "", sizeof(it->icon) - 1);
    strncpy(it->text, text ? text : "", sizeof(it->text) - 1);
    it->when = time(NULL);
    s_count++;
    if (!s_dnd) {
        banner_show(it);
    }
    if (s_listener) {
        s_listener();
    }
}

typedef struct {
    char icon[8];
    char text[64];
} post_msg_t;

static void post_async_cb(void *arg)
{
    post_msg_t *m = (post_msg_t *)arg;
    notify_post(m->icon, m->text);
    free(m);
}

void notify_post_async(const char *icon, const char *text)
{
    post_msg_t *m = calloc(1, sizeof(*m));
    if (!m) {
        return;
    }
    strncpy(m->icon, icon ? icon : "", sizeof(m->icon) - 1);
    strncpy(m->text, text ? text : "", sizeof(m->text) - 1);
    if (!lvgl_port_lock(0)) {
        free(m);
        return;
    }
    if (lv_async_call(post_async_cb, m) != LV_RESULT_OK) {
        free(m);
    }
    lvgl_port_unlock();
}

int notify_count(void)
{
    return s_count;
}

const notify_item_t *notify_get(int i)
{
    return (i >= 0 && i < s_count) ? &s_items[i] : NULL;
}

void notify_clear(void)
{
    s_count = 0;
    if (s_listener) {
        s_listener();
    }
}

bool notify_dnd(void)
{
    return s_dnd;
}

void notify_set_dnd(bool on)
{
    s_dnd = on;
    if (on) {
        banner_hide();
    }
}

void notify_set_listener(void (*cb)(void))
{
    s_listener = cb;
}
