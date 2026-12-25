// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// App Settings: Wi-Fi, 4 Live Palettes (Appearance), Date/Time (Timezone + Manual), Sound,
// Language, embedded System Info telemetry, and About/GPL-3.0 Licenses (no personal donate QR).
#include "apps/apps.h"
#include "board.h"
#include "sys/audio.h"
#include "sys/settings.h"
#include "sys/timesync.h"
#include "sys/wifi_mgr.h"
#include "ui/app_mgr.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/kit.h"
#include "ui/statusbar.h"
#include "ui/theme.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_lvgl_port.h"
#include "esp_system.h"
#include "esp_timer.h"

extern const char licenses_txt_start[] asm("_binary_licenses_txt_start");
extern const char licenses_txt_end[]   asm("_binary_licenses_txt_end");

// ---------- Root UI refs ----------
static struct {
    lv_obj_t *root;
    lv_obj_t *val_wifi;
    lv_obj_t *val_pal;
    lv_obj_t *val_tz;
    lv_obj_t *val_vol;
    lv_obj_t *val_lang;
    lv_obj_t *val_sys;
    lv_timer_t *root_tmr;

    // Wi-Fi subpage
    lv_obj_t *wf_page;
    lv_obj_t *wf_sw;
    lv_obj_t *wf_status;
    lv_obj_t *wf_forget;
    lv_obj_t *wf_scan;
    lv_obj_t *wf_list;
    char wf_sel_ssid[33];
    lv_obj_t *pw_ta;

    // Appearance subpage
    lv_obj_t *pal_cards[THEME_PALETTE_COUNT];
    lv_obj_t *pal_marks[THEME_PALETTE_COUNT];
    lv_obj_t *br_slider;
    lv_obj_t *br_val;
    lv_obj_t *lock_btns[5];

    // Date & Time subpage
    lv_obj_t *tz_lbl;
    lv_obj_t *man_h;
    lv_obj_t *man_m;

    // System Info subpage
    lv_obj_t *sys_page;
    lv_obj_t *sys_iram_lbl;
    lv_obj_t *sys_iram_bar;
    lv_obj_t *sys_psram_lbl;
    lv_obj_t *sys_psram_bar;
    lv_obj_t *sys_bat_lbl;
    lv_obj_t *sys_bat_bar;
    lv_obj_t *sys_net_lbl;
    lv_obj_t *sys_up_lbl;
    lv_timer_t *sys_tmr;
} s_ui;

static void setup_page(lv_obj_t *pg)
{
    lv_obj_set_style_pad_hor(pg, 12, 0);
    lv_obj_set_style_pad_top(pg, 6, 0);
    lv_obj_set_style_pad_bottom(pg, 14, 0);
    lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pg, 8, 0);
}

static lv_obj_t *make_menu_row(lv_obj_t *parent, const char *title, lv_obj_t **val_out,
                               lv_event_cb_t cb)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    theme_apply_button(r);
    lv_obj_set_style_radius(r, 10, 0);
    lv_obj_set_size(r, LV_PCT(100), 40);
    lv_obj_set_style_pad_hor(r, 12, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *tl = lv_label_create(r);
    lv_obj_set_style_text_font(tl, &font_vi_14, 0);
    theme_apply_ink(tl);
    lv_label_set_text(tl, title);
    lv_obj_align(tl, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *ch = lv_label_create(r);
    lv_obj_set_style_text_font(ch, &font_vi_14, 0);
    theme_apply_muted(ch);
    lv_label_set_text(ch, "›");
    lv_obj_align(ch, LV_ALIGN_RIGHT_MID, 0, 0);

    if (val_out) {
        lv_obj_t *vl = lv_label_create(r);
        lv_obj_set_style_text_font(vl, &font_vi_12, 0);
        theme_apply_muted(vl);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(vl, 92);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(vl, LV_ALIGN_RIGHT_MID, -14, 0);
        *val_out = vl;
    }
    return r;
}

// =====================================================================
// 1. WI-FI SUBPAGE
// =====================================================================

static void wf_refresh_ui(void);

static void wf_async_refresh(void *arg)
{
    (void)arg;
    if (s_ui.wf_page) wf_refresh_ui();
}

static void wf_event_cb(void *user)
{
    (void)user;
    if (lvgl_port_lock(0)) {
        lv_async_call(wf_async_refresh, NULL);
        lvgl_port_unlock();
    }
}

static void pw_connect_cb(lv_event_t *e)
{
    (void)e;
    const char *pw = lv_textarea_get_text(s_ui.pw_ta);
    wifi_mgr_connect(s_ui.wf_sel_ssid, pw ? pw : "");
    app_mgr_pop_page();
    wf_refresh_ui();
}

static void pw_kb_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY) {
        pw_connect_cb(e);
    }
}

static void open_pw_page(const char *ssid)
{
    strncpy(s_ui.wf_sel_ssid, ssid, sizeof(s_ui.wf_sel_ssid) - 1);
    s_ui.wf_sel_ssid[sizeof(s_ui.wf_sel_ssid) - 1] = '\0';

    lv_obj_t *pg = app_mgr_push_page("Wi-Fi Password");
    if (!pg) return;
    lv_obj_remove_flag(pg, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *sl = lv_label_create(pg);
    lv_obj_set_style_text_font(sl, &font_vi_12, 0);
    theme_apply_accent_text(sl);
    i18n_label_raw(sl, s_ui.wf_sel_ssid);
    lv_obj_set_pos(sl, 12, 4);

    s_ui.pw_ta = lv_textarea_create(pg);
    lv_textarea_set_one_line(s_ui.pw_ta, true);
    lv_textarea_set_password_mode(s_ui.pw_ta, false);
    lv_textarea_set_placeholder_text(s_ui.pw_ta, "Password");
    lv_obj_set_size(s_ui.pw_ta, 216, 36);
    lv_obj_set_pos(s_ui.pw_ta, 12, 24);
    lv_obj_set_style_bg_color(s_ui.pw_ta, theme_c_surface(), 0);
    lv_obj_set_style_border_color(s_ui.pw_ta, theme_c_accent(), 0);
    lv_obj_set_style_border_width(s_ui.pw_ta, 1, 0);
    lv_obj_set_style_text_color(s_ui.pw_ta, theme_c_ink(), 0);
    lv_obj_set_style_radius(s_ui.pw_ta, 8, 0);

    lv_obj_t *btn = kit_accent_button(pg, "Connect");
    lv_obj_set_size(btn, 216, 32);
    lv_obj_set_pos(btn, 12, 66);
    lv_obj_add_event_cb(btn, pw_connect_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *kb = lv_keyboard_create(pg);
    lv_obj_set_size(kb, THEME_SCREEN_W, 150);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, s_ui.pw_ta);
    kit_style_keyboard(kb);
    lv_obj_add_event_cb(kb, pw_kb_cb, LV_EVENT_READY, NULL);
}

static void ap_click_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target_obj(e);
    const char *ssid = lv_label_get_text(lv_obj_get_child(btn, 0));
    bool secure = ((intptr_t)lv_event_get_user_data(e)) != 0;
    if (!ssid || !*ssid) return;

    if (!secure) {
        wifi_mgr_connect(ssid, "");
        wf_refresh_ui();
    } else if (wifi_mgr_is_saved(ssid)) {
        wifi_mgr_connect(ssid, NULL);
        wf_refresh_ui();
    } else {
        open_pw_page(ssid);
    }
}

static void wf_refresh_ui(void)
{
    if (!s_ui.wf_page) return;
    bool en = wifi_mgr_is_enabled();
    if (en) lv_obj_add_state(s_ui.wf_sw, LV_STATE_CHECKED);
    else    lv_obj_clear_state(s_ui.wf_sw, LV_STATE_CHECKED);

    wifi_mgr_state_t st = wifi_mgr_get_state();
    char buf[96];
    if (st == WIFI_MGR_CONNECTED) {
        char ip[20] = "";
        wifi_mgr_get_ip(ip, sizeof(ip));
        snprintf(buf, sizeof(buf), "%s\n%s · %d dBm", wifi_mgr_get_ssid(), ip, (int)wifi_mgr_get_rssi());
        i18n_label_raw(s_ui.wf_status, buf);
        lv_obj_remove_flag(s_ui.wf_forget, LV_OBJ_FLAG_HIDDEN);
    } else if (st == WIFI_MGR_CONNECTING) {
        snprintf(buf, sizeof(buf), TR("Connecting to %s..."), wifi_mgr_get_ssid());
        i18n_label_raw(s_ui.wf_status, buf);
        lv_obj_add_flag(s_ui.wf_forget, LV_OBJ_FLAG_HIDDEN);
    } else if (!en) {
        lv_label_set_text(s_ui.wf_status, "Wi-Fi is off");
        lv_obj_add_flag(s_ui.wf_forget, LV_OBJ_FLAG_HIDDEN);
    } else if (st == WIFI_MGR_FAILED) {
        lv_label_set_text(s_ui.wf_status, "Connection failed");
        lv_obj_add_flag(s_ui.wf_forget, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(s_ui.wf_status, "Not connected");
        lv_obj_add_flag(s_ui.wf_forget, LV_OBJ_FLAG_HIDDEN);
    }

    lv_label_set_text(lv_obj_get_child(s_ui.wf_scan, 0),
                      wifi_mgr_is_scanning() ? "Scanning..." : "Scan networks");

    lv_obj_clean(s_ui.wf_list);
    if (!en) return;

    wifi_mgr_ap_t aps[WIFI_MGR_SCAN_MAX];
    int n = wifi_mgr_scan_results(aps, WIFI_MGR_SCAN_MAX);
    for (int i = 0; i < n; i++) {
        lv_obj_t *row = lv_obj_create(s_ui.wf_list);
        lv_obj_remove_style_all(row);
        theme_apply_button(row);
        lv_obj_set_style_radius(row, 8, 0);
        lv_obj_set_size(row, LV_PCT(100), 36);
        lv_obj_set_style_pad_hor(row, 10, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, ap_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(aps[i].secure ? 1 : 0));

        lv_obj_t *sl = lv_label_create(row);
        lv_obj_set_style_text_font(sl, &font_vi_12, 0);
        theme_apply_ink(sl);
        lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(sl, 132);
        i18n_label_raw(sl, aps[i].ssid);
        lv_obj_align(sl, LV_ALIGN_LEFT_MID, 0, 0);

        char rb[20];
        snprintf(rb, sizeof(rb), "%s%d", wifi_mgr_is_saved(aps[i].ssid) ? "● " : (aps[i].secure ? "* " : ""), (int)aps[i].rssi);
        lv_obj_t *rl = lv_label_create(row);
        lv_obj_set_style_text_font(rl, &font_vi_12, 0);
        if (wifi_mgr_is_saved(aps[i].ssid)) theme_apply_accent_text(rl);
        else theme_apply_muted(rl);
        i18n_label_raw(rl, rb);
        lv_obj_align(rl, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}

static void wf_sw_cb(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    wifi_mgr_set_enabled(on);
    if (on) wifi_mgr_scan_start();
    wf_refresh_ui();
}

static void wf_scan_cb(lv_event_t *e) { (void)e; wifi_mgr_scan_start(); wf_refresh_ui(); }
static void wf_forget_cb(lv_event_t *e) { (void)e; wifi_mgr_forget(); wf_refresh_ui(); }

static void wf_on_pop(void)
{
    wifi_mgr_set_callback(NULL, NULL);
    s_ui.wf_page = NULL;
}

static void open_wifi_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page_ex("Wi-Fi", wf_on_pop);
    if (!pg) return;
    s_ui.wf_page = pg;
    setup_page(pg);

    lv_obj_t *top = kit_card(pg);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(top, 10, 0);
    lv_obj_t *wl = lv_label_create(top);
    theme_apply_ink(wl);
    lv_label_set_text(wl, "Wi-Fi");
    s_ui.wf_sw = kit_dot_switch(top);
    lv_obj_add_event_cb(s_ui.wf_sw, wf_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *sc = kit_card(pg);
    lv_obj_set_style_pad_all(sc, 10, 0);
    lv_obj_set_style_pad_row(sc, 6, 0);
    s_ui.wf_status = lv_label_create(sc);
    lv_obj_set_style_text_font(s_ui.wf_status, &font_vi_12, 0);
    theme_apply_muted(s_ui.wf_status);
    lv_obj_set_width(s_ui.wf_status, LV_PCT(100));

    s_ui.wf_forget = kit_button(sc, "Forget network", lv_color_black());
    lv_obj_set_size(s_ui.wf_forget, LV_PCT(100), 30);
    lv_obj_add_event_cb(s_ui.wf_forget, wf_forget_cb, LV_EVENT_CLICKED, NULL);

    s_ui.wf_scan = kit_accent_button(pg, "Scan networks");
    lv_obj_set_width(s_ui.wf_scan, LV_PCT(100));
    lv_obj_add_event_cb(s_ui.wf_scan, wf_scan_cb, LV_EVENT_CLICKED, NULL);

    s_ui.wf_list = lv_obj_create(pg);
    lv_obj_remove_style_all(s_ui.wf_list);
    lv_obj_set_size(s_ui.wf_list, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_ui.wf_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_ui.wf_list, 6, 0);

    wifi_mgr_set_callback(wf_event_cb, NULL);
    if (wifi_mgr_is_enabled()) wifi_mgr_scan_start();
    wf_refresh_ui();
}

// =====================================================================
// 2. APPEARANCE & 4 LIVE PALETTES
// =====================================================================

static const uint16_t k_locks[5] = {15, 30, 60, 300, 0};
static const char *const k_lock_txt[5] = {"15s", "30s", "1m", "5m", "Off"};

static void refresh_appearance_ui(void)
{
    uint8_t cur = theme_palette_index();
    const dot_palette_t *p = theme_pal();
    for (int i = 0; i < THEME_PALETTE_COUNT; i++) {
        if (!s_ui.pal_cards[i]) continue;
        bool sel = (i == cur);
        lv_obj_set_style_border_color(s_ui.pal_cards[i],
            lv_color_hex(sel ? p->accent_hex : p->border_hex), 0);
        lv_obj_set_style_border_width(s_ui.pal_cards[i], sel ? 2 : 1, 0);
        lv_label_set_text(s_ui.pal_marks[i], sel ? "●" : "○");
        lv_obj_set_style_text_color(s_ui.pal_marks[i],
            lv_color_hex(sel ? p->accent_hex : p->muted_hex), 0);
    }
    kit_slider_refresh_style(s_ui.br_slider);

    uint16_t al = settings_get_autolock_s();
    for (int i = 0; i < 5; i++) {
        if (!s_ui.lock_btns[i]) continue;
        bool sel = (al == k_locks[i]);
        lv_obj_set_style_bg_color(s_ui.lock_btns[i], lv_color_hex(sel ? p->accent_hex : p->surface_hex), 0);
        lv_obj_set_style_border_color(s_ui.lock_btns[i], lv_color_hex(sel ? p->accent_hex : p->border_hex), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(s_ui.lock_btns[i], 0),
                                    lv_color_hex(sel ? p->on_accent_hex : p->ink_hex), 0);
    }
}

static void pal_click_cb(lv_event_t *e)
{
    uint8_t idx = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    settings_set_palette(idx);
    theme_set_palette(idx);
    refresh_appearance_ui();
}

static void br_slider_cb(lv_event_t *e)
{
    int32_t v = lv_slider_get_value(s_ui.br_slider);
    char b[8];
    snprintf(b, sizeof(b), "%d%%", (int)v);
    lv_label_set_text(s_ui.br_val, b);
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) board_backlight_set((uint8_t)v);
    else settings_set_brightness((uint8_t)v);
}

static void lock_btn_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    settings_set_autolock_s(k_locks[i]);
    refresh_appearance_ui();
}

static void app_on_pop(void)
{
    memset(s_ui.pal_cards, 0, sizeof(s_ui.pal_cards));
    memset(s_ui.lock_btns, 0, sizeof(s_ui.lock_btns));
    s_ui.br_slider = NULL;
}

static void open_appearance_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page_ex("Appearance", app_on_pop);
    if (!pg) return;
    setup_page(pg);

    kit_section_label(pg, "COLOR PALETTE");
    for (int i = 0; i < THEME_PALETTE_COUNT; i++) {
        const dot_palette_t *pal = theme_palette_at((uint8_t)i);
        lv_obj_t *c = lv_obj_create(pg);
        lv_obj_remove_style_all(c);
        theme_apply_card(c);
        lv_obj_set_size(c, LV_PCT(100), 38);
        lv_obj_set_style_pad_hor(c, 10, 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, pal_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_ui.pal_cards[i] = c;

        lv_obj_t *mk = lv_label_create(c);
        lv_obj_set_style_text_font(mk, &font_vi_14, 0);
        lv_obj_align(mk, LV_ALIGN_LEFT_MID, 0, 0);
        s_ui.pal_marks[i] = mk;

        lv_obj_t *nm = lv_label_create(c);
        lv_obj_set_style_text_font(nm, &font_vi_12, 0);
        theme_apply_ink(nm);
        i18n_label_raw(nm, pal->name);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, 18, 0);

        // 3 chấm preview (bg, ink, accent) bên phải
        uint32_t dots[3] = {pal->bg_hex, pal->ink_hex, pal->accent_hex};
        for (int k = 0; k < 3; k++) {
            lv_obj_t *d = lv_obj_create(c);
            lv_obj_remove_style_all(d);
            lv_obj_set_size(d, 10, 10);
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(dots[k]), 0);
            lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(d, 1, 0);
            lv_obj_set_style_border_color(d, lv_color_hex(pal->border_hex), 0);
            lv_obj_align(d, LV_ALIGN_RIGHT_MID, -(2 - k) * 14, 0);
        }
    }

    kit_section_label(pg, "BRIGHTNESS");
    lv_obj_t *bc = kit_card(pg);
    lv_obj_set_style_pad_all(bc, 10, 0);
    lv_obj_set_style_pad_row(bc, 6, 0);
    s_ui.br_val = lv_label_create(bc);
    lv_obj_set_style_text_font(s_ui.br_val, &font_vi_12, 0);
    theme_apply_muted(s_ui.br_val);
    char b[8];
    snprintf(b, sizeof(b), "%u%%", settings_get_brightness());
    lv_label_set_text(s_ui.br_val, b);

    s_ui.br_slider = kit_pill_slider(bc, 194, LV_SYMBOL_IMAGE, 5, 100);
    lv_slider_set_value(s_ui.br_slider, settings_get_brightness(), LV_ANIM_OFF);
    lv_obj_add_event_cb(s_ui.br_slider, br_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_ui.br_slider, br_slider_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_ui.br_slider, br_slider_cb, LV_EVENT_PRESS_LOST, NULL);

    kit_section_label(pg, "AUTO-LOCK");
    lv_obj_t *lr = lv_obj_create(pg);
    lv_obj_remove_style_all(lr);
    lv_obj_set_size(lr, LV_PCT(100), 30);
    lv_obj_set_flex_flow(lr, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(lr, 4, 0);
    for (int i = 0; i < 5; i++) {
        lv_obj_t *lb = lv_obj_create(lr);
        lv_obj_remove_style_all(lb);
        lv_obj_set_height(lb, 30);
        lv_obj_set_flex_grow(lb, 1);
        lv_obj_set_style_radius(lb, 7, 0);
        lv_obj_set_style_bg_opa(lb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(lb, 1, 0);
        lv_obj_add_flag(lb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(lb, lock_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *ll = lv_label_create(lb);
        lv_obj_set_style_text_font(ll, &font_vi_12, 0);
        lv_label_set_text(ll, k_lock_txt[i]);
        lv_obj_center(ll);
        s_ui.lock_btns[i] = lb;
    }

    refresh_appearance_ui();
}

// =====================================================================
// 3. DATE & TIME (TIMEZONE + 24H + MANUAL TIME)
// =====================================================================

static void h24_sw_cb(lv_event_t *e)
{
    settings_set_24h(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
    statusbar_refresh();
}

static void tz_step_cb(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int16_t cur = settings_get_tz_offset_min() + (int16_t)delta;
    if (cur < -720) cur = -720;
    if (cur > 840) cur = 840;
    settings_set_tz_offset_min(cur);
    timesync_apply_tz(cur);
    char tz[16];
    timesync_format_tz(cur, tz, sizeof(tz));
    lv_label_set_text(s_ui.tz_lbl, tz);
    statusbar_refresh();
}

static void man_apply_cb(lv_event_t *e)
{
    (void)e;
    int h = (int)lv_roller_get_selected(s_ui.man_h);
    int m = (int)lv_roller_get_selected(s_ui.man_m);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    int y = (tm.tm_year + 1900 >= 2024) ? tm.tm_year + 1900 : 2026;
    int mo = (tm.tm_year + 1900 >= 2024) ? tm.tm_mon + 1 : 12;
    int d = (tm.tm_year + 1900 >= 2024) ? tm.tm_mday : 25;
    timesync_set_manual(y, mo, d, h, m);
    statusbar_refresh();
}

static void open_datetime_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page("Date & Time");
    if (!pg) return;
    setup_page(pg);

    // 24h toggle
    lv_obj_t *r24 = kit_card(pg);
    lv_obj_set_flex_flow(r24, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r24, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(r24, 10, 0);
    lv_obj_t *l24 = lv_label_create(r24);
    theme_apply_ink(l24);
    lv_label_set_text(l24, "24-hour clock");
    lv_obj_t *sw24 = kit_dot_switch(r24);
    if (settings_get_24h()) lv_obj_add_state(sw24, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw24, h24_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // Timezone stepper (30-min steps, default UTC+7)
    kit_section_label(pg, "TIMEZONE");
    lv_obj_t *tzc = kit_card(pg);
    lv_obj_set_flex_flow(tzc, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tzc, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(tzc, 8, 0);

    lv_obj_t *tzm = kit_button(tzc, "-", lv_color_black());
    lv_obj_set_size(tzm, 40, 32);
    lv_obj_add_event_cb(tzm, tz_step_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(-30));

    s_ui.tz_lbl = lv_label_create(tzc);
    lv_obj_set_style_text_font(s_ui.tz_lbl, &font_dot_16, 0);
    theme_apply_accent_text(s_ui.tz_lbl);
    char tzb[16];
    timesync_format_tz(settings_get_tz_offset_min(), tzb, sizeof(tzb));
    lv_label_set_text(s_ui.tz_lbl, tzb);

    lv_obj_t *tzp = kit_button(tzc, "+", lv_color_black());
    lv_obj_set_size(tzp, 40, 32);
    lv_obj_add_event_cb(tzp, tz_step_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(30));

    // Manual time set
    kit_section_label(pg, "MANUAL TIME");
    static char h_opts[24 * 3 + 1], m_opts[60 * 3 + 1];
    if (!h_opts[0]) {
        char *p = h_opts;
        for (int i = 0; i < 24; i++) p += sprintf(p, i == 23 ? "%02d" : "%02d\n", i);
        p = m_opts;
        for (int i = 0; i < 60; i++) p += sprintf(p, i == 59 ? "%02d" : "%02d\n", i);
    }
    lv_obj_t *mc = kit_card(pg);
    lv_obj_set_style_pad_all(mc, 10, 0);
    lv_obj_set_style_pad_row(mc, 8, 0);

    lv_obj_t *mr = lv_obj_create(mc);
    lv_obj_remove_style_all(mr);
    lv_obj_set_size(mr, LV_PCT(100), 86);
    lv_obj_set_flex_flow(mr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(mr, 10, 0);

    s_ui.man_h = lv_roller_create(mr);
    lv_roller_set_options(s_ui.man_h, h_opts, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(s_ui.man_h, 3);
    lv_obj_set_width(s_ui.man_h, 74);
    lv_obj_set_style_bg_color(s_ui.man_h, theme_c_accent(), LV_PART_SELECTED);
    lv_obj_set_style_text_color(s_ui.man_h, theme_c_on_accent(), LV_PART_SELECTED);

    lv_obj_t *cl = lv_label_create(mr);
    lv_obj_set_style_text_font(cl, &font_dot_16, 0);
    theme_apply_accent_text(cl);
    lv_label_set_text(cl, ":");

    s_ui.man_m = lv_roller_create(mr);
    lv_roller_set_options(s_ui.man_m, m_opts, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(s_ui.man_m, 3);
    lv_obj_set_width(s_ui.man_m, 74);
    lv_obj_set_style_bg_color(s_ui.man_m, theme_c_accent(), LV_PART_SELECTED);
    lv_obj_set_style_text_color(s_ui.man_m, theme_c_on_accent(), LV_PART_SELECTED);

    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        lv_roller_set_selected(s_ui.man_h, (uint32_t)tm.tm_hour, LV_ANIM_OFF);
        lv_roller_set_selected(s_ui.man_m, (uint32_t)tm.tm_min, LV_ANIM_OFF);
    }

    lv_obj_t *ap = kit_accent_button(mc, "Set Time");
    lv_obj_set_width(ap, LV_PCT(100));
    lv_obj_add_event_cb(ap, man_apply_cb, LV_EVENT_CLICKED, NULL);
}

// =====================================================================
// 4. SOUND & 5. LANGUAGE
// =====================================================================

static void test_beep_cb(lv_event_t *e)
{
    (void)e;
    audio_tone(880, 90, settings_get_volume());
}

static void open_sound_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page("Sound");
    if (!pg) return;
    setup_page(pg);

    kit_section_label(pg, "SPEAKER VOLUME");
    lv_obj_t *c = kit_card(pg);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_set_style_pad_row(c, 10, 0);
    kit_volume_slider(c, 190);

    lv_obj_t *tb = kit_button(c, "Test Tone", lv_color_black());
    lv_obj_set_width(tb, LV_PCT(100));
    lv_obj_add_event_cb(tb, test_beep_cb, LV_EVENT_CLICKED, NULL);
}

static void lang_set_cb(lv_event_t *e)
{
    uint8_t lang = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    settings_set_lang(lang);
    esp_restart();
}

static void open_lang_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page("Language");
    if (!pg) return;
    setup_page(pg);

    uint8_t cur = settings_get_lang();
    static const char *const names[2] = {"Tiếng Việt", "English"};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = (i == cur) ? kit_accent_button(pg, names[i]) : kit_button(pg, names[i], lv_color_black());
        lv_obj_set_width(b, LV_PCT(100));
        lv_obj_add_event_cb(b, lang_set_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_t *note = lv_label_create(pg);
    lv_obj_set_style_text_font(note, &font_vi_12, 0);
    theme_apply_muted(note);
    lv_obj_set_width(note, LV_PCT(100));
    lv_label_set_text(note, "Device will restart to apply language.");
}

// =====================================================================
// 6. SYSTEM INFO (EMBEDDED TELEMETRY)
// =====================================================================

static void sys_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_ui.sys_page) return;

    size_t iram_free  = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t iram_total = heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t ps_free    = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t ps_total   = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);

    uint8_t iram_used = iram_total ? (uint8_t)(((iram_total - iram_free) * 100) / iram_total) : 0;
    uint8_t ps_used   = ps_total ? (uint8_t)(((ps_total - ps_free) * 100) / ps_total) : 0;

    char buf[64];
    snprintf(buf, sizeof(buf), "Internal RAM: %u KB free", (unsigned)(iram_free / 1024));
    i18n_label_raw(s_ui.sys_iram_lbl, buf);
    dot_bar_set(s_ui.sys_iram_bar, iram_used);

    snprintf(buf, sizeof(buf), "PSRAM: %u KB free", (unsigned)(ps_free / 1024));
    i18n_label_raw(s_ui.sys_psram_lbl, buf);
    dot_bar_set(s_ui.sys_psram_bar, ps_used);

    int mv = board_battery_mv();
    int bp = board_battery_percent();
    snprintf(buf, sizeof(buf), "Battery: %d%% (%d mV)", bp >= 0 ? bp : 0, mv >= 0 ? mv : 0);
    i18n_label_raw(s_ui.sys_bat_lbl, buf);
    dot_bar_set(s_ui.sys_bat_bar, (uint8_t)(bp >= 0 ? bp : 0));

    if (wifi_mgr_get_state() == WIFI_MGR_CONNECTED) {
        char ip[20] = "";
        wifi_mgr_get_ip(ip, sizeof(ip));
        snprintf(buf, sizeof(buf), "Wi-Fi: %s (%d dBm)", ip, (int)wifi_mgr_get_rssi());
    } else {
        strcpy(buf, "Wi-Fi: Disconnected");
    }
    i18n_label_raw(s_ui.sys_net_lbl, buf);

    int64_t up_s = esp_timer_get_time() / 1000000;
    snprintf(buf, sizeof(buf), "Uptime: %02lld:%02lld:%02lld",
             (long long)(up_s / 3600), (long long)((up_s / 60) % 60), (long long)(up_s % 60));
    i18n_label_raw(s_ui.sys_up_lbl, buf);
}

static void sys_on_pop(void)
{
    if (s_ui.sys_tmr) {
        lv_timer_delete(s_ui.sys_tmr);
        s_ui.sys_tmr = NULL;
    }
    s_ui.sys_page = NULL;
}

static void open_sysinfo_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page_ex("System Info", sys_on_pop);
    if (!pg) return;
    s_ui.sys_page = pg;
    setup_page(pg);

    lv_obj_t *mc = kit_card(pg);
    lv_obj_set_style_pad_all(mc, 10, 0);
    lv_obj_set_style_pad_row(mc, 6, 0);
    s_ui.sys_iram_lbl = lv_label_create(mc);
    lv_obj_set_style_text_font(s_ui.sys_iram_lbl, &font_vi_12, 0);
    theme_apply_ink(s_ui.sys_iram_lbl);
    s_ui.sys_iram_bar = dot_bar_create(mc, 16, 194, 6, true);

    s_ui.sys_psram_lbl = lv_label_create(mc);
    lv_obj_set_style_text_font(s_ui.sys_psram_lbl, &font_vi_12, 0);
    theme_apply_ink(s_ui.sys_psram_lbl);
    s_ui.sys_psram_bar = dot_bar_create(mc, 16, 194, 6, false);

    s_ui.sys_bat_lbl = lv_label_create(mc);
    lv_obj_set_style_text_font(s_ui.sys_bat_lbl, &font_vi_12, 0);
    theme_apply_ink(s_ui.sys_bat_lbl);
    s_ui.sys_bat_bar = dot_bar_create(mc, 16, 194, 6, true);

    lv_obj_t *nc = kit_card(pg);
    lv_obj_set_style_pad_all(nc, 10, 0);
    lv_obj_set_style_pad_row(nc, 4, 0);
    s_ui.sys_net_lbl = lv_label_create(nc);
    lv_obj_set_style_text_font(s_ui.sys_net_lbl, &font_vi_12, 0);
    theme_apply_ink(s_ui.sys_net_lbl);
    s_ui.sys_up_lbl = lv_label_create(nc);
    lv_obj_set_style_text_font(s_ui.sys_up_lbl, &font_vi_12, 0);
    theme_apply_muted(s_ui.sys_up_lbl);

    esp_chip_info_t ci;
    esp_chip_info(&ci);
    char hw[96];
    snprintf(hw, sizeof(hw), "ESP32-S3 · %d cores · IDF %s", ci.cores, esp_get_idf_version());
    lv_obj_t *hl = lv_label_create(nc);
    lv_obj_set_style_text_font(hl, &font_vi_12, 0);
    theme_apply_muted(hl);
    lv_obj_set_width(hl, LV_PCT(100));
    i18n_label_raw(hl, hw);

    s_ui.sys_tmr = lv_timer_create(sys_tick_cb, 1000, NULL);
    sys_tick_cb(NULL);
}

// =====================================================================
// 7. ABOUT & GPL-3.0 LICENSES
// =====================================================================

static void open_licenses_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page("Licenses");
    if (!pg) return;
    setup_page(pg);
    lv_obj_t *c = kit_card(pg);
    lv_obj_set_style_pad_all(c, 10, 0);
    lv_obj_t *l = lv_label_create(c);
    lv_obj_set_style_text_font(l, &font_vi_12, 0);
    theme_apply_muted(l);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    i18n_label_raw(l, licenses_txt_start);
}

static void open_about_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page("About");
    if (!pg) return;
    setup_page(pg);

    lv_obj_t *c = kit_card(pg);
    lv_obj_set_style_pad_all(c, 14, 0);
    lv_obj_set_style_pad_row(c, 6, 0);

    lv_obj_t *nm = lv_label_create(c);
    lv_obj_set_style_text_font(nm, &font_dot_24, 0);
    theme_apply_ink(nm);
    lv_label_set_text(nm, "DOT OS");

    const esp_app_desc_t *desc = esp_app_get_description();
    char vb[64];
    snprintf(vb, sizeof(vb), "v%s · ES3C28P (240x320)", desc ? desc->version : "1.0.0");
    lv_obj_t *vl = lv_label_create(c);
    lv_obj_set_style_text_font(vl, &font_vi_12, 0);
    theme_apply_accent_text(vl);
    i18n_label_raw(vl, vb);

    dot_divider_create(c, 186);

    lv_obj_t *cr = lv_label_create(c);
    lv_obj_set_style_text_font(cr, &font_vi_12, 0);
    theme_apply_muted(cr);
    lv_obj_set_width(cr, LV_PCT(100));
    lv_label_set_long_mode(cr, LV_LABEL_LONG_MODE_WRAP);
    i18n_label_raw(cr, "Dot-Matrix OS for ESP32-S3.\nBased on SMARTPHONEMINI\nCopyright (c) 2026 Xuan.NHT\nLicense: GNU GPL-3.0");

    lv_obj_t *lb = kit_button(pg, "Third-party Licenses", lv_color_black());
    lv_obj_set_width(lb, LV_PCT(100));
    lv_obj_add_event_cb(lb, open_licenses_cb, LV_EVENT_CLICKED, NULL);
}

// =====================================================================
// ROOT SETTINGS SCREEN
// =====================================================================

static void root_sync_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_ui.root) return;

    wifi_mgr_state_t wst = wifi_mgr_get_state();
    const char *ws = (wst == WIFI_MGR_CONNECTED) ? wifi_mgr_get_ssid()
                   : wifi_mgr_is_enabled() ? TR("Not connected") : TR("Off");
    i18n_label_raw(s_ui.val_wifi, ws);

    i18n_label_raw(s_ui.val_pal, theme_palette_name(theme_palette_index()));

    char tzb[20];
    timesync_format_tz(settings_get_tz_offset_min(), tzb, sizeof(tzb));
    i18n_label_raw(s_ui.val_tz, tzb);

    char vb[12];
    snprintf(vb, sizeof(vb), "%u%%", settings_get_volume());
    i18n_label_raw(s_ui.val_vol, vb);

    i18n_label_raw(s_ui.val_lang, settings_get_lang() == 0 ? "Tiếng Việt" : "English");

    char sb[20];
    snprintf(sb, sizeof(sb), "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024));
    i18n_label_raw(s_ui.val_sys, sb);
}

static void root_del_cb(lv_event_t *e)
{
    if (s_ui.root == lv_event_get_target(e)) {
        if (s_ui.root_tmr) lv_timer_delete(s_ui.root_tmr);
        if (s_ui.sys_tmr)  lv_timer_delete(s_ui.sys_tmr);
        wifi_mgr_set_callback(NULL, NULL);
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

static void settings_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.root = content;
    lv_obj_add_event_cb(content, root_del_cb, LV_EVENT_DELETE, NULL);
    setup_page(content);

    make_menu_row(content, "Wi-Fi",       &s_ui.val_wifi, open_wifi_cb);
    make_menu_row(content, "Appearance",  &s_ui.val_pal,  open_appearance_cb);
    make_menu_row(content, "Date & Time", &s_ui.val_tz,   open_datetime_cb);
    make_menu_row(content, "Sound",       &s_ui.val_vol,  open_sound_cb);
    make_menu_row(content, "Language",    &s_ui.val_lang, open_lang_cb);
    make_menu_row(content, "System Info", &s_ui.val_sys,  open_sysinfo_cb);
    make_menu_row(content, "About",       NULL,           open_about_cb);

    s_ui.root_tmr = lv_timer_create(root_sync_cb, 1000, NULL);
    root_sync_cb(NULL);
}

static void settings_destroy(void)
{
    if (s_ui.root_tmr) lv_timer_delete(s_ui.root_tmr);
    if (s_ui.sys_tmr)  lv_timer_delete(s_ui.sys_tmr);
    wifi_mgr_set_callback(NULL, NULL);
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_settings = {
    .name    = "Settings",
    .icon    = LV_SYMBOL_SETTINGS,
    .color   = LV_COLOR_MAKE(0xD7, 0x19, 0x21),
    .create  = settings_create,
    .destroy = settings_destroy,
};
