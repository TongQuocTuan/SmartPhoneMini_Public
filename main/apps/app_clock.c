// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// App Clock: 4 tab Dot-Matrix (Clock, Stopwatch, Timer, Alarm).
#include "apps/apps.h"
#include "sys/settings.h"
#include "sys/timesync.h"
#include "ui/alerts.h"
#include "ui/app_mgr.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/kit.h"
#include "ui/theme.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_timer.h"

#define MAX_LAPS 5

static struct {
    lv_obj_t *content;
    lv_obj_t *tab_btns[4];
    lv_obj_t *tab_lbls[4];
    lv_obj_t *tab_views[4];
    int active_tab;

    // Tab 0: Clock
    lv_obj_t *clk_time;
    lv_obj_t *clk_sec;
    lv_obj_t *clk_bar;
    lv_obj_t *clk_date;
    lv_obj_t *clk_tz;

    // Tab 1: Stopwatch
    lv_obj_t *sw_lbl;
    lv_obj_t *sw_start;
    lv_obj_t *sw_lap;
    lv_obj_t *sw_list;
    bool sw_run;
    int64_t sw_base_us;
    uint32_t sw_acc_ms;
    uint32_t sw_laps[MAX_LAPS];
    int sw_lap_cnt;

    // Tab 2: Timer
    lv_obj_t *tm_lbl;
    lv_obj_t *tm_bar;
    lv_obj_t *tm_start;
    lv_obj_t *tm_reset;
    uint32_t tm_set_ms;
    uint32_t tm_total_ms;

    // Tab 3: Alarm
    lv_obj_t *al_list;
    lv_obj_t *al_empty;
    lv_obj_t *add_h_roller;
    lv_obj_t *add_m_roller;

    lv_timer_t *tick;
} s_ui;

static void rebuild_alarms(void);

// ---------- Tabs ----------

static void select_tab(int idx)
{
    if (idx < 0 || idx >= 4) return;
    s_ui.active_tab = idx;
    const dot_palette_t *p = theme_pal();
    for (int i = 0; i < 4; i++) {
        bool act = (i == idx);
        lv_obj_set_style_bg_color(s_ui.tab_btns[i], lv_color_hex(act ? p->accent_hex : p->surface_hex), 0);
        lv_obj_set_style_border_color(s_ui.tab_btns[i], lv_color_hex(act ? p->accent_hex : p->border_hex), 0);
        lv_obj_set_style_text_color(s_ui.tab_lbls[i], lv_color_hex(act ? p->on_accent_hex : p->muted_hex), 0);
        if (act) lv_obj_remove_flag(s_ui.tab_views[i], LV_OBJ_FLAG_HIDDEN);
        else     lv_obj_add_flag(s_ui.tab_views[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void tab_cb(lv_event_t *e)
{
    select_tab((int)(intptr_t)lv_event_get_user_data(e));
}

// ---------- Stopwatch ----------

static uint32_t sw_elapsed_ms(void)
{
    if (!s_ui.sw_run) return s_ui.sw_acc_ms;
    int64_t dt = (esp_timer_get_time() - s_ui.sw_base_us) / 1000;
    return s_ui.sw_acc_ms + (dt > 0 ? (uint32_t)dt : 0);
}

static void sw_render_laps(void)
{
    if (!s_ui.sw_list) return;
    lv_obj_clean(s_ui.sw_list);
    for (int i = s_ui.sw_lap_cnt - 1; i >= 0; i--) {
        uint32_t ms = s_ui.sw_laps[i];
        char buf[32];
        snprintf(buf, sizeof(buf), "#%d   %02u:%02u.%02u", i + 1,
                 (unsigned)(ms / 60000), (unsigned)((ms / 1000) % 60), (unsigned)((ms / 10) % 100));
        lv_obj_t *l = lv_label_create(s_ui.sw_list);
        lv_obj_set_style_text_font(l, &font_vi_12, 0);
        theme_apply_muted(l);
        i18n_label_raw(l, buf);
    }
}

static void sw_start_cb(lv_event_t *e)
{
    (void)e;
    if (!s_ui.sw_run) {
        s_ui.sw_run = true;
        s_ui.sw_base_us = esp_timer_get_time();
        lv_label_set_text(lv_obj_get_child(s_ui.sw_start, 0), "Pause");
        lv_label_set_text(lv_obj_get_child(s_ui.sw_lap, 0), "Lap");
    } else {
        s_ui.sw_acc_ms = sw_elapsed_ms();
        s_ui.sw_run = false;
        lv_label_set_text(lv_obj_get_child(s_ui.sw_start, 0), "Resume");
        lv_label_set_text(lv_obj_get_child(s_ui.sw_lap, 0), "Reset");
    }
}

static void sw_lap_cb(lv_event_t *e)
{
    (void)e;
    if (s_ui.sw_run) {
        if (s_ui.sw_lap_cnt < MAX_LAPS) {
            s_ui.sw_laps[s_ui.sw_lap_cnt++] = sw_elapsed_ms();
            sw_render_laps();
        }
    } else {
        s_ui.sw_acc_ms = 0;
        s_ui.sw_lap_cnt = 0;
        lv_label_set_text(lv_obj_get_child(s_ui.sw_start, 0), "Start");
        lv_label_set_text(s_ui.sw_lbl, "00:00.00");
        sw_render_laps();
    }
}

// ---------- Timer ----------

static void tm_sync_ui(void)
{
    uint32_t ms = timer_running() ? timer_remaining_ms() : s_ui.tm_set_ms;
    uint32_t sec = (ms + 999) / 1000;
    char buf[16];
    snprintf(buf, sizeof(buf), "%02u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
    if (strcmp(lv_label_get_text(s_ui.tm_lbl), buf) != 0) lv_label_set_text(s_ui.tm_lbl, buf);

    uint8_t pct = 0;
    if (timer_running() && s_ui.tm_total_ms > 0) {
        pct = (uint8_t)((ms * 100u) / s_ui.tm_total_ms);
    } else if (s_ui.tm_set_ms > 0) {
        pct = 100;
    }
    dot_bar_set(s_ui.tm_bar, pct);

    const char *st_txt = !timer_running() ? "Start" : timer_paused() ? "Resume" : "Pause";
    lv_label_set_text(lv_obj_get_child(s_ui.tm_start, 0), st_txt);
}

static void tm_preset_cb(lv_event_t *e)
{
    if (timer_running()) return;
    int mins = (int)(intptr_t)lv_event_get_user_data(e);
    s_ui.tm_set_ms = (uint32_t)mins * 60000u;
    s_ui.tm_total_ms = s_ui.tm_set_ms;
    tm_sync_ui();
}

static void tm_start_cb(lv_event_t *e)
{
    (void)e;
    if (!timer_running()) {
        if (s_ui.tm_set_ms == 0) s_ui.tm_set_ms = 60000u;
        s_ui.tm_total_ms = s_ui.tm_set_ms;
        timer_start(s_ui.tm_set_ms);
    } else if (timer_paused()) {
        timer_resume();
    } else {
        timer_pause();
    }
    tm_sync_ui();
}

static void tm_reset_cb(lv_event_t *e)
{
    (void)e;
    timer_cancel();
    tm_sync_ui();
}

// ---------- Alarm ----------

static void al_toggle_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    lv_obj_t *sw = lv_event_get_target_obj(e);
    alarm_set_enabled(idx, lv_obj_has_state(sw, LV_STATE_CHECKED));
}

static void al_del_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    alarm_remove(idx);
    rebuild_alarms();
}

static void al_save_cb(lv_event_t *e)
{
    (void)e;
    uint8_t h = (uint8_t)lv_roller_get_selected(s_ui.add_h_roller);
    uint8_t m = (uint8_t)lv_roller_get_selected(s_ui.add_m_roller);
    alarm_add(h, m);
    app_mgr_pop_page();
    rebuild_alarms();
}

static void style_dot_roller(lv_obj_t *r)
{
    const dot_palette_t *p = theme_pal();
    lv_obj_set_style_bg_color(r, lv_color_hex(p->surface_hex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(r, lv_color_hex(p->border_hex), LV_PART_MAIN);
    lv_obj_set_style_border_width(r, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(r, 10, LV_PART_MAIN);
    lv_obj_set_style_text_color(r, lv_color_hex(p->muted_hex), LV_PART_MAIN);
    lv_obj_set_style_text_font(r, &font_dot_16, LV_PART_MAIN);

    lv_obj_set_style_bg_color(r, lv_color_hex(p->accent_hex), LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_hex(p->on_accent_hex), LV_PART_SELECTED);
    lv_obj_set_style_text_font(r, &font_dot_24, LV_PART_SELECTED);
}

static void al_add_open_cb(lv_event_t *e)
{
    (void)e;
    if (alarm_count() >= ALARM_MAX) return;
    lv_obj_t *pg = app_mgr_push_page("New Alarm");
    if (!pg) return;
    lv_obj_set_style_pad_all(pg, 12, 0);
    lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pg, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    static char h_opts[24 * 3 + 1];
    static char m_opts[60 * 3 + 1];
    if (!h_opts[0]) {
        char *p = h_opts;
        for (int i = 0; i < 24; i++) p += sprintf(p, i == 23 ? "%02d" : "%02d\n", i);
        p = m_opts;
        for (int i = 0; i < 60; i++) p += sprintf(p, i == 59 ? "%02d" : "%02d\n", i);
    }

    lv_obj_t *row = lv_obj_create(pg);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), 150);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 10, 0);

    s_ui.add_h_roller = lv_roller_create(row);
    lv_roller_set_options(s_ui.add_h_roller, h_opts, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(s_ui.add_h_roller, 3);
    lv_obj_set_width(s_ui.add_h_roller, 84);
    lv_roller_set_selected(s_ui.add_h_roller, 7, LV_ANIM_OFF);
    style_dot_roller(s_ui.add_h_roller);

    lv_obj_t *col = lv_label_create(row);
    lv_obj_set_style_text_font(col, &font_dot_24, 0);
    theme_apply_accent_text(col);
    lv_label_set_text(col, ":");

    s_ui.add_m_roller = lv_roller_create(row);
    lv_roller_set_options(s_ui.add_m_roller, m_opts, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(s_ui.add_m_roller, 3);
    lv_obj_set_width(s_ui.add_m_roller, 84);
    lv_roller_set_selected(s_ui.add_m_roller, 0, LV_ANIM_OFF);
    style_dot_roller(s_ui.add_m_roller);

    lv_obj_t *save = kit_accent_button(pg, "Save Alarm");
    lv_obj_set_width(save, LV_PCT(100));
    lv_obj_add_event_cb(save, al_save_cb, LV_EVENT_CLICKED, NULL);
}

static void rebuild_alarms(void)
{
    if (!s_ui.al_list) return;
    lv_obj_clean(s_ui.al_list);
    int n = alarm_count();
    if (n == 0) {
        lv_obj_remove_flag(s_ui.al_empty, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_add_flag(s_ui.al_empty, LV_OBJ_FLAG_HIDDEN);

    for (int i = 0; i < n; i++) {
        alarm_t a = alarm_get(i);
        lv_obj_t *c = kit_card(s_ui.al_list);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(c, 10, 0);
        lv_obj_set_style_pad_ver(c, 8, 0);

        char buf[12];
        snprintf(buf, sizeof(buf), "%02u:%02u", a.hour, a.min);
        lv_obj_t *tl = lv_label_create(c);
        lv_obj_set_style_text_font(tl, &font_dot_24, 0);
        if (a.enabled) theme_apply_ink(tl);
        else           theme_apply_muted(tl);
        lv_label_set_text(tl, buf);

        lv_obj_t *rhs = lv_obj_create(c);
        lv_obj_remove_style_all(rhs);
        lv_obj_set_size(rhs, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(rhs, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(rhs, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(rhs, 8, 0);

        lv_obj_t *sw = kit_dot_switch(rhs);
        if (a.enabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
        lv_obj_add_event_cb(sw, al_toggle_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);

        lv_obj_t *del = lv_obj_create(rhs);
        lv_obj_remove_style_all(del);
        theme_apply_button(del);
        lv_obj_set_size(del, 26, 26);
        lv_obj_set_style_radius(del, LV_RADIUS_CIRCLE, 0);
        lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(del, al_del_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *x = lv_label_create(del);
        lv_label_set_text(x, LV_SYMBOL_CLOSE);
        lv_obj_set_style_text_font(x, &font_vi_12, 0);
        theme_apply_muted(x);
        lv_obj_center(x);
    }
}

// ---------- Tick ----------

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_ui.content) return;

    if (s_ui.active_tab == 0) {
        char tb[16], sb[8], db[48], tz[16];
        int sec = 0;
        if (timesync_is_valid()) {
            time_t now = time(NULL);
            struct tm tm;
            localtime_r(&now, &tm);
            kit_format_time(tb, sizeof(tb), &tm, false);
            snprintf(sb, sizeof(sb), ":%02d", tm.tm_sec);
            i18n_date(db, sizeof(db), &tm, I18N_DATE_FULL);
            sec = tm.tm_sec;
        } else {
            strcpy(tb, "--:--");
            strcpy(sb, ":--");
            strcpy(db, TR("Not synced"));
        }
        timesync_format_tz(settings_get_tz_offset_min(), tz, sizeof(tz));
        if (strcmp(lv_label_get_text(s_ui.clk_time), tb) != 0) lv_label_set_text(s_ui.clk_time, tb);
        if (strcmp(lv_label_get_text(s_ui.clk_sec), sb) != 0)  lv_label_set_text(s_ui.clk_sec, sb);
        if (strcmp(lv_label_get_text(s_ui.clk_date), db) != 0) lv_label_set_text(s_ui.clk_date, db);
        if (strcmp(lv_label_get_text(s_ui.clk_tz), tz) != 0)   lv_label_set_text(s_ui.clk_tz, tz);
        dot_bar_set(s_ui.clk_bar, (uint8_t)((sec * 100) / 59));
    } else if (s_ui.active_tab == 1 && s_ui.sw_run) {
        uint32_t ms = sw_elapsed_ms();
        char buf[16];
        snprintf(buf, sizeof(buf), "%02u:%02u.%02u",
                 (unsigned)(ms / 60000), (unsigned)((ms / 1000) % 60), (unsigned)((ms / 10) % 100));
        lv_label_set_text(s_ui.sw_lbl, buf);
    } else if (s_ui.active_tab == 2) {
        tm_sync_ui();
    }
}

static void content_del_cb(lv_event_t *e)
{
    if (s_ui.content == lv_event_get_target(e)) {
        if (s_ui.tick) lv_timer_delete(s_ui.tick);
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

static void clock_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    s_ui.tm_set_ms = 5u * 60000u;
    s_ui.tm_total_ms = s_ui.tm_set_ms;
    lv_obj_add_event_cb(content, content_del_cb, LV_EVENT_DELETE, NULL);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(content, 10, 0);
    lv_obj_set_style_pad_top(content, 4, 0);
    lv_obj_set_style_pad_bottom(content, 8, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(content, 8, 0);

    // Thanh chọn 4 tab kiểu Nothing OS
    lv_obj_t *bar = lv_obj_create(content);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), 28);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 4, 0);
    static const char *const k_tabs[4] = {"Clock", "SW", "Timer", "Alarm"};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = lv_obj_create(bar);
        lv_obj_remove_style_all(b);
        lv_obj_set_height(b, 28);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_style_radius(b, 7, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *l = lv_label_create(b);
        lv_obj_set_style_text_font(l, &font_vi_12, 0);
        lv_label_set_text(l, k_tabs[i]);
        lv_obj_center(l);
        s_ui.tab_btns[i] = b;
        s_ui.tab_lbls[i] = l;
    }

    // Container nội dung tab
    lv_obj_t *body = lv_obj_create(content);
    lv_obj_remove_style_all(body);
    lv_obj_set_width(body, LV_PCT(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < 4; i++) {
        lv_obj_t *v = lv_obj_create(body);
        lv_obj_remove_style_all(v);
        lv_obj_set_size(v, LV_PCT(100), LV_PCT(100));
        lv_obj_set_flex_flow(v, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(v, 8, 0);
        lv_obj_set_scroll_dir(v, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(v, LV_SCROLLBAR_MODE_OFF);
        s_ui.tab_views[i] = v;
    }

    // --- TAB 0: CLOCK ---
    {
        lv_obj_t *v = s_ui.tab_views[0];
        lv_obj_t *card = kit_card(v);
        lv_obj_set_style_pad_all(card, 14, 0);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 8, 0);

        s_ui.clk_tz = lv_label_create(card);
        lv_obj_set_style_text_font(s_ui.clk_tz, &font_vi_12, 0);
        theme_apply_accent_text(s_ui.clk_tz);
        lv_label_set_text(s_ui.clk_tz, "UTC+7");

        s_ui.clk_time = lv_label_create(card);
        lv_obj_set_style_text_font(s_ui.clk_time, &font_dot_48, 0);
        theme_apply_ink(s_ui.clk_time);
        lv_label_set_text(s_ui.clk_time, "--:--");

        s_ui.clk_sec = lv_label_create(card);
        lv_obj_set_style_text_font(s_ui.clk_sec, &font_dot_16, 0);
        theme_apply_accent_text(s_ui.clk_sec);
        lv_label_set_text(s_ui.clk_sec, ":--");

        s_ui.clk_bar = dot_bar_create(card, 12, 160, 6, true);

        s_ui.clk_date = lv_label_create(card);
        lv_obj_set_style_text_font(s_ui.clk_date, &font_vi_12, 0);
        theme_apply_muted(s_ui.clk_date);
        lv_label_set_text(s_ui.clk_date, "--");
    }

    // --- TAB 1: STOPWATCH ---
    {
        lv_obj_t *v = s_ui.tab_views[1];
        lv_obj_t *card = kit_card(v);
        lv_obj_set_style_pad_all(card, 14, 0);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        s_ui.sw_lbl = lv_label_create(card);
        lv_obj_set_style_text_font(s_ui.sw_lbl, &font_dot_24, 0);
        theme_apply_ink(s_ui.sw_lbl);
        lv_label_set_text(s_ui.sw_lbl, "00:00.00");

        lv_obj_t *brow = lv_obj_create(v);
        lv_obj_remove_style_all(brow);
        lv_obj_set_size(brow, LV_PCT(100), 36);
        lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(brow, 8, 0);

        s_ui.sw_start = kit_accent_button(brow, "Start");
        lv_obj_set_flex_grow(s_ui.sw_start, 1);
        lv_obj_add_event_cb(s_ui.sw_start, sw_start_cb, LV_EVENT_CLICKED, NULL);

        s_ui.sw_lap = kit_button(brow, "Reset", lv_color_black());
        lv_obj_set_flex_grow(s_ui.sw_lap, 1);
        lv_obj_add_event_cb(s_ui.sw_lap, sw_lap_cb, LV_EVENT_CLICKED, NULL);

        s_ui.sw_list = kit_card(v);
        lv_obj_set_style_pad_all(s_ui.sw_list, 8, 0);
        lv_obj_set_style_pad_row(s_ui.sw_list, 4, 0);
        lv_obj_set_flex_grow(s_ui.sw_list, 1);
    }

    // --- TAB 2: TIMER ---
    {
        lv_obj_t *v = s_ui.tab_views[2];
        lv_obj_t *card = kit_card(v);
        lv_obj_set_style_pad_all(card, 14, 0);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 10, 0);

        s_ui.tm_lbl = lv_label_create(card);
        lv_obj_set_style_text_font(s_ui.tm_lbl, &font_dot_48, 0);
        theme_apply_ink(s_ui.tm_lbl);
        lv_label_set_text(s_ui.tm_lbl, "05:00");

        s_ui.tm_bar = dot_bar_create(card, 12, 160, 6, true);

        // Quick preset chips
        lv_obj_t *prow = lv_obj_create(v);
        lv_obj_remove_style_all(prow);
        lv_obj_set_size(prow, LV_PCT(100), 30);
        lv_obj_set_flex_flow(prow, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(prow, 6, 0);
        static const int k_mins[4] = {1, 3, 5, 15};
        static const char *const k_mlbl[4] = {"1m", "3m", "5m", "15m"};
        for (int i = 0; i < 4; i++) {
            lv_obj_t *pb = kit_button(prow, k_mlbl[i], lv_color_black());
            lv_obj_set_height(pb, 30);
            lv_obj_set_flex_grow(pb, 1);
            lv_obj_add_event_cb(pb, tm_preset_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k_mins[i]);
        }

        lv_obj_t *brow = lv_obj_create(v);
        lv_obj_remove_style_all(brow);
        lv_obj_set_size(brow, LV_PCT(100), 36);
        lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(brow, 8, 0);

        s_ui.tm_start = kit_accent_button(brow, "Start");
        lv_obj_set_flex_grow(s_ui.tm_start, 1);
        lv_obj_add_event_cb(s_ui.tm_start, tm_start_cb, LV_EVENT_CLICKED, NULL);

        s_ui.tm_reset = kit_button(brow, "Reset", lv_color_black());
        lv_obj_set_flex_grow(s_ui.tm_reset, 1);
        lv_obj_add_event_cb(s_ui.tm_reset, tm_reset_cb, LV_EVENT_CLICKED, NULL);
    }

    // --- TAB 3: ALARM ---
    {
        lv_obj_t *v = s_ui.tab_views[3];
        lv_obj_t *add = kit_accent_button(v, "+ Add Alarm");
        lv_obj_set_width(add, LV_PCT(100));
        lv_obj_add_event_cb(add, al_add_open_cb, LV_EVENT_CLICKED, NULL);

        s_ui.al_empty = lv_label_create(v);
        lv_obj_set_style_text_font(s_ui.al_empty, &font_vi_12, 0);
        theme_apply_muted(s_ui.al_empty);
        lv_label_set_text(s_ui.al_empty, "No alarms");

        s_ui.al_list = lv_obj_create(v);
        lv_obj_remove_style_all(s_ui.al_list);
        lv_obj_set_size(s_ui.al_list, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(s_ui.al_list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(s_ui.al_list, 6, 0);
        rebuild_alarms();
    }

    select_tab(0);
    tm_sync_ui();
    s_ui.tick = lv_timer_create(tick_cb, 100, NULL);
    tick_cb(NULL);
}

static void clock_destroy(void)
{
    if (s_ui.tick) lv_timer_delete(s_ui.tick);
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_clock = {
    .name    = "Clock",
    .icon    = LV_SYMBOL_BELL,
    .color   = LV_COLOR_MAKE(0xD7, 0x19, 0x21),
    .create  = clock_create,
    .destroy = clock_destroy,
};
