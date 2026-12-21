// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Báo thức + hẹn giờ.
// - lv_timer 250 ms: hẹn giờ (esp_timer µs, chính xác ±250 ms), snooze, và báo thức (khi đồng hồ đã
//   đồng bộ; mỗi báo thức nhớ phút đã reo để không reo lại trong cùng phút).
// - Reo: idle_wake(), lớp phủ đục trên lv_layer_top (đưa lên trên cùng), LED nháy cam 2 Hz,
//   giữ màn không tự khoá. Stop → tắt; Snooze (chỉ báo thức) → reo lại sau 5 phút.
#include "ui/alerts.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"
#include "ui/miniplayer.h"

#include <stdio.h>
#include <string.h>
#include "apps/apps.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "nvs.h"
#include "sys/timesync.h"
#include "sys/player.h"
#include "ui/ctrlcenter.h"
#include "ui/idle.h"
#include "ui/kit.h"
#include "ui/notify.h"
#include "ui/theme.h"

static const char *TAG = "alerts";

#define NVS_NS        "clock"
#define NVS_KEY       "alarms"
#define POLL_MS       250
#define SNOOZE_US     (5LL * 60 * 1000000)

static alarm_t s_alarms[ALARM_MAX];
static int s_n;
static int64_t s_last_fired[ALARM_MAX];

// Hẹn giờ: đang chạy → s_deadline_us; tạm dừng → s_left_ms
static bool s_t_run, s_t_paused;
static int64_t s_deadline_us;
static uint32_t s_left_ms;
static int64_t s_snooze_us;     // 0 = không snooze

static lv_obj_t *s_ov;
static lv_obj_t *s_ov_title;
static lv_obj_t *s_ov_time;
static lv_obj_t *s_ov_snooze;
static bool s_ringing;
static bool s_ring_is_alarm;
static bool s_led_on;
static uint8_t s_blink;

// ---------- Lưu ----------

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    uint8_t buf[1 + ALARM_MAX * 3];
    buf[0] = (uint8_t)s_n;
    for (int i = 0; i < s_n; i++) {
        buf[1 + i * 3] = s_alarms[i].hour;
        buf[2 + i * 3] = s_alarms[i].min;
        buf[3 + i * 3] = s_alarms[i].enabled;
    }
    nvs_set_blob(h, NVS_KEY, buf, 1 + s_n * 3);
    nvs_commit(h);
    nvs_close(h);
}

static void load(void)
{
    nvs_handle_t h;
    s_n = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t buf[1 + ALARM_MAX * 3];
    size_t len = sizeof(buf);
    if (nvs_get_blob(h, NVS_KEY, buf, &len) == ESP_OK && len >= 1) {
        int n = buf[0];
        if (n > ALARM_MAX || len < (size_t)(1 + n * 3)) {
            n = 0;
        }
        for (int i = 0; i < n; i++) {
            uint8_t hh = buf[1 + i * 3], mm = buf[2 + i * 3];
            if (hh > 23 || mm > 59) {
                continue;
            }
            s_alarms[s_n++] = (alarm_t){hh, mm, buf[3 + i * 3] != 0};
        }
    }
    nvs_close(h);
}

// ---------- Báo thức ----------

int alarm_count(void)
{
    return s_n;
}

alarm_t alarm_get(int i)
{
    return (i >= 0 && i < s_n) ? s_alarms[i] : (alarm_t){0};
}

bool alarm_add(uint8_t h, uint8_t m)
{
    if (s_n >= ALARM_MAX || h > 23 || m > 59) {
        return false;
    }
    s_alarms[s_n] = (alarm_t){h, m, true};
    s_last_fired[s_n] = -1;
    s_n++;
    save();
    return true;
}

void alarm_set_enabled(int i, bool on)
{
    if (i >= 0 && i < s_n) {
        s_alarms[i].enabled = on;
        save();
    }
}

void alarm_remove(int i)
{
    if (i < 0 || i >= s_n) {
        return;
    }
    memmove(&s_alarms[i], &s_alarms[i + 1], sizeof(s_alarms[0]) * (s_n - i - 1));
    memmove(&s_last_fired[i], &s_last_fired[i + 1], sizeof(s_last_fired[0]) * (s_n - i - 1));
    s_n--;
    save();
}

bool alarm_due(const alarm_t *a, const struct tm *now, int64_t last_fired_minute)
{
    if (!a->enabled || a->hour != now->tm_hour || a->min != now->tm_min) {
        return false;
    }
    struct tm t = *now;
    int64_t minute = (int64_t)mktime(&t) / 60;
    return minute != last_fired_minute;
}

// ---------- Hẹn giờ ----------

void timer_start(uint32_t ms)
{
    s_t_run = true;
    s_t_paused = false;
    s_deadline_us = esp_timer_get_time() + (int64_t)ms * 1000;
}

void timer_pause(void)
{
    if (s_t_run && !s_t_paused) {
        s_left_ms = timer_remaining_ms();
        s_t_paused = true;
    }
}

void timer_resume(void)
{
    if (s_t_run && s_t_paused) {
        s_t_paused = false;
        s_deadline_us = esp_timer_get_time() + (int64_t)s_left_ms * 1000;
    }
}

void timer_cancel(void)
{
    s_t_run = false;
    s_t_paused = false;
}

uint32_t timer_remaining_ms(void)
{
    if (!s_t_run) {
        return 0;
    }
    if (s_t_paused) {
        return s_left_ms;
    }
    int64_t left = s_deadline_us - esp_timer_get_time();
    return left > 0 ? (uint32_t)((left + 999) / 1000) : 0;
}

bool timer_running(void)
{
    return s_t_run;
}

bool timer_paused(void)
{
    return s_t_run && s_t_paused;
}

// ---------- Reo ----------

static void led_restore(void)
{
    if (torch_is_on()) {
        torch_set(true);   // áp lại màu đèn pin
    } else {
        board_rgb_set(0, 0, 0);
    }
}

void alerts_dismiss(void)
{
    if (!s_ringing) {
        return;
    }
    s_ringing = false;
    lv_obj_add_flag(s_ov, LV_OBJ_FLAG_HIDDEN);
    led_restore();
    ESP_LOGI(TAG, "dismissed");
}

bool alerts_ringing(void)
{
    return s_ringing;
}

static void stop_cb(lv_event_t *e)
{
    (void)e;
    alerts_dismiss();
}

static void snooze_cb(lv_event_t *e)
{
    (void)e;
    s_snooze_us = esp_timer_get_time() + SNOOZE_US;
    alerts_dismiss();
}

static void ring(bool is_alarm, const char *time_txt)
{
    miniplayer_close();   // catcher cua mini player se an cham vao lop phu
    s_ringing = true;
    s_ring_is_alarm = is_alarm;
    s_blink = 0;
    player_pause();   // bao thuc/hen gio reo: tam dung nhac
    lv_label_set_text(s_ov_title, is_alarm ? "Alarm" : "Timer");
    lv_label_set_text(s_ov_time, time_txt);
    if (is_alarm) {
        lv_obj_remove_flag(s_ov_snooze, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ov_snooze, LV_OBJ_FLAG_HIDDEN);
    }
    ctrlcenter_close(false);   // panel nằm trên lớp phủ sẽ che nút Stop
    lv_obj_remove_flag(s_ov, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ov);
    idle_wake();
    char msg[48];
    snprintf(msg, sizeof(msg), TR(is_alarm ? "Alarm %s" : "Timer done"), time_txt);
    notify_post(LV_SYMBOL_BELL, msg);
    lv_obj_move_foreground(s_ov);   // banner của notify_post vừa lên trên cùng
    ESP_LOGI(TAG, "%s fired", is_alarm ? "alarm" : "timer");
}

static void ring_alarm_now(void)
{
    char t[16] = "--:--";
    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        kit_format_time(t, sizeof(t), &tm, false);
    }
    ring(true, t);
}

static void poll_cb(lv_timer_t *tm)
{
    (void)tm;
    if (s_ringing) {
        // LED cam 2 Hz (đổi trạng thái mỗi 250 ms), giữ màn sáng
        s_led_on = !s_led_on;
        if (s_led_on) {
            board_rgb_set(255, 90, 0);
        } else {
            board_rgb_set(0, 0, 0);
        }
        lv_display_trigger_activity(NULL);
        return;
    }

    if (s_t_run && !s_t_paused && esp_timer_get_time() >= s_deadline_us) {
        s_t_run = false;
        ring(false, "00:00");
        return;
    }
    if (s_snooze_us && esp_timer_get_time() >= s_snooze_us) {
        s_snooze_us = 0;
        ring_alarm_now();
        return;
    }
    if (!timesync_is_valid()) {
        return;
    }
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    for (int i = 0; i < s_n; i++) {
        if (alarm_due(&s_alarms[i], &t, s_last_fired[i])) {
            struct tm c = t;
            s_last_fired[i] = (int64_t)mktime(&c) / 60;
            ring_alarm_now();
            return;
        }
    }
}

static void build_overlay(void)
{
    s_ov = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_ov);
    lv_obj_set_size(s_ov, THEME_SCREEN_W, THEME_SCREEN_H);
    lv_obj_remove_flag(s_ov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ov, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(s_ov, lv_color_white(), 0);
    theme_add_wallpaper(s_ov);
    lv_obj_t *tint = lv_obj_create(s_ov);
    lv_obj_remove_style_all(tint);
    lv_obj_set_size(tint, THEME_SCREEN_W, THEME_SCREEN_H);
    lv_obj_set_style_bg_color(tint, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(tint, 150, 0);
    lv_obj_remove_flag(tint, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *bell = lv_label_create(s_ov);
    lv_label_set_text(bell, LV_SYMBOL_BELL);
    lv_obj_set_style_text_font(bell, &font_vi_28, 0);
    lv_obj_set_style_text_color(bell, THEME_ORANGE, 0);
    lv_obj_align(bell, LV_ALIGN_TOP_MID, 0, 50);

    s_ov_title = lv_label_create(s_ov);
    lv_obj_set_style_text_font(s_ov_title, &font_vi_20, 0);
    lv_obj_align(s_ov_title, LV_ALIGN_TOP_MID, 0, 92);

    s_ov_time = lv_label_create(s_ov);
    lv_obj_set_style_text_font(s_ov_time, &lv_font_montserrat_48, 0);
    lv_obj_align(s_ov_time, LV_ALIGN_TOP_MID, 0, 122);

    lv_obj_t *stop = kit_button(s_ov, "Stop", THEME_ORANGE);
    lv_obj_set_size(stop, 180, 44);
    lv_obj_align(stop, LV_ALIGN_BOTTOM_MID, 0, -76);
    lv_obj_add_event_cb(stop, stop_cb, LV_EVENT_CLICKED, NULL);

    s_ov_snooze = kit_button(s_ov, "Snooze 5 min", lv_color_black());
    lv_obj_set_size(s_ov_snooze, 180, 40);
    lv_obj_align(s_ov_snooze, LV_ALIGN_BOTTOM_MID, 0, -26);
    lv_obj_add_event_cb(s_ov_snooze, snooze_cb, LV_EVENT_CLICKED, NULL);
}

void alerts_init(void)
{
    if (s_ov) {
        return;
    }
    load();
    for (int i = 0; i < ALARM_MAX; i++) {
        s_last_fired[i] = -1;
    }
    build_overlay();
    lv_timer_create(poll_cb, POLL_MS, NULL);
}
