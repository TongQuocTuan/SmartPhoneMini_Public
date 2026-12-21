// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Mini player + hub cap nhat UI nhac.
// - Hub: 1 listener player (async trong task LVGL) + lv_timer 500 ms (bu thong bao bi roi, nhap nhay
//   icon khi PAUSED) -> statusbar_set_music, the Control Center, mini player.
// - Mini player: catcher trong suot (y 20..320) + panel kinh 96 px tren lv_layer_top; tu dong dong sau
//   5 s khong cham, vuot len / cham ngoai / Stop / mo Control Center -> dong.
#include "ui/miniplayer.h"

#include <string.h>
#include "sys/player.h"
#include "ui/alerts.h"
#include "ui/ctrlcenter.h"
#include "ui/kit.h"
#include "ui/statusbar.h"
#include "ui/theme.h"

#define PANEL_H      96
#define PANEL_PAD    10
#define BTN_H        28
#define AUTO_CLOSE_MS 5000

static lv_obj_t *s_catcher;
static lv_obj_t *s_panel;
static lv_obj_t *s_vol;
static miniplayer_card_t s_card;
static lv_timer_t *s_timer;
static bool s_inited;
static bool s_blink;
static lv_timer_t *s_hub_timer;
static bool s_hub_idle;

static void hub_refresh(void);

// ---------- The dieu khien dung chung ----------

static void btn_cb(lv_event_t *e)
{
    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case 0: player_prev(); break;
    case 1: player_toggle(); break;
    case 2: player_next(); break;
    default: player_stop(); break;
    }
    hub_refresh();
}

lv_obj_t *miniplayer_card_create(lv_obj_t *parent, int32_t w, int32_t btn_h, miniplayer_card_t *out)
{
    memset(out, 0, sizeof(*out));
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, w, MINIPLAYER_CARD_TITLE_H + btn_h);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    out->root = root;

    out->title = lv_label_create(root);
    lv_obj_set_width(out->title, w);
    lv_label_set_long_mode(out->title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(out->title, lv_color_white(), 0);
    lv_obj_set_pos(out->title, 0, 0);
    lv_label_set_text(out->title, "");

    static const char *const sym[4] = {LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT, LV_SYMBOL_STOP};
    const int gap = 6;
    int32_t bw = (w - 3 * gap) / 4;
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = lv_obj_create(root);
        lv_obj_remove_style_all(b);
        theme_apply_glass_button(b);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_size(b, bw, btn_h);
        lv_obj_set_pos(b, i * (bw + gap), MINIPLAYER_CARD_TITLE_H);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, sym[i]);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_center(l);
        out->btn[i] = b;
        if (i == 1) {
            out->play_lbl = l;
        }
    }
    return root;
}

void miniplayer_card_sync(miniplayer_card_t *c)
{
    if (!c || !c->root) {
        return;
    }
    char t[64];
    player_title(t, sizeof(t));
    if (t[0] == '\0') {
        strcpy(t, "Playing");
    }
    if (strcmp(lv_label_get_text(c->title), t) != 0) {
        lv_label_set_text(c->title, t);
    }
    const char *want = player_state() == PLAYER_PLAYING ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY;
    if (strcmp(lv_label_get_text(c->play_lbl), want) != 0) {
        lv_label_set_text(c->play_lbl, want);
    }
}

// ---------- Mini player ----------

bool miniplayer_is_open(void)
{
    return s_panel != NULL;
}

void miniplayer_close(void)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
    if (s_panel) {
        lv_obj_delete(s_panel);
    }
    if (s_catcher) {
        lv_obj_delete(s_catcher);
    }
    s_panel = s_catcher = s_vol = NULL;
    memset(&s_card, 0, sizeof(s_card));
}

static void close_async(void *arg)
{
    (void)arg;
    miniplayer_close();
}

static void catcher_cb(lv_event_t *e)
{
    (void)e;
    lv_async_call(close_async, NULL);   // khong xoa object ngay trong su kien cua no
}

static void panel_gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (in && lv_indev_get_gesture_dir(in) == LV_DIR_TOP) {
        lv_async_call(close_async, NULL);
    }
}

static void anim_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

static void auto_close_cb(lv_timer_t *t)
{
    (void)t;
    if (lv_display_get_inactive_time(NULL) >= AUTO_CLOSE_MS) {
        miniplayer_close();
    }
}

void miniplayer_toggle(void)
{
    if (s_panel) {
        miniplayer_close();
        return;
    }
    if (ctrlcenter_is_open() || alerts_ringing() || player_state() == PLAYER_STOPPED) {
        return;
    }
    lv_display_trigger_activity(NULL);
    lv_obj_t *top = lv_layer_top();

    s_catcher = lv_obj_create(top);
    lv_obj_remove_style_all(s_catcher);
    lv_obj_set_size(s_catcher, THEME_SCREEN_W, THEME_SCREEN_H - THEME_STATUSBAR_H);
    lv_obj_set_pos(s_catcher, 0, THEME_STATUSBAR_H);
    lv_obj_remove_flag(s_catcher, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_catcher, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_catcher, catcher_cb, LV_EVENT_PRESSED, NULL);

    s_panel = lv_obj_create(top);
    lv_obj_remove_style_all(s_panel);
    theme_apply_glass(s_panel);
    lv_obj_set_style_radius(s_panel, 16, 0);
    lv_obj_set_style_bg_color(s_panel, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_panel, 170, 0);
    lv_obj_set_size(s_panel, THEME_SCREEN_W, PANEL_H);
    lv_obj_set_pos(s_panel, 0, THEME_STATUSBAR_H);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_color(s_panel, lv_color_white(), 0);
    lv_obj_add_event_cb(s_panel, panel_gesture_cb, LV_EVENT_GESTURE, NULL);

    int32_t w = THEME_SCREEN_W - 2 * PANEL_PAD;
    lv_obj_t *card = miniplayer_card_create(s_panel, w, BTN_H, &s_card);
    lv_obj_set_pos(card, PANEL_PAD, 8);
    miniplayer_card_sync(&s_card);
    s_vol = kit_volume_slider(s_panel, w);
    lv_obj_set_pos(s_vol, PANEL_PAD, 8 + MINIPLAYER_CARD_TITLE_H + BTN_H + 6);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_panel);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_values(&a, -(PANEL_H + THEME_STATUSBAR_H), 0);
    lv_anim_set_duration(&a, 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);

    s_timer = lv_timer_create(auto_close_cb, 500, NULL);
}

// ---------- Hub ----------

static void hub_refresh(void)
{
    player_state_t st = player_state();
    statusbar_set_music(st == PLAYER_STOPPED ? 0 : (st == PLAYER_PAUSED ? 2 : 1), s_blink);
    if (st == PLAYER_STOPPED) {
        if (s_panel) {
            miniplayer_close();
        }
    } else if (s_panel) {
        miniplayer_card_sync(&s_card);
        if (!lv_slider_is_dragged(s_vol)) {
            kit_volume_slider_sync(s_vol);
        }
    }
    ctrlcenter_music_sync();
    // Rảnh (STOPPED, khong panel): hoi cham 2 s (van bu thong bao roi); nguoc lai 500 ms
    bool idle = st == PLAYER_STOPPED && !s_panel;
    if (s_hub_timer && idle != s_hub_idle) {
        s_hub_idle = idle;
        lv_timer_set_period(s_hub_timer, idle ? 1000 : 500);
    }
    if (s_panel && alerts_ringing()) {
        miniplayer_close();   // catcher se an cham vao lop phu bao thuc
    }
}

void miniplayer_refresh(void)
{
    hub_refresh();
}

static void hub_listener(void)
{
    hub_refresh();
}

static void hub_tick(lv_timer_t *t)
{
    (void)t;
    s_blink = !s_blink;
    (void)player_take_dirty();   // hub_refresh ben duoi lo mot lan lay lai so voi thong bao bi roi
    hub_refresh();
}

static lv_point_t s_press;
static bool s_press_active;    // dang co thao tac bat dau tren icon
static bool s_handoff;         // da giao cho Control Center: bo qua cham
#define ICON_TAP_PX     5
#define ICON_HANDOFF_PX 12

// Trang thai cham tren icon.
static void icon_press(lv_point_t p)
{
    s_press = p;
    s_press_active = true;
    s_handoff = false;
}

// Keo xuong > 12 px: giao cho Control Center (khong cho tha ngon tay moi mo). Cham (<= 5 px) -> mini player.
static void icon_move(lv_point_t p)
{
    if (!s_press_active || s_handoff) {
        return;
    }
    int dx = p.x - s_press.x, dy = p.y - s_press.y;
    if (dy > ICON_HANDOFF_PX && dy > dx && dy > -dx) {
        s_handoff = true;
        ctrlcenter_open(true);
    }
}

static void icon_release(lv_point_t p, bool lost)
{
    if (!s_press_active) {
        return;
    }
    s_press_active = false;
    int dx = p.x - s_press.x, dy = p.y - s_press.y;
    if (!lost && !s_handoff && dx >= -ICON_TAP_PX && dx <= ICON_TAP_PX && dy >= -ICON_TAP_PX && dy <= ICON_TAP_PX) {
        miniplayer_toggle();
    }
}

static void icon_cb(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!in) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED: icon_press(p); break;
    case LV_EVENT_PRESSING: icon_move(p); break;
    case LV_EVENT_RELEASED: icon_release(p, false); break;
    default: icon_release(p, true); break;   // PRESS_LOST: ngon tay ra khoi vung; neu chua giao CC thi bo
    }
}

void miniplayer_init(void)
{
    if (s_inited) {
        return;
    }
    s_inited = true;
    statusbar_music_touch_init(icon_cb);
    player_add_listener(hub_listener);
    s_hub_timer = lv_timer_create(hub_tick, 500, NULL);
    hub_refresh();
}
