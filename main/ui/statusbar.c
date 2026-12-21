// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Thanh trạng thái trên lv_layer_top(). Tất cả đối tượng tạo MỘT lần trong statusbar_init();
// timer 1 s chỉ so sánh giá trị và đổi text/style khi khác (tránh invalidate vô ích —
// lớp top được vẽ chồng lên mọi màn nên càng ít vùng bẩn càng tốt).
#include "ui/statusbar.h"
#include "ui/font_vi.h"

#include "ui/kit.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "board.h"
#include "sys/timesync.h"
#include "sys/wifi_mgr.h"
#include "ui/lockscreen.h"
#include "ui/theme.h"

#define BAT_FRAME_W   22
#define BAT_FRAME_H   10
#define BAT_FILL_MAX  (BAT_FRAME_W - 4)

static lv_obj_t *s_bar;
static lv_obj_t *s_time;
static lv_obj_t *s_wifi_dot;      // bieu tuong Wi-Fi gop song: cham + 3 vong cung
static lv_obj_t *s_wifi_arc[3];
static lv_obj_t *s_pct;
static lv_obj_t *s_music;       // icon nhac (giua thanh)
static lv_obj_t *s_xfer;        // icon Wi-Fi Transfer chay nen (dau nhom phai)
static lv_obj_t *s_music_touch; // vung cham, tren dai Control Center
static bool s_bar_visible = true;
static lv_obj_t *s_bat_fill;
static lv_timer_t *s_timer;

// Bộ nhớ đệm giá trị đang hiển thị (-1/""= chưa có)
static char s_time_str[16];
static int s_time_hidden = -1;
static int s_bars_shown = -1;
static int s_bat_shown = -2;       // -1 = lỗi đo
static int s_bat_ema_x16 = -1;     // trung bình trượt ×16 (lọc nhiễu ADC)
static bool s_bat_low_shown;

#define WIFI_DIM  70      // vach chua dat muc song (mo)

static lv_obj_t *plain_obj(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void update_time(void)
{
    bool hide = lockscreen_is_active();   // màn khoá đã có đồng hồ lớn
    if ((int)hide != s_time_hidden) {
        s_time_hidden = hide;
        if (hide) {
            lv_obj_add_flag(s_time, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(s_time, LV_OBJ_FLAG_HIDDEN);
        }
    }

    char buf[16];
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    if (tm_now.tm_year + 1900 >= 2024 && timesync_is_valid()) {
        kit_format_time(buf, sizeof(buf), &tm_now, false);
    } else {
        strcpy(buf, "--:--");
    }
    if (strcmp(buf, s_time_str) != 0) {
        strcpy(s_time_str, buf);
        lv_label_set_text(s_time, s_time_str);
    }
}

static void update_wifi(void)
{
    int bars = wifi_mgr_signal_bars();   // 0 nếu tắt / chưa kết nối
    if (bars < 0) bars = 0;
    if (bars > 3) bars = 3;
    if (bars == s_bars_shown) {
        return;
    }
    s_bars_shown = bars;
    // Cham sang khi da ket noi; vong cung thu i sang khi song >= i+1 vach
    lv_obj_set_style_bg_opa(s_wifi_dot, bars > 0 ? LV_OPA_COVER : WIFI_DIM, 0);
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_arc_opa(s_wifi_arc[i], i < bars ? LV_OPA_COVER : WIFI_DIM, LV_PART_MAIN);
    }
}

static void update_battery(void)
{
    int pct = board_battery_percent();
    int shown;
    if (pct < 0) {
        shown = -1;
        s_bat_ema_x16 = -1;
    } else {
        if (s_bat_ema_x16 < 0) {
            s_bat_ema_x16 = pct * 16;
        } else {
            s_bat_ema_x16 += (pct * 16 - s_bat_ema_x16) / 8;   // α = 1/8
        }
        shown = (s_bat_ema_x16 + 8) / 16;
        // Trễ ±1 % để số không nhảy qua lại mỗi giây
        if (s_bat_shown >= 0 && shown != s_bat_shown && shown - s_bat_shown < 2 && s_bat_shown - shown < 2) {
            shown = s_bat_shown;
        }
    }
    if (shown == s_bat_shown) {
        return;
    }
    s_bat_shown = shown;

    if (shown < 0) {
        lv_label_set_text(s_pct, "--");
        lv_obj_set_width(s_bat_fill, 0);
        return;
    }
    lv_label_set_text_fmt(s_pct, "%d%%", shown);
    int w = (BAT_FILL_MAX * shown + 50) / 100;
    if (w < 1 && shown > 0) w = 1;
    lv_obj_set_width(s_bat_fill, w);
    bool low = shown <= 20;
    if (low != s_bat_low_shown) {
        s_bat_low_shown = low;
        lv_obj_set_style_bg_color(s_bat_fill, low ? THEME_RED : lv_color_white(), 0);
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    update_time();
    update_wifi();
    update_battery();
}

void statusbar_refresh(void)
{
    if (s_bar) {
        timer_cb(NULL);
    }
}

void statusbar_init(void)
{
    if (s_bar) {
        return;
    }
    s_bar = plain_obj(lv_layer_top());
    lv_obj_set_size(s_bar, THEME_SCREEN_W, THEME_STATUSBAR_H);
    lv_obj_set_pos(s_bar, 0, 0);
    lv_obj_set_style_text_color(s_bar, lv_color_white(), 0);
    lv_obj_set_style_text_font(s_bar, &font_vi_14, 0);

    s_time = lv_label_create(s_bar);
    lv_label_set_text(s_time, "--:--");
    strcpy(s_time_str, "--:--");
    lv_obj_align(s_time, LV_ALIGN_LEFT_MID, 14, 0);

    // Nhóm bên phải: flex hàng ngang (chỉ bố trí lại khi độ rộng text % đổi)
    lv_obj_t *right = plain_obj(s_bar);
    lv_obj_set_size(right, LV_SIZE_CONTENT, THEME_STATUSBAR_H);
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(right, 4, 0);


    s_xfer = lv_label_create(right);
    lv_label_set_text(s_xfer, LV_SYMBOL_UPLOAD);
    lv_obj_add_flag(s_xfer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(s_xfer, 0);

    // Wi-Fi gop voi do manh song: cham + 3 vong cung dong tam, vach sang/mo theo so vach song
    lv_obj_t *wf = plain_obj(right);
    lv_obj_set_size(wf, 17, 13);
    lv_obj_add_flag(wf, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    const int32_t cx = 8, cy = 12;
    s_wifi_dot = plain_obj(wf);
    lv_obj_set_size(s_wifi_dot, 3, 3);
    lv_obj_set_pos(s_wifi_dot, cx - 1, cy - 2);
    lv_obj_set_style_radius(s_wifi_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_wifi_dot, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_wifi_dot, WIFI_DIM, 0);
    static const int8_t k_r[3] = {5, 8, 11};   // ban kinh ngoai
    for (int i = 0; i < 3; i++) {
        lv_obj_t *a = lv_arc_create(wf);
        lv_obj_remove_style_all(a);
        int32_t r = k_r[i];
        lv_obj_set_size(a, 2 * r, 2 * r);
        lv_obj_set_pos(a, cx - r + 1, cy - r);
        lv_arc_set_bg_angles(a, 225, 315);
        lv_arc_set_angles(a, 225, 225);
        lv_obj_set_style_arc_width(a, 2, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
        lv_obj_set_style_arc_color(a, lv_color_white(), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(a, WIFI_DIM, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
        s_wifi_arc[i] = a;
    }

    s_pct = lv_label_create(right);
    lv_label_set_text(s_pct, "--");

    // Pin: khung 22x10 bo góc + núm 2x4 + phần đầy (anh em của khung, không lồng trong viền)
    lv_obj_t *bat = plain_obj(right);
    lv_obj_set_size(bat, BAT_FRAME_W + 3, BAT_FRAME_H);
    lv_obj_t *frame = plain_obj(bat);
    lv_obj_set_size(frame, BAT_FRAME_W, BAT_FRAME_H);
    lv_obj_set_pos(frame, 0, 0);
    lv_obj_set_style_radius(frame, 3, 0);
    lv_obj_set_style_border_color(frame, lv_color_white(), 0);
    lv_obj_set_style_border_width(frame, 1, 0);
    lv_obj_set_style_border_opa(frame, 170, 0);
    lv_obj_t *tip = plain_obj(bat);
    lv_obj_set_size(tip, 2, 4);
    lv_obj_set_pos(tip, BAT_FRAME_W + 1, (BAT_FRAME_H - 4) / 2);
    lv_obj_set_style_radius(tip, 1, 0);
    lv_obj_set_style_bg_color(tip, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(tip, 170, 0);
    s_bat_fill = plain_obj(bat);
    lv_obj_set_pos(s_bat_fill, 2, 2);
    lv_obj_set_size(s_bat_fill, 0, BAT_FRAME_H - 4);
    lv_obj_set_style_radius(s_bat_fill, 1, 0);
    lv_obj_set_style_bg_color(s_bat_fill, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_bat_fill, LV_OPA_COVER, 0);

    s_music = lv_label_create(s_bar);
    lv_label_set_text(s_music, LV_SYMBOL_AUDIO);
    lv_obj_align(s_music, LV_ALIGN_TOP_MID, 0, (THEME_STATUSBAR_H - 16) / 2);
    lv_obj_add_flag(s_music, LV_OBJ_FLAG_HIDDEN);

    timer_cb(NULL);
    s_timer = lv_timer_create(timer_cb, 1000, NULL);
}

static void music_touch_sync(void)
{
    if (!s_music_touch) {
        return;
    }
    if (s_bar_visible && s_music && !lv_obj_has_flag(s_music, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_remove_flag(s_music_touch, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_music_touch, LV_OBJ_FLAG_HIDDEN);
    }
}

void statusbar_set_music(int state, bool blink_dim)
{
    if (!s_music) {
        return;
    }
    static int s_last_state = -1, s_last_dim = -1;
    int dim = (state == 2 && blink_dim) ? 1 : 0;
    if (state == s_last_state && dim == s_last_dim) {
        return;   // khong ghi lai style: LVGL khong bo qua ghi cung gia tri
    }
    s_last_state = state;
    s_last_dim = dim;
    if (state == 0) {
        lv_obj_add_flag(s_music, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_music, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_text_opa(s_music, dim ? LV_OPA_30 : LV_OPA_COVER, 0);
    }
    music_touch_sync();
}

void statusbar_set_xfer(bool on, bool busy)
{
    if (!s_xfer) {
        return;
    }
    if (!on) {
        lv_obj_add_flag(s_xfer, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(s_xfer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(s_xfer, busy ? THEME_GREEN : lv_color_white(), 0);
}

bool statusbar_xfer_visible(void)
{
    return s_xfer && !lv_obj_has_flag(s_xfer, LV_OBJ_FLAG_HIDDEN);
}

bool statusbar_music_visible(void)
{
    return s_music && !lv_obj_has_flag(s_music, LV_OBJ_FLAG_HIDDEN);
}

void statusbar_music_touch_init(lv_event_cb_t cb)
{
    if (s_music_touch) {
        return;
    }
    s_music_touch = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_music_touch);
    lv_obj_set_size(s_music_touch, 32, 24);
    lv_obj_align(s_music_touch, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_remove_flag(s_music_touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_music_touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_music_touch, cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_music_touch, cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_music_touch, cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_music_touch, cb, LV_EVENT_PRESS_LOST, NULL);
    music_touch_sync();
}

void statusbar_set_visible(bool v)
{
    if (!s_bar) {
        return;
    }
    s_bar_visible = v;
    if (v) {
        lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
    }
    music_touch_sync();
}
