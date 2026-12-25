// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Màn khóa phong cách Nothing OS: đồng hồ Dot-Matrix 2 dòng cỡ lớn + ngày + thời tiết dot + vuốt mở khóa.
#include "ui/lockscreen.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/home.h"
#include "ui/i18n.h"
#include "ui/lockweather.h"
#include "ui/statusbar.h"
#include "ui/theme.h"
#include "sys/settings.h"
#include "sys/timesync.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define SCR_W           THEME_SCREEN_W
#define SCR_H           THEME_SCREEN_H
#define UNLOCK_DRAG_PX  (SCR_H / 4)
#define FLICK_V         4
#define ANIM_MS         240

static lv_obj_t *s_scr;
static lv_obj_t *s_content;
static lv_obj_t *s_date;
static lv_obj_t *s_hh;
static lv_obj_t *s_mm;
static lv_obj_t *s_ampm;
static lv_obj_t *s_sec_bar;
static lv_obj_t *s_hint;
static lv_timer_t *s_timer;

static lv_obj_t *s_return;
static bool s_active;
static int32_t s_press_y;
static char s_hh_cache[4];
static char s_mm_cache[4];
static char s_date_cache[48];

static void anim_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

static void refresh_clock(void)
{
    if (!s_scr) return;
    char hh[4], mm[4], d[48];
    int sec = 0;

    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        int h = tm.tm_hour;
        if (!settings_get_24h()) {
            const char *ap = (h < 12) ? "AM" : "PM";
            h %= 12;
            if (h == 0) h = 12;
            lv_label_set_text(s_ampm, ap);
            lv_obj_remove_flag(s_ampm, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_ampm, LV_OBJ_FLAG_HIDDEN);
        }
        snprintf(hh, sizeof(hh), "%02d", h);
        snprintf(mm, sizeof(mm), "%02d", tm.tm_min);
        i18n_date(d, sizeof(d), &tm, I18N_DATE_LONG);
        sec = tm.tm_sec;
    } else {
        strcpy(hh, "--");
        strcpy(mm, "--");
        strcpy(d, TR("Waiting for Wi-Fi"));
        lv_obj_add_flag(s_ampm, LV_OBJ_FLAG_HIDDEN);
    }

    if (strcmp(hh, s_hh_cache) != 0) {
        strcpy(s_hh_cache, hh);
        lv_label_set_text(s_hh, hh);
    }
    if (strcmp(mm, s_mm_cache) != 0) {
        strcpy(s_mm_cache, mm);
        lv_label_set_text(s_mm, mm);
    }
    if (strcmp(d, s_date_cache) != 0) {
        strcpy(s_date_cache, d);
        lv_label_set_text(s_date, d);
    }
    dot_bar_set(s_sec_bar, (uint8_t)((sec * 100) / 59));
    lockweather_sync();
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    refresh_clock();
}

static void finish_unlock(lv_anim_t *a)
{
    (void)a;
    s_active = false;
    lv_timer_pause(s_timer);
    lv_obj_set_style_translate_y(s_content, 0, 0);
    lv_obj_t *dst = (s_return && lv_obj_is_valid(s_return) && s_return != s_scr) ? s_return : home_screen();
    s_return = NULL;
    lv_screen_load(dst);
    statusbar_refresh();
}

static void slide_content(int32_t target, bool unlock_after)
{
    int32_t from = lv_obj_get_style_translate_y(s_content, 0);
    lv_anim_delete(s_content, anim_y_cb);
    if (from == target) {
        if (unlock_after) finish_unlock(NULL);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_content);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_values(&a, from, target);
    lv_anim_set_duration(&a, ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (unlock_after) lv_anim_set_completed_cb(&a, finish_unlock);
    lv_anim_start(&a);
}

static void drag_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        lv_anim_delete(s_content, anim_y_cb);
        s_press_y = p.y;
    } else if (code == LV_EVENT_PRESSING) {
        int32_t dy = p.y - s_press_y;
        lv_obj_set_style_translate_y(s_content, dy < 0 ? dy : 0, 0);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        int32_t dy = p.y - s_press_y;
        if (dy < -UNLOCK_DRAG_PX || v.y <= -FLICK_V) {
            slide_content(-SCR_H, true);
        } else {
            slide_content(0, false);
        }
    }
}

void lockscreen_init(void)
{
    if (s_scr) return;

    s_scr = theme_create_screen();
    lv_obj_add_flag(s_scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_scr, drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_scr, drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_scr, drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_scr, drag_cb, LV_EVENT_PRESS_LOST, NULL);

    s_content = lv_obj_create(s_scr);
    lv_obj_remove_style_all(s_content);
    lv_obj_set_size(s_content, SCR_W, SCR_H);
    lv_obj_set_pos(s_content, 0, 0);
    lv_obj_remove_flag(s_content, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    // Ngày tháng kiểu kỹ thuật phía trên
    s_date = lv_label_create(s_content);
    lv_obj_set_style_text_font(s_date, &font_vi_12, 0);
    theme_apply_muted(s_date);
    lv_obj_align(s_date, LV_ALIGN_TOP_MID, 0, 38);

    // Đồng hồ Dot-Matrix 2 tầng cực lớn (HH ở trên màu ink, MM ở dưới với sắc nét Nothing OS)
    s_hh = lv_label_create(s_content);
    lv_obj_set_style_text_font(s_hh, &font_dot_48, 0);
    theme_apply_ink(s_hh);
    lv_obj_align(s_hh, LV_ALIGN_TOP_MID, 0, 68);
    lv_label_set_text(s_hh, "--");

    s_mm = lv_label_create(s_content);
    lv_obj_set_style_text_font(s_mm, &font_dot_48, 0);
    theme_apply_accent_text(s_mm);
    lv_obj_align(s_mm, LV_ALIGN_TOP_MID, 0, 122);
    lv_label_set_text(s_mm, "--");

    s_ampm = lv_label_create(s_content);
    lv_obj_set_style_text_font(s_ampm, &font_dot_16, 0);
    theme_apply_muted(s_ampm);
    lv_obj_align(s_ampm, LV_ALIGN_TOP_RIGHT, -26, 146);
    lv_obj_add_flag(s_ampm, LV_OBJ_FLAG_HIDDEN);

    // Thanh tiến độ giây bằng 12 chấm tròn mảnh
    s_sec_bar = dot_bar_create(s_content, 12, 120, 6, true);
    lv_obj_align(s_sec_bar, LV_ALIGN_TOP_MID, 0, 182);

    // Pill thời tiết Dot-Matrix
    lockweather_attach(s_content, 206);

    // Gợi ý vuốt lên
    s_hint = lv_label_create(s_content);
    lv_obj_set_style_text_font(s_hint, &font_vi_12, 0);
    theme_apply_muted(s_hint);
    lv_label_set_text(s_hint, "▲  Swipe up");
    lv_obj_align(s_hint, LV_ALIGN_BOTTOM_MID, 0, -18);

    s_timer = lv_timer_create(tick_cb, 1000, NULL);
    lv_timer_pause(s_timer);
}

void lockscreen_show(bool animate)
{
    if (!s_scr) return;
    lv_obj_t *act = lv_screen_active();
    if (act && act != s_scr) s_return = act;
    s_active = true;
    s_hh_cache[0] = s_mm_cache[0] = s_date_cache[0] = '\0';
    refresh_clock();
    lv_timer_resume(s_timer);

    lv_anim_delete(s_content, anim_y_cb);
    lv_screen_load(s_scr);
    statusbar_refresh();

    if (animate) {
        lv_obj_set_style_translate_y(s_content, -SCR_H, 0);
        slide_content(0, false);
    } else {
        lv_obj_set_style_translate_y(s_content, 0, 0);
    }
}

bool lockscreen_is_active(void)
{
    return s_active;
}

void lockscreen_unlock_animated(void)
{
    if (!s_active) return;
    slide_content(-SCR_H, true);
}
