// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Clock: lv_tabview 4 tab "Clock" / "Stopwatch" / "Timer" / "Alarm".
// - Timer: 2 roller phút/giây → Start; khi chạy: MM:SS lớn + Cancel / Pause-Resume. Trạng thái nằm
//   trong ui/alerts (chạy cả khi đóng app); lv_timer 250 ms chỉ cập nhật khi tab Timer đang hiện.
// - Alarm: ≤ 5 hàng giờ + công tắc; nút "+" (thanh tiêu đề, chỉ hiện ở tab Alarm) → trang con chọn
//   giờ/phút + Save; chạm giữ một hàng → xoá.
// - Clock: giờ HH:MM:SS (Montserrat 48) + ngày trong thẻ kính; lv_timer 250 ms, chỉ set text
//   khi chuỗi đổi (≈ 1 lần/giây). Chưa đồng bộ giờ → "--:--:--" / "Not synced".
// - Stopwatch: thời gian tính từ lv_tick (không phụ thuộc timer) nên đồng hồ bấm giờ VẪN chạy
//   khi đóng app (như iOS) — trạng thái nằm trong biến tĩnh, mở lại app dựng lại UI từ đó.
//   Label "MM:SS.cs" cập nhật bằng lv_timer 33 ms CHỈ khi đang chạy (tạo khi Start, xoá khi Stop).
//   Start/Stop (xanh lá/đỏ), Lap/Reset, danh sách lap mới nhất ở trên (tối đa 20, bỏ lap cũ nhất).
// - destroy(): xoá cả hai timer. Các object do app_mgr xoá; không có handler LV_EVENT_DELETE
//   nên mở lại app trong lúc hiệu ứng đóng không ảnh hưởng con trỏ mới.
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "sys/timesync.h"
#include "ui/alerts.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define CLOCK_POLL_MS   250
#define SW_TICK_MS      33
#define LAP_MAX         20
#define TAB_BAR_H       34
#define SW_BTN_W        92
#define SW_BTN_H        40

// ---------- Trạng thái stopwatch (sống qua các lần mở app) ----------
static bool s_sw_running;
static uint32_t s_sw_start;        // lv_tick lúc Start gần nhất
static uint32_t s_sw_acc;          // ms tích luỹ trước lần Start gần nhất
static uint32_t s_lap_ms[LAP_MAX]; // thời lượng từng lap, [0] = cũ nhất
static uint32_t s_lap_no[LAP_MAX]; // số thứ tự lap tương ứng
static int s_lap_n;
static uint32_t s_lap_total;       // tổng thời gian tới lap gần nhất
static uint32_t s_lap_counter;     // số lap đã ghi (đánh số)

// ---------- Object / timer của phiên UI hiện tại ----------
static lv_obj_t *s_time_lbl;
static lv_obj_t *s_date_lbl;
static lv_obj_t *s_sw_lbl;
static lv_obj_t *s_btn_start;
static lv_obj_t *s_btn_start_lbl;
static lv_obj_t *s_btn_lap;
static lv_obj_t *s_btn_lap_lbl;
static lv_obj_t *s_lap_list;
static lv_timer_t *s_clock_timer;
static lv_timer_t *s_sw_timer;
static char s_time_str[16];
static char s_date_str[32];

enum { TAB_CLOCK, TAB_SW, TAB_TIMER, TAB_ALARM };
static lv_obj_t *s_tv;
static lv_obj_t *s_plus;
// Timer
static lv_obj_t *s_tm_set;       // nhóm roller + Start (khi không chạy)
static lv_obj_t *s_tm_run;       // nhóm đếm ngược + nút (khi chạy)
static lv_obj_t *s_tm_min, *s_tm_sec;
static lv_obj_t *s_tm_lbl;
static lv_obj_t *s_tm_pause_lbl;
static lv_obj_t *s_tm_pause;
static lv_obj_t *s_tm_start;
static lv_timer_t *s_tm_timer;
static int s_tm_shown = -1;      // giây đang hiện (-1 = chưa)
// Alarm
static lv_obj_t *s_al_list;
static lv_obj_t *s_al_empty;
static lv_obj_t *s_new_h, *s_new_m;
static char s_opts60[60 * 3];
static char s_opts24[24 * 3];
static char s_sw_str[32];

// ---------- Clock ----------

static void clock_update(void)
{
    char tbuf[16];
    char dbuf[32];
    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm_now;
        localtime_r(&now, &tm_now);
        // Font 48: "12:59:59 PM" không vừa 240 px → AM/PM chuyển xuống dòng ngày
        kit_format_time(tbuf, sizeof(tbuf), &tm_now, true);
        char *sp = strchr(tbuf, ' ');
        if (sp) {
            *sp = '\0';
            snprintf(dbuf, sizeof(dbuf), "%s  ", sp + 1);
        } else {
            dbuf[0] = '\0';
        }
        size_t dl = strlen(dbuf);
        i18n_date(dbuf + dl, sizeof(dbuf) - dl, &tm_now, I18N_DATE_FULL);
    } else {
        strcpy(tbuf, "--:--:--");
        strcpy(dbuf, "Not synced");
    }
    if (strcmp(tbuf, s_time_str) != 0) {
        strcpy(s_time_str, tbuf);
        lv_label_set_text(s_time_lbl, s_time_str);
    }
    if (strcmp(dbuf, s_date_str) != 0) {
        strcpy(s_date_str, dbuf);
        lv_label_set_text(s_date_lbl, s_date_str);
    }
}

static void clock_timer_cb(lv_timer_t *t)
{
    (void)t;
    clock_update();
}

static void build_clock_tab(lv_obj_t *tab)
{
    lv_obj_t *card = lv_obj_create(tab);
    lv_obj_remove_style_all(card);
    theme_apply_glass(card);
    lv_obj_set_size(card, 224, 150);
    lv_obj_align(card, LV_ALIGN_TOP_MID, 0, 16);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    s_time_lbl = lv_label_create(card);
    lv_obj_set_style_text_font(s_time_lbl, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_time_lbl, lv_color_white(), 0);
    lv_label_set_text(s_time_lbl, "");
    lv_obj_align(s_time_lbl, LV_ALIGN_TOP_MID, 0, 22);

    s_date_lbl = lv_label_create(card);
    lv_obj_set_style_text_font(s_date_lbl, &font_vi_14, 0);
    lv_obj_set_style_text_color(s_date_lbl, lv_color_white(), 0);
    lv_label_set_text(s_date_lbl, "");
    lv_obj_align(s_date_lbl, LV_ALIGN_TOP_MID, 0, 84);

    lv_obj_t *tz = lv_label_create(card);
    lv_obj_set_style_text_font(tz, &font_vi_14, 0);
    lv_obj_set_style_text_color(tz, lv_color_white(), 0);
    lv_obj_set_style_text_opa(tz, LV_OPA_60, 0);
    lv_label_set_text(tz, "Ho Chi Minh City  (UTC+7)");
    lv_obj_align(tz, LV_ALIGN_TOP_MID, 0, 110);

    s_time_str[0] = '\0';
    s_date_str[0] = '\0';
    clock_update();
}

// ---------- Stopwatch ----------

static uint32_t sw_elapsed(void)
{
    return s_sw_acc + (s_sw_running ? lv_tick_elaps(s_sw_start) : 0);
}

static void fmt_sw(uint32_t ms, char *out, size_t cap)
{
    unsigned cs = (unsigned)((ms / 10u) % 100u);
    unsigned sec = (unsigned)((ms / 1000u) % 60u);
    unsigned min = (unsigned)((ms / 60000u) % 100u);
    snprintf(out, cap, "%02u:%02u.%02u", min, sec, cs);
}

static void sw_update_label(void)
{
    char buf[32];
    fmt_sw(sw_elapsed(), buf, sizeof(buf));
    if (strcmp(buf, s_sw_str) != 0) {
        strcpy(s_sw_str, buf);
        lv_label_set_text(s_sw_lbl, s_sw_str);
    }
}

static void sw_timer_cb(lv_timer_t *t)
{
    (void)t;
    sw_update_label();
}

static void sw_timer_set(bool on)
{
    if (on && !s_sw_timer) {
        s_sw_timer = lv_timer_create(sw_timer_cb, SW_TICK_MS, NULL);
    } else if (!on && s_sw_timer) {
        lv_timer_delete(s_sw_timer);
        s_sw_timer = NULL;
    }
}

static void sw_update_buttons(void)
{
    lv_label_set_text(s_btn_start_lbl, s_sw_running ? "Stop" : "Start");
    lv_obj_set_style_bg_color(s_btn_start, s_sw_running ? THEME_RED : THEME_GREEN, 0);

    bool can_reset = !s_sw_running && (sw_elapsed() > 0 || s_lap_n > 0);
    lv_label_set_text(s_btn_lap_lbl, (s_sw_running || !can_reset) ? "Lap" : "Reset");
    if (s_sw_running || can_reset) {
        lv_obj_remove_state(s_btn_lap, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(s_btn_lap, LV_STATE_DISABLED);
    }
}

static void lap_row_add(uint32_t no, uint32_t ms)
{
    lv_obj_t *row = lv_obj_create(s_lap_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), 28);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, lv_color_white(), 0);
    lv_obj_set_style_border_opa(row, LV_OPA_20, 0);

    lv_obj_t *l = lv_label_create(row);
    lv_label_set_text_fmt(l, "Lap %u", (unsigned)no);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);

    char buf[32];
    fmt_sw(ms, buf, sizeof(buf));
    lv_obj_t *r = lv_label_create(row);
    lv_label_set_text(r, buf);
    lv_obj_align(r, LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_move_to_index(row, 0);   // mới nhất ở trên cùng
}

static void lap_list_rebuild(void)
{
    lv_obj_clean(s_lap_list);
    for (int i = 0; i < s_lap_n; i++) {   // cũ → mới; mỗi dòng mới chèn lên đầu
        lap_row_add(s_lap_no[i], s_lap_ms[i]);
    }
}

static void start_btn_cb(lv_event_t *e)
{
    (void)e;
    if (s_sw_running) {
        s_sw_acc += lv_tick_elaps(s_sw_start);
        s_sw_running = false;
        sw_timer_set(false);
    } else {
        s_sw_start = lv_tick_get();
        s_sw_running = true;
        sw_timer_set(true);
    }
    sw_update_label();
    sw_update_buttons();
}

static void lap_btn_cb(lv_event_t *e)
{
    (void)e;
    if (s_sw_running) {
        uint32_t now = sw_elapsed();
        uint32_t ms = now - s_lap_total;
        s_lap_total = now;
        s_lap_counter++;
        if (s_lap_n == LAP_MAX) {
            memmove(&s_lap_ms[0], &s_lap_ms[1], (LAP_MAX - 1) * sizeof(s_lap_ms[0]));
            memmove(&s_lap_no[0], &s_lap_no[1], (LAP_MAX - 1) * sizeof(s_lap_no[0]));
            s_lap_n--;
            lv_obj_t *oldest = lv_obj_get_child(s_lap_list, -1);   // dòng cuối = cũ nhất
            if (oldest) {
                lv_obj_delete(oldest);
            }
        }
        s_lap_ms[s_lap_n] = ms;
        s_lap_no[s_lap_n] = s_lap_counter;
        s_lap_n++;
        lap_row_add(s_lap_counter, ms);
        lv_obj_scroll_to_y(s_lap_list, 0, LV_ANIM_ON);
    } else {
        // Reset
        s_sw_acc = 0;
        s_lap_n = 0;
        s_lap_total = 0;
        s_lap_counter = 0;
        lv_obj_clean(s_lap_list);
        sw_update_label();
    }
    sw_update_buttons();
}

static lv_obj_t *make_pill(lv_obj_t *parent, lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, SW_BTN_W, SW_BTN_H);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &font_vi_20, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    *lbl_out = l;
    return b;
}

static void build_stopwatch_tab(lv_obj_t *tab)
{
    s_sw_lbl = lv_label_create(tab);
    lv_obj_set_style_text_font(s_sw_lbl, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_sw_lbl, lv_color_white(), 0);
    lv_label_set_text(s_sw_lbl, "");
    lv_obj_align(s_sw_lbl, LV_ALIGN_TOP_MID, 0, 2);

    s_btn_lap = make_pill(tab, &s_btn_lap_lbl);
    theme_apply_glass_button(s_btn_lap);
    lv_obj_set_style_radius(s_btn_lap, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_opa(s_btn_lap, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_align(s_btn_lap, LV_ALIGN_TOP_LEFT, 16, 60);
    lv_obj_add_event_cb(s_btn_lap, lap_btn_cb, LV_EVENT_CLICKED, NULL);

    s_btn_start = make_pill(tab, &s_btn_start_lbl);
    lv_obj_set_style_bg_opa(s_btn_start, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(s_btn_start, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_align(s_btn_start, LV_ALIGN_TOP_RIGHT, -16, 60);
    lv_obj_add_event_cb(s_btn_start, start_btn_cb, LV_EVENT_CLICKED, NULL);

    s_lap_list = lv_obj_create(tab);
    lv_obj_remove_style_all(s_lap_list);
    theme_apply_glass(s_lap_list);
    lv_obj_set_style_radius(s_lap_list, 16, 0);
    lv_obj_set_style_pad_hor(s_lap_list, 14, 0);
    lv_obj_set_style_pad_ver(s_lap_list, 2, 0);
    lv_obj_set_style_text_font(s_lap_list, &font_vi_14, 0);
    lv_obj_set_size(s_lap_list, 208, 100);
    lv_obj_align(s_lap_list, LV_ALIGN_TOP_MID, 0, 110);
    lv_obj_set_flex_flow(s_lap_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_lap_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_lap_list, LV_SCROLLBAR_MODE_OFF);

    s_sw_str[0] = '\0';
    sw_update_label();
    lap_list_rebuild();
    sw_update_buttons();
    sw_timer_set(s_sw_running);
}

// ---------- Timer ----------

static void build_opts(char *buf, int n)
{
    char *p = buf;
    for (int i = 0; i < n; i++) {
        p += sprintf(p, i ? "\n%02d" : "%02d", i);
    }
}

static lv_obj_t *make_roller(lv_obj_t *parent, const char *opts)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r, 3);
    lv_obj_set_width(r, 76);
    lv_obj_set_style_text_font(r, &font_vi_28, 0);
    lv_obj_set_style_text_color(r, lv_color_white(), 0);
    lv_obj_set_style_text_opa(r, LV_OPA_50, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_text_font(r, &font_vi_28, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_white(), LV_PART_SELECTED);
    lv_obj_set_style_bg_color(r, lv_color_white(), LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(r, 50, LV_PART_SELECTED);
    lv_obj_set_style_radius(r, 12, LV_PART_SELECTED);
    return r;
}

static lv_obj_t *roller_caption(lv_obj_t *parent, lv_obj_t *roller, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_opa(l, LV_OPA_70, 0);
    lv_obj_align_to(l, roller, LV_ALIGN_OUT_RIGHT_MID, 4, 0);
    return l;
}

static void tm_render(void)
{
    if (!s_tm_set) {
        return;
    }
    bool run = timer_running();
    if (run) {
        lv_obj_add_flag(s_tm_set, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_tm_run, LV_OBJ_FLAG_HIDDEN);
        uint32_t left = (timer_remaining_ms() + 999) / 1000;
        if ((int)left != s_tm_shown) {
            s_tm_shown = (int)left;
            lv_label_set_text_fmt(s_tm_lbl, "%02u:%02u", (unsigned)(left / 60), (unsigned)(left % 60));
        }
        bool paused = timer_paused();
        lv_label_set_text(s_tm_pause_lbl, paused ? "Resume" : "Pause");
        lv_obj_set_style_bg_color(s_tm_pause, paused ? THEME_GREEN : THEME_ORANGE, 0);
    } else {
        lv_obj_remove_flag(s_tm_set, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_tm_run, LV_OBJ_FLAG_HIDDEN);
        s_tm_shown = -1;
        bool zero = lv_roller_get_selected(s_tm_min) == 0 && lv_roller_get_selected(s_tm_sec) == 0;
        if (zero) {
            lv_obj_add_state(s_tm_start, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_tm_start, LV_STATE_DISABLED);
        }
    }
}

static void tm_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (s_tv && lv_tabview_get_tab_active(s_tv) == TAB_TIMER) {
        tm_render();
    }
}

static void tm_roller_cb(lv_event_t *e)
{
    (void)e;
    tm_render();
}

static void tm_start_cb(lv_event_t *e)
{
    (void)e;
    uint32_t sec = lv_roller_get_selected(s_tm_min) * 60u + lv_roller_get_selected(s_tm_sec);
    if (sec > 0) {
        timer_start(sec * 1000u);
        tm_render();
    }
}

static void tm_pause_cb(lv_event_t *e)
{
    (void)e;
    if (timer_paused()) {
        timer_resume();
    } else {
        timer_pause();
    }
    tm_render();
}

static void tm_cancel_cb(lv_event_t *e)
{
    (void)e;
    timer_cancel();
    tm_render();
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void build_timer_tab(lv_obj_t *tab)
{
    build_opts(s_opts60, 60);

    s_tm_set = plain(tab);
    s_tm_min = make_roller(s_tm_set, s_opts60);
    lv_obj_align(s_tm_min, LV_ALIGN_TOP_LEFT, 24, 4);
    roller_caption(s_tm_set, s_tm_min, "min");
    s_tm_sec = make_roller(s_tm_set, s_opts60);
    lv_obj_align(s_tm_sec, LV_ALIGN_TOP_LEFT, 128, 4);
    roller_caption(s_tm_set, s_tm_sec, "sec");
    lv_roller_set_selected(s_tm_min, 5, LV_ANIM_OFF);
    lv_obj_add_event_cb(s_tm_min, tm_roller_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_tm_sec, tm_roller_cb, LV_EVENT_VALUE_CHANGED, NULL);
    s_tm_start = kit_button(s_tm_set, "Start", THEME_GREEN);
    lv_obj_set_size(s_tm_start, 160, 40);
    lv_obj_align(s_tm_start, LV_ALIGN_TOP_MID, 0, 150);
    lv_obj_add_event_cb(s_tm_start, tm_start_cb, LV_EVENT_CLICKED, NULL);

    s_tm_run = plain(tab);
    s_tm_lbl = lv_label_create(s_tm_run);
    lv_obj_set_style_text_font(s_tm_lbl, &lv_font_montserrat_48, 0);
    lv_obj_align(s_tm_lbl, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_t *cancel = kit_button(s_tm_run, "Cancel", lv_color_black());
    lv_obj_set_size(cancel, SW_BTN_W, SW_BTN_H);
    lv_obj_align(cancel, LV_ALIGN_TOP_LEFT, 16, 150);
    lv_obj_add_event_cb(cancel, tm_cancel_cb, LV_EVENT_CLICKED, NULL);
    s_tm_pause = kit_button(s_tm_run, "Pause", THEME_ORANGE);
    s_tm_pause_lbl = lv_obj_get_child(s_tm_pause, 0);
    lv_obj_set_size(s_tm_pause, SW_BTN_W, SW_BTN_H);
    lv_obj_align(s_tm_pause, LV_ALIGN_TOP_RIGHT, -16, 150);
    lv_obj_add_event_cb(s_tm_pause, tm_pause_cb, LV_EVENT_CLICKED, NULL);

    s_tm_shown = -1;
    tm_render();
    s_tm_timer = lv_timer_create(tm_timer_cb, CLOCK_POLL_MS, NULL);
}

// ---------- Alarm ----------

static void al_rebuild(void);

static void al_rebuild_async(void *arg)
{
    (void)arg;
    al_rebuild();
}

static void al_switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = (lv_obj_t *)lv_event_get_target(e);
    alarm_set_enabled((int)(intptr_t)lv_event_get_user_data(e), lv_obj_has_state(sw, LV_STATE_CHECKED));
}

static void al_long_cb(lv_event_t *e)
{
    alarm_remove((int)(intptr_t)lv_event_get_user_data(e));
    lv_indev_t *indev = lv_indev_active();
    if (indev) {
        lv_indev_wait_release(indev);
    }
    lv_async_call(al_rebuild_async, NULL);   // không xoá hàng ngay trong sự kiện của chính nó
}

static void al_rebuild(void)
{
    if (!s_al_list) {
        return;
    }
    lv_obj_clean(s_al_list);
    int n = alarm_count();
    for (int i = 0; i < n; i++) {
        alarm_t a = alarm_get(i);
        lv_obj_t *row = lv_obj_create(s_al_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 44);
        lv_obj_set_style_pad_hor(row, 12, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_STATE_PRESSED);
        if (i > 0) {
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_color(row, lv_color_white(), 0);
            lv_obj_set_style_border_opa(row, LV_OPA_20, 0);
        }
        lv_obj_add_event_cb(row, al_long_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);

        struct tm t = {0};
        t.tm_hour = a.hour;
        t.tm_min = a.min;
        char buf[16];
        kit_format_time(buf, sizeof(buf), &t, false);
        lv_obj_t *l = lv_label_create(row);
        lv_label_set_text(l, buf);
        lv_obj_set_style_text_font(l, &font_vi_28, 0);
        lv_obj_set_style_text_opa(l, a.enabled ? LV_OPA_COVER : LV_OPA_50, 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t *sw = lv_switch_create(row);
        lv_obj_set_size(sw, 46, 26);
        lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sw, LV_OPA_30, LV_PART_MAIN);
        lv_obj_set_style_border_width(sw, 0, LV_PART_MAIN);
        lv_obj_set_style_bg_color(sw, THEME_GREEN, LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_KNOB);
        if (a.enabled) {
            lv_obj_add_state(sw, LV_STATE_CHECKED);
        }
        lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_event_cb(sw, al_switch_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
    }
    if (n == 0) {
        lv_obj_add_flag(s_al_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_al_empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_al_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_al_empty, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_plus) {
        if (n >= ALARM_MAX) {
            lv_obj_add_state(s_plus, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_plus, LV_STATE_DISABLED);
        }
    }
}

static void new_deleted_cb(lv_event_t *e)
{
    (void)e;
    s_new_h = s_new_m = NULL;
}

static void new_save_cb(lv_event_t *e)
{
    (void)e;
    if (!s_new_h) {
        return;
    }
    alarm_add((uint8_t)lv_roller_get_selected(s_new_h), (uint8_t)lv_roller_get_selected(s_new_m));
    al_rebuild();
    app_mgr_pop_page();
}

static void plus_cb(lv_event_t *e)
{
    (void)e;
    if (alarm_count() >= ALARM_MAX) {
        return;
    }
    lv_obj_t *content = app_mgr_push_page("New Alarm");
    if (!content) {
        return;
    }
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    build_opts(s_opts24, 24);
    build_opts(s_opts60, 60);
    lv_obj_t *holder = plain(content);
    lv_obj_add_event_cb(holder, new_deleted_cb, LV_EVENT_DELETE, NULL);
    s_new_h = make_roller(holder, s_opts24);
    lv_obj_align(s_new_h, LV_ALIGN_TOP_LEFT, 32, 16);
    lv_obj_t *colon = lv_label_create(holder);
    lv_label_set_text(colon, ":");
    lv_obj_set_style_text_font(colon, &font_vi_28, 0);
    lv_obj_align(colon, LV_ALIGN_TOP_MID, 0, 66);
    s_new_m = make_roller(holder, s_opts60);
    lv_obj_align(s_new_m, LV_ALIGN_TOP_RIGHT, -32, 16);
    lv_roller_set_selected(s_new_h, 7, LV_ANIM_OFF);
    lv_roller_set_selected(s_new_m, 0, LV_ANIM_OFF);

    lv_obj_t *save = kit_button(holder, "Save", THEME_ORANGE);
    lv_obj_set_size(save, 160, 40);
    lv_obj_align(save, LV_ALIGN_TOP_MID, 0, 170);
    lv_obj_add_event_cb(save, new_save_cb, LV_EVENT_CLICKED, NULL);
}

static void build_alarm_tab(lv_obj_t *tab)
{
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tab, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(tab, 6, 0);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(tab, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(tab, LV_SCROLLBAR_MODE_OFF);

    s_al_list = kit_card(tab);
    lv_obj_set_width(s_al_list, 216);

    s_al_empty = lv_label_create(tab);
    lv_label_set_text(s_al_empty, "No Alarms\n\nTap " LV_SYMBOL_PLUS " to add one");
    lv_obj_set_style_text_align(s_al_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_opa(s_al_empty, LV_OPA_70, 0);
    lv_obj_set_style_pad_top(s_al_empty, 40, 0);

    lv_obj_t *hint = lv_label_create(tab);
    lv_label_set_text(hint, "Hold an alarm to delete it");
    lv_obj_set_style_text_font(hint, &font_vi_12, 0);
    lv_obj_set_style_text_opa(hint, LV_OPA_50, 0);
    lv_obj_set_style_pad_top(hint, 8, 0);

    al_rebuild();
}

static void tab_changed_cb(lv_event_t *e)
{
    (void)e;
    uint32_t t = lv_tabview_get_tab_active(s_tv);
    if (s_plus) {
        if (t == TAB_ALARM) {
            lv_obj_remove_flag(s_plus, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_plus, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (t == TAB_TIMER) {
        tm_render();
    }
}

// ---------- Tabview ----------

static void style_tab_button(lv_obj_t *btn)
{
    // Style cục bộ cho cả DEFAULT và CHECKED để thắng style CHECKED của theme mặc định.
    static const lv_state_t states[] = {LV_STATE_DEFAULT, LV_STATE_CHECKED};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        lv_style_selector_t sel = LV_PART_MAIN | states[i];
        lv_obj_set_style_radius(btn, 14, sel);
        lv_obj_set_style_border_width(btn, 0, sel);
        lv_obj_set_style_shadow_width(btn, 0, sel);
        lv_obj_set_style_outline_width(btn, 0, sel);
        lv_obj_set_style_bg_color(btn, lv_color_white(), sel);
        lv_obj_set_style_text_color(btn, lv_color_white(), sel);
        lv_obj_set_style_text_font(btn, &font_vi_12, sel);
        lv_obj_set_style_pad_hor(btn, 0, sel);   // "Báo thức" vua o
    }
    lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(btn, LV_OPA_70, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, 90, LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_set_style_text_opa(btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_CHECKED);
}

static void prep_tab_page(lv_obj_t *tab)
{
    lv_obj_set_style_pad_all(tab, 0, 0);
    lv_obj_set_style_bg_opa(tab, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(tab, LV_OBJ_FLAG_SCROLLABLE);
}


static void clock_create(lv_obj_t *content)
{
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *tv = lv_tabview_create(content);
    lv_obj_set_size(tv, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(tv, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(tv, 0, 0);
    lv_obj_set_style_pad_top(tv, 2, 0);
    lv_obj_set_style_pad_row(tv, 6, 0);
    lv_tabview_set_tab_bar_size(tv, TAB_BAR_H);

    lv_obj_t *tab_clock = lv_tabview_add_tab(tv, i18n_lang() == LANG_VI ? "Giờ" : "Clock");
    lv_obj_t *tab_sw = lv_tabview_add_tab(tv, "Stopwatch");
    lv_obj_t *tab_tm = lv_tabview_add_tab(tv, "Timer");
    lv_obj_t *tab_al = lv_tabview_add_tab(tv, "Alarm");
    s_tv = tv;
    // Thanh tab: viên kính hẹp ở giữa (segmented control)
    lv_obj_t *bar = lv_tabview_get_tab_bar(tv);
    theme_apply_glass(bar);
    lv_obj_set_style_radius(bar, 17, 0);
    lv_obj_set_style_pad_all(bar, 3, 0);
    lv_obj_set_style_pad_column(bar, 2, 0);
    lv_obj_set_width(bar, i18n_lang() == LANG_VI ? 232 : 224);
    lv_obj_set_flex_align(tv, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    uint32_t n = lv_obj_get_child_count(bar);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *b = lv_obj_get_child(bar, (int32_t)i);
        style_tab_button(b);
        if (i18n_lang() == LANG_VI) {
            lv_obj_set_flex_grow(b, i == 0 ? 1 : 2);   // "Giờ" ngắn, 3 tab còn lại dài như nhau
        } else {
            lv_obj_set_flex_grow(b, i == TAB_SW ? 3 : 2);   // "Stopwatch" dài hơn
        }
    }

    // Nội dung: trong suốt, vuốt ngang đổi tab; bỏ đàn hồi để vuốt-mép-trái (back) ở tab đầu
    // không bị cuộn "ăn" mất.
    lv_obj_t *cont = lv_tabview_get_content(tv);
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(cont, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_OFF);

    prep_tab_page(tab_clock);
    prep_tab_page(tab_sw);
    prep_tab_page(tab_tm);
    prep_tab_page(tab_al);
    build_clock_tab(tab_clock);
    build_stopwatch_tab(tab_sw);
    build_timer_tab(tab_tm);
    s_plus = kit_title_button(content, LV_SYMBOL_PLUS, THEME_ORANGE, plus_cb, NULL);
    lv_obj_add_flag(s_plus, LV_OBJ_FLAG_HIDDEN);
    build_alarm_tab(tab_al);
    lv_obj_add_event_cb(tv, tab_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    s_clock_timer = lv_timer_create(clock_timer_cb, CLOCK_POLL_MS, NULL);
}

static void clock_destroy(void)
{
    if (s_clock_timer) {
        lv_timer_delete(s_clock_timer);
        s_clock_timer = NULL;
    }
    sw_timer_set(false);   // stopwatch vẫn "chạy" theo lv_tick; chỉ dừng cập nhật label
    if (s_tm_timer) {
        lv_timer_delete(s_tm_timer);
        s_tm_timer = NULL;
    }
    s_tv = NULL;
    s_plus = NULL;
    s_tm_set = s_tm_run = s_tm_min = s_tm_sec = s_tm_lbl = NULL;
    s_tm_pause = s_tm_pause_lbl = s_tm_start = NULL;
    s_al_list = s_al_empty = NULL;
    s_new_h = s_new_m = NULL;
    s_time_lbl = NULL;
    s_date_lbl = NULL;
    s_sw_lbl = NULL;
    s_btn_start = NULL;
    s_btn_start_lbl = NULL;
    s_btn_lap = NULL;
    s_btn_lap_lbl = NULL;
    s_lap_list = NULL;
}

const app_desc_t app_clock = {
    .name = "Clock",
    .icon = LV_SYMBOL_BELL,
    .color = LV_COLOR_MAKE(0x1C, 0x1C, 0x1E),
    .create = clock_create,
    .destroy = clock_destroy,
};
