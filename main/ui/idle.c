// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Tự khoá / đèn nền / nút BOOT.
//
// - Một lv_timer 50 ms (chạy trong task LVGL): đọc nút BOOT có phát hiện cạnh nhấn,
//   và so lv_display_get_inactive_time() với thời gian Auto-lock trong settings.
// - Hết thời gian khi đang mở khoá → lockscreen_show(false) + đèn nền 10 % (tối).
//   Đang ở màn khoá (đã sáng) mà không chạm 10 s → tối lại.
// - Tối liên tục OFF_AFTER_MS → tắt hẳn đèn nền (0 %). Nút BOOT khi đang mở khoá → khoá + tắt hẳn
//   ngay (như nút nguồn). Chạm hoặc BOOT khi tối/tắt → sáng lại (lần chạm đó chỉ đánh thức).
// - Review Focus 5 — lần chạm đầu khi màn đang tối CHỈ đánh thức:
//   đăng ký callback LV_EVENT_PRESSED trên chính lv_indev (LVGL 9 gửi sự kiện này cho indev
//   TRƯỚC khi gửi cho object bị chạm). Nếu đang tối: bật sáng, gọi lv_indev_stop_processing()
//   (object không nhận PRESSED → không có trạng thái pressed) và lv_indev_wait_release()
//   (LVGL bỏ qua toàn bộ lần chạm này: không PRESSING/kéo/cuộn/gesture/CLICKED, chỉ gửi
//   PRESS_LOST khi nhả). Lần chạm sau mới tương tác bình thường.
#include "ui/idle.h"

#include <stdbool.h>
#include <stdint.h>
#include "board.h"
#include "sys/settings.h"
#include "ui/alerts.h"
#include "ui/app_mgr.h"
#include "ui/ctrlcenter.h"
#include "ui/lockscreen.h"

#define IDLE_POLL_MS     50
#define DIM_PCT          10
#define LOCK_DIM_MS      10000u   // màn khoá đang sáng, không chạm → tối lại
#define OFF_AFTER_MS     10000u   // tối liên tục bấy lâu → tắt hẳn đèn nền

static lv_timer_t *s_timer;
static bool s_dimmed;            // tối HOẶC tắt hẳn (chạm đầu tiên chỉ đánh thức)
static bool s_off;
static uint32_t s_dim_since;
static bool s_boot_prev;

static void wake(void)
{
    s_dimmed = false;
    s_off = false;
    board_backlight_set(settings_get_brightness());
    lv_display_trigger_activity(NULL);
}

void idle_wake(void)
{
    wake();
}

static void dim(void)
{
    s_dimmed = true;
    s_off = false;
    s_dim_since = lv_tick_get();
    board_backlight_set(DIM_PCT);
}

static void screen_off(void)
{
    s_dimmed = true;
    s_off = true;
    board_backlight_set(0);
}

static void indev_pressed_cb(lv_event_t *e)
{
    (void)e;
    if (!s_dimmed) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    wake();
    if (indev) {
        lv_indev_stop_processing(indev);   // object không nhận PRESSED của lần chạm này
        lv_indev_wait_release(indev);      // bỏ qua phần còn lại tới khi nhả tay
    }
}

idle_state_t idle_screen_state(void)
{
    return s_off ? IDLE_OFF : s_dimmed ? IDLE_DIM : IDLE_AWAKE;
}

// Nút BOOT: báo thức reo → tắt chuông; trong app → đóng app (giải phóng) về home;
// ở home → khoá + tắt màn; ở màn khoá → bật/tắt màn.
void idle_power_button(void)
{
    ctrlcenter_close(false);
    if (alerts_ringing()) {
        alerts_dismiss();
        wake();
        return;
    }
    if (lockscreen_is_active()) {
        if (s_dimmed) {
            wake();          // như nút nguồn: bật màn (vẫn ở màn khoá)
        } else {
            screen_off();    // màn khoá đang sáng → tắt hẳn
        }
        return;
    }
    if (s_dimmed) {
        wake();              // màn đang tối trong app/home: chỉ đánh thức
        return;
    }
    if (app_mgr_is_open()) {
        app_mgr_close();     // về màn hình chính, destroy app
        return;
    }
    lockscreen_show(false);
    screen_off();
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    bool pressed = board_boot_pressed();
    if (pressed && !s_boot_prev) {
        idle_power_button();
    }
    s_boot_prev = pressed;

    uint32_t inactive = lv_display_get_inactive_time(NULL);
    if (!lockscreen_is_active()) {
        uint16_t autolock_s = settings_get_autolock_s();
        if (autolock_s != 0 && !ctrlcenter_is_open() && inactive >= (uint32_t)autolock_s * 1000u) {
            lockscreen_show(false);   // màn sắp tối → không cần hiệu ứng
            dim();
        }
    } else if (!s_dimmed && inactive >= LOCK_DIM_MS) {
        dim();
    }
    if (s_dimmed && !s_off && lv_tick_elaps(s_dim_since) >= OFF_AFTER_MS) {
        screen_off();
    }
}

void idle_init(void)
{
    if (s_timer) {
        return;
    }
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER) {
            lv_indev_add_event_cb(i, indev_pressed_cb, LV_EVENT_PRESSED, NULL);
        }
    }
    s_dimmed = false;
    s_off = false;
    s_boot_prev = board_boot_pressed();
    s_timer = lv_timer_create(timer_cb, IDLE_POLL_MS, NULL);
}
