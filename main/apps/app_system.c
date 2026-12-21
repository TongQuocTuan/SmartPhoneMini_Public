// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// System: hiệu năng + bộ nhớ + thiết bị, cập nhật mỗi 1 s bằng lv_timer (xoá trong destroy).
//
// FPS: LVGL 9.2 KHÔNG có API công khai đọc số liệu sysmon/perf (lv_sysmon.h chỉ có
// lv_sysmon_create / show/hide_performance để hiện nhãn overlay; dữ liệu perf nằm trong struct
// riêng tư và chỉ có khi LV_USE_PERF_MONITOR=y). Vì vậy app tự đếm: callback
// LV_EVENT_RENDER_READY trên display (LVGL phát mỗi lần thực sự vẽ một khung — lv_refr.c chỉ gửi
// khi có vùng invalid, không như REFR_READY phát mỗi chu kỳ timer kể cả khi không vẽ gì).
// FPS = số khung đã vẽ / giây; màn đứng yên → số nhỏ (bình thường). Bật "Animate" để có hoạt
// ảnh liên tục và xem tốc độ khung tối đa. Callback chạy trong task LVGL (biến đếm không cần khoá),
// được gỡ trong destroy() bằng lv_display_remove_event_cb_with_user_data (có từ 9.0 tới 9.4).
// CPU: 100 - lv_timer_get_idle() = tải của task LVGL (không phải tải toàn chip).
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "board.h"
#include "sys/wifi_mgr.h"
#include "ui/theme.h"
#include "ui/kit.h"
#include "ui/screenshot.h"

#define POLL_MS     1000
#define ROW_H       30

static struct {
    lv_obj_t *content;
    lv_obj_t *fps;
    lv_obj_t *cpu;
    lv_obj_t *spinner_slot;
    lv_obj_t *spinner;
    lv_obj_t *ram_val;
    lv_obj_t *ram_bar;
    lv_obj_t *ram_min;
    lv_obj_t *psram_val;
    lv_obj_t *psram_bar;
    lv_obj_t *battery;
    lv_obj_t *uptime;
    lv_obj_t *rssi;
    lv_timer_t *timer;
    lv_display_t *disp;
    lv_obj_t *shot_btn;             // "Screenshot in 3 s"
    lv_timer_t *shot_timer;         // cap nhat dem nguoc (200 ms)
} s_ui;

static uint32_t s_frames;           // khung đã vẽ từ lần đọc trước (chỉ dùng trong task LVGL)
static uint32_t s_last_tick;

// ---------- Tiện ích ----------

static void set_text_if_changed(lv_obj_t *lbl, const char *txt)
{
    if (lbl && strcmp(lv_label_get_text(lbl), txt) != 0) {
        lv_label_set_text(lbl, txt);
    }
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_opa_t opa, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    if (opa != LV_OPA_COVER) {
        lv_obj_set_style_text_opa(l, opa, 0);
    }
    return l;
}

static lv_obj_t *make_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *make_card(lv_obj_t *parent, const char *title)
{
    lv_obj_t *c = make_box(parent);
    theme_apply_glass(c);
    lv_obj_set_style_radius(c, 18, 0);
    lv_obj_set_style_pad_hor(c, 12, 0);
    lv_obj_set_style_pad_ver(c, 10, 0);
    lv_obj_set_style_pad_row(c, 4, 0);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    make_label(c, &font_vi_14, LV_OPA_60, title);
    return c;
}

// Hàng "Khoá ........ Giá trị"
static lv_obj_t *make_kv(lv_obj_t *card, const char *key)
{
    lv_obj_t *row = make_box(card);
    lv_obj_set_size(row, LV_PCT(100), ROW_H);
    make_label(row, &font_vi_14, LV_OPA_COVER, key);
    lv_obj_t *l = make_label(row, &font_vi_14, LV_OPA_COVER, "");
    lv_obj_align(lv_obj_get_child(row, 0), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(l, LV_ALIGN_RIGHT_MID, 0, 0);
    return l;
}

static lv_obj_t *make_bar(lv_obj_t *card, lv_color_t color)
{
    lv_obj_t *bar = lv_bar_create(card);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), 8);
    lv_obj_set_style_radius(bar, 4, 0);
    lv_obj_set_style_bg_color(bar, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_20, 0);
    lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, color, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_bar_set_range(bar, 0, 100);
    return bar;
}

// Ô số lớn (FPS / CPU)
static lv_obj_t *make_metric(lv_obj_t *parent, const char *caption)
{
    lv_obj_t *cell = make_box(parent);
    lv_obj_set_flex_grow(cell, 1);
    lv_obj_set_height(cell, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *v = make_label(cell, &font_vi_28, LV_OPA_COVER, "--");
    make_label(cell, &font_vi_14, LV_OPA_60, caption);
    return v;
}

// ---------- Cập nhật ----------

static void render_ready_cb(lv_event_t *e)
{
    (void)e;
    s_frames++;
}

static unsigned pct_used(size_t free_b, size_t total)
{
    if (total == 0) {
        return 0;
    }
    return (unsigned)(((total - free_b) * 100u) / total);
}

static void update(void)
{
    char buf[48];

    // FPS / CPU
    uint32_t el = lv_tick_elaps(s_last_tick);
    if (el >= 500) {
        uint32_t fps = (s_frames * 1000u + el / 2) / el;
        s_frames = 0;
        s_last_tick = lv_tick_get();
        snprintf(buf, sizeof(buf), "%u", (unsigned)fps);
        set_text_if_changed(s_ui.fps, buf);
    }
    uint32_t idle = lv_timer_get_idle();
    snprintf(buf, sizeof(buf), "%u%%", (unsigned)(idle > 100 ? 0 : 100 - idle));
    set_text_if_changed(s_ui.cpu, buf);

    // RAM nội
    size_t ifree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t itotal = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    size_t imin = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    snprintf(buf, sizeof(buf), TR("%u / %u KB free"), (unsigned)(ifree / 1024), (unsigned)(itotal / 1024));
    set_text_if_changed(s_ui.ram_val, buf);
    snprintf(buf, sizeof(buf), TR("Min free %u KB"), (unsigned)(imin / 1024));
    set_text_if_changed(s_ui.ram_min, buf);
    lv_bar_set_value(s_ui.ram_bar, (int32_t)pct_used(ifree, itotal), LV_ANIM_OFF);

    // PSRAM
    size_t pfree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t ptotal = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    if (ptotal > 0) {
        snprintf(buf, sizeof(buf), TR("%u / %u KB free"), (unsigned)(pfree / 1024), (unsigned)(ptotal / 1024));
    } else {
        snprintf(buf, sizeof(buf), "Not available");
    }
    set_text_if_changed(s_ui.psram_val, buf);
    lv_bar_set_value(s_ui.psram_bar, (int32_t)pct_used(pfree, ptotal), LV_ANIM_OFF);

    // Pin
    int mv = board_battery_mv();
    int pct = board_battery_percent();
    if (mv < 0) {
        snprintf(buf, sizeof(buf), "--");
    } else if (pct < 0) {
        snprintf(buf, sizeof(buf), "%d mV", mv);
    } else {
        snprintf(buf, sizeof(buf), "%d mV  %d%%", mv, pct);
    }
    set_text_if_changed(s_ui.battery, buf);

    // Uptime
    uint64_t s = (uint64_t)(esp_timer_get_time() / 1000000);
    snprintf(buf, sizeof(buf), "%02u:%02u:%02u",
             (unsigned)(s / 3600u), (unsigned)((s / 60u) % 60u), (unsigned)(s % 60u));
    set_text_if_changed(s_ui.uptime, buf);

    // Wi-Fi
    if (wifi_mgr_get_state() == WIFI_MGR_CONNECTED) {
        snprintf(buf, sizeof(buf), "%d dBm", (int)wifi_mgr_get_rssi());
    } else {
        snprintf(buf, sizeof(buf), "Not connected");
    }
    set_text_if_changed(s_ui.rssi, buf);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    update();
}

static void animate_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (on && !s_ui.spinner) {
        s_ui.spinner = lv_spinner_create(s_ui.spinner_slot);
        lv_spinner_set_anim_params(s_ui.spinner, 1000, 270);
        lv_obj_set_size(s_ui.spinner, 28, 28);
        lv_obj_set_style_arc_width(s_ui.spinner, 4, 0);
        lv_obj_set_style_arc_width(s_ui.spinner, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(s_ui.spinner, lv_color_white(), 0);
        lv_obj_set_style_arc_opa(s_ui.spinner, LV_OPA_20, 0);
        lv_obj_set_style_arc_color(s_ui.spinner, THEME_GREEN, LV_PART_INDICATOR);
        lv_obj_center(s_ui.spinner);
    } else if (!on && s_ui.spinner) {
        lv_obj_delete(s_ui.spinner);
        s_ui.spinner = NULL;
    }
}

static void content_deleted_cb(lv_event_t *e)
{
    if (s_ui.content == lv_event_get_target(e)) {
        // Chỉ xảy ra nếu destroy() chưa chạy (không bình thường): dọn như destroy
        if (s_ui.timer) {
            lv_timer_delete(s_ui.timer);
        }
        if (s_ui.disp) {
            lv_display_remove_event_cb_with_user_data(s_ui.disp, render_ready_cb, NULL);
        }
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

// ---------- Chụp màn hình (hẹn 3 s để chuyển sang màn muốn chụp) ----------

static void shot_label_update(void)
{
    if (!s_ui.shot_btn) {
        return;
    }
    lv_obj_t *l = lv_obj_get_child(s_ui.shot_btn, 0);
    uint32_t ms = screenshot_pending_ms();
    if (ms) {
        lv_label_set_text_fmt(l, LV_SYMBOL_IMAGE " Taking in %u s...", (unsigned)((ms + 999) / 1000));
    } else if (screenshot_busy()) {
        lv_label_set_text(l, LV_SYMBOL_IMAGE " Saving...");
    } else {
        lv_label_set_text(l, LV_SYMBOL_IMAGE " Screenshot in 3 s");
    }
}

static void shot_tick(lv_timer_t *t)
{
    (void)t;
    shot_label_update();
}

static void shot_cb(lv_event_t *e)
{
    (void)e;
    if (screenshot_pending_ms()) {
        screenshot_cancel();        // bấm lại khi đang đếm = huỷ
    } else {
        screenshot_schedule(3000);
    }
    shot_label_update();
}

// ---------- Dựng UI ----------

static void system_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_add_event_cb(content, content_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(content, 8, 0);
    lv_obj_set_style_pad_top(content, 4, 0);
    lv_obj_set_style_pad_bottom(content, 12, 0);
    lv_obj_set_style_pad_row(content, 8, 0);

    // Hiệu năng
    lv_obj_t *perf = make_card(content, "PERFORMANCE");
    lv_obj_t *metrics = make_box(perf);
    lv_obj_set_size(metrics, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(metrics, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(metrics, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_ui.fps = make_metric(metrics, "FPS");
    s_ui.cpu = make_metric(metrics, "LVGL CPU");
    s_ui.spinner_slot = make_box(metrics);
    lv_obj_set_size(s_ui.spinner_slot, 32, 32);

    lv_obj_t *arow = make_box(perf);
    lv_obj_set_size(arow, LV_PCT(100), ROW_H + 4);
    lv_obj_t *al = make_label(arow, &font_vi_14, LV_OPA_COVER, "Animate (max FPS test)");
    lv_obj_align(al, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *sw = lv_switch_create(arow);
    lv_obj_set_size(sw, 44, 24);
    lv_obj_set_style_bg_color(sw, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(sw, LV_OPA_30, 0);
    lv_obj_set_style_bg_color(sw, THEME_GREEN, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(sw, animate_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // Bộ nhớ
    lv_obj_t *mem = make_card(content, "MEMORY");
    s_ui.ram_val = make_kv(mem, "RAM");
    s_ui.ram_bar = make_bar(mem, THEME_ACCENT);
    s_ui.ram_min = make_label(mem, &font_vi_14, LV_OPA_60, "");
    s_ui.psram_val = make_kv(mem, "PSRAM");
    s_ui.psram_bar = make_bar(mem, THEME_ORANGE);

    // Thiết bị
    lv_obj_t *dev = make_card(content, "DEVICE");
    s_ui.battery = make_kv(dev, "Battery");
    s_ui.uptime = make_kv(dev, "Uptime");
    s_ui.rssi = make_kv(dev, "Wi-Fi signal");

    // Chụp màn hình: hẹn giờ toàn cục (không gắn với app) -> rời app sang màn khác trong 3 s
    lv_obj_t *shot = make_card(content, "SCREENSHOT");
    s_ui.shot_btn = kit_button(shot, LV_SYMBOL_IMAGE " Screenshot in 3 s", THEME_ACCENT);
    lv_obj_set_width(s_ui.shot_btn, LV_PCT(100));
    lv_obj_add_event_cb(s_ui.shot_btn, shot_cb, LV_EVENT_CLICKED, NULL);
    make_label(shot, &font_vi_12, LV_OPA_60, "Saved to SD card /Screenshots");
    shot_label_update();
    s_ui.shot_timer = lv_timer_create(shot_tick, 200, NULL);

    // Đếm khung đã vẽ
    s_ui.disp = board_display();
    if (!s_ui.disp) {
        s_ui.disp = lv_display_get_default();
    }
    s_frames = 0;
    s_last_tick = lv_tick_get();
    if (s_ui.disp) {
        lv_display_add_event_cb(s_ui.disp, render_ready_cb, LV_EVENT_RENDER_READY, NULL);
    }

    update();
    s_ui.timer = lv_timer_create(timer_cb, POLL_MS, NULL);
}

static void system_destroy(void)
{
    if (s_ui.timer) {
        lv_timer_delete(s_ui.timer);
    }
    if (s_ui.disp) {
        lv_display_remove_event_cb_with_user_data(s_ui.disp, render_ready_cb, NULL);
    }
    if (s_ui.shot_timer) {
        lv_timer_delete(s_ui.shot_timer);   // hẹn chụp vẫn chạy tiếp (toàn cục)
    }
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_system = {
    .name = "System",
    .icon = LV_SYMBOL_DRIVE,
    .color = LV_COLOR_MAKE(0x30, 0xD1, 0x58),
    .create = system_create,
    .destroy = system_destroy,
};
