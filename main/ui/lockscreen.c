// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Màn khoá.
// Hình nền đứng yên; chỉ khối nội dung (ngày, giờ, gợi ý, thanh chỉ báo) dịch theo ngón tay
// bằng translate_y. Vì màn chính dùng CÙNG hình nền, khi khối nội dung bay lên hết rồi
// nạp màn chính (không animation), mắt thấy như kính vuốt lên lộ màn hình chính; màn chính
// tự chạy hiệu ứng icon "nổi lên" (home.c). Chi phí mỗi khung chỉ là blit hình nền + vài label.
#include "ui/lockscreen.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include "sys/settings.h"
#include "ui/kit.h"

#include <string.h>
#include <time.h>
#include "sys/timesync.h"
#include "ui/home.h"
#include "ui/lockviz.h"
#include "ui/lockweather.h"
#include "ui/statusbar.h"
#include "ui/theme.h"

#define LOCK_H              THEME_SCREEN_H
#define UNLOCK_THRESHOLD    (LOCK_H / 4)     // kéo quá 1/4 chiều cao → mở
#define FLICK_MIN_DIST      20               // hoặc vuốt nhanh lên tối thiểu 20 px
#define FLICK_MIN_SPEED     4                // px / chu kỳ đọc indev
#define UNLOCK_ANIM_MS      260
#define SPRING_BACK_MS      220
#define LOCK_ANIM_MS        300

static lv_obj_t *s_scr;
static lv_obj_t *s_content;
static lv_obj_t *s_time;
static lv_obj_t *s_date;
static lv_timer_t *s_timer;

static bool s_active;
static bool s_unlocking;
static lv_obj_t *s_return;          // màn trước khi khoá (app đang mở); NULL → màn chính
static int32_t s_press_y;
static int32_t s_press_offset;
static bool s_dragging;

static char s_time_str[16];
static char s_date_str[24];

static void anim_translate_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

static void update_clock(void)
{
    char tbuf[16];
    char dbuf[24];
    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm_now;
        localtime_r(&now, &tm_now);
        // Giờ lớn không kèm AM/PM (font 48 không đủ chỗ) → AM/PM đi cùng dòng ngày khi 12h
        kit_format_time(tbuf, sizeof(tbuf), &tm_now, false);
        char *sp = strchr(tbuf, ' ');
        if (sp) {
            *sp = '\0';
        }
        size_t dl = i18n_date(dbuf, sizeof(dbuf), &tm_now, I18N_DATE_SHORT);
        if (!settings_get_24h() && dl < sizeof(dbuf) - 4) {
            strcat(dbuf, TR(tm_now.tm_hour < 12 ? "  AM" : "  PM"));
        }
    } else {
        strcpy(tbuf, "--:--");
        strcpy(dbuf, "Not synced");
    }
    if (strcmp(tbuf, s_time_str) != 0) {
        strcpy(s_time_str, tbuf);
        lv_label_set_text(s_time, s_time_str);
    }
    if (strcmp(dbuf, s_date_str) != 0) {
        strcpy(s_date_str, dbuf);
        lv_label_set_text(s_date, s_date_str);
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (s_active) {
        update_clock();
        lockviz_sync(true);
        lockweather_sync();
    }
}

static void on_return_deleted(lv_event_t *e)
{
    (void)e;
    s_return = NULL;   // app bị đóng trong lúc khoá → mở khoá về màn chính
}

static void release_return(void)
{
    if (s_return) {
        lv_obj_remove_event_cb(s_return, on_return_deleted);
        s_return = NULL;
    }
}

static void finish_unlock(lv_anim_t *a)
{
    (void)a;
    if (!s_unlocking) {
        return;
    }
    s_unlocking = false;
    lv_obj_t *target = s_return ? s_return : home_screen();
    release_return();
    // s_active vẫn true trong lúc nạp → home biết là đang mở khoá (chạy hiệu ứng nổi icon)
    lv_screen_load(target);
    s_active = false;
    lockviz_sync(false);
    lv_timer_pause(s_timer);
    lv_obj_set_style_translate_y(s_content, 0, 0);   // màn khoá đã ẩn → không tốn vẽ
    statusbar_refresh();
}

static void animate_content_to(int32_t target, uint32_t ms, lv_anim_completed_cb_t done)
{
    int32_t from = lv_obj_get_style_translate_y(s_content, 0);
    lv_anim_delete(s_content, anim_translate_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_content);
    lv_anim_set_exec_cb(&a, anim_translate_y_cb);
    lv_anim_set_values(&a, from, target);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (done) {
        lv_anim_set_completed_cb(&a, done);
    }
    lv_anim_start(&a);
}

static void start_unlock(void)
{
    if (s_unlocking) {
        return;   // không nạp hai lần
    }
    s_unlocking = true;
    // Thời lượng tỉ lệ với quãng còn lại (tối thiểu 120 ms) để tốc độ liền mạch với ngón tay
    int32_t from = lv_obj_get_style_translate_y(s_content, 0);
    int32_t remain = LOCK_H + from;   // from ≤ 0
    uint32_t ms = (uint32_t)(UNLOCK_ANIM_MS * remain / LOCK_H);
    if (ms < 120) ms = 120;
    animate_content_to(-LOCK_H, ms, finish_unlock);
}

static void screen_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev || !s_active || s_unlocking) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        lv_anim_delete(s_content, anim_translate_y_cb);   // bắt lại khi đang trượt về
        s_press_y = p.y;
        s_press_offset = lv_obj_get_style_translate_y(s_content, 0);
        s_dragging = true;
    } else if (code == LV_EVENT_PRESSING) {
        if (!s_dragging) {
            return;
        }
        int32_t off = s_press_offset + (p.y - s_press_y);
        if (off > 0) off = 0;
        if (off < -LOCK_H) off = -LOCK_H;
        if (off != lv_obj_get_style_translate_y(s_content, 0)) {
            lv_obj_set_style_translate_y(s_content, off, 0);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!s_dragging) {
            return;
        }
        s_dragging = false;
        int32_t off = lv_obj_get_style_translate_y(s_content, 0);
        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        if (-off > UNLOCK_THRESHOLD || (-off > FLICK_MIN_DIST && v.y <= -FLICK_MIN_SPEED)) {
            start_unlock();
        } else if (off != 0) {
            animate_content_to(0, SPRING_BACK_MS, NULL);
        }
    }
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    return l;
}

void lockscreen_init(void)
{
    if (s_scr) {
        return;
    }
    s_scr = theme_create_screen();
    lv_obj_add_event_cb(s_scr, screen_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_scr, screen_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_scr, screen_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_scr, screen_event_cb, LV_EVENT_PRESS_LOST, NULL);

    // Khối nội dung trong suốt, không clickable → mọi chạm rơi xuống screen
    s_content = lv_obj_create(s_scr);
    lv_obj_remove_style_all(s_content);
    lv_obj_set_size(s_content, THEME_SCREEN_W, THEME_SCREEN_H);
    lv_obj_set_pos(s_content, 0, 0);
    lv_obj_remove_flag(s_content, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_date = make_label(s_content, &font_vi_20);
    lv_obj_set_style_text_opa(s_date, 230, 0);
    lv_obj_align(s_date, LV_ALIGN_TOP_MID, 0, 40);

    s_time = make_label(s_content, &lv_font_montserrat_48);
    lv_obj_align(s_time, LV_ALIGN_TOP_MID, 0, 64);

    lv_obj_t *hint = make_label(s_content, &font_vi_14);
    lv_label_set_text(hint, "Swipe up to unlock");
    lv_obj_set_style_text_opa(hint, 190, 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -26);

    lv_obj_t *bar = lv_obj_create(s_content);
    lv_obj_remove_style_all(bar);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(bar, 100, 5);
    lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(bar, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -9);

    lockweather_attach(s_content, 120);
    lockviz_attach(s_content);

    s_time_str[0] = '\0';
    s_date_str[0] = '\0';
    update_clock();

    s_timer = lv_timer_create(timer_cb, 1000, NULL);
    lv_timer_pause(s_timer);
}

void lockscreen_show(bool animate)
{
    if (!s_scr) {
        return;
    }
    if (s_active) {
        // Đã khoá (có thể đang kéo/đang chạy hiệu ứng mở) → huỷ mở, đưa nội dung về chỗ
        lv_anim_delete(s_content, anim_translate_y_cb);
        s_unlocking = false;
        s_dragging = false;
        lv_obj_set_style_translate_y(s_content, 0, 0);
        if (lv_screen_active() != s_scr) {
            lv_screen_load(s_scr);
        }
        return;
    }

    s_active = true;
    s_unlocking = false;
    s_dragging = false;

    lv_obj_t *cur = lv_screen_active();
    release_return();
    if (cur && cur != s_scr && cur != home_screen()) {
        s_return = cur;   // app đang mở: mở khoá sẽ quay lại app
        lv_obj_add_event_cb(s_return, on_return_deleted, LV_EVENT_DELETE, NULL);
    }

    lv_anim_delete(s_content, anim_translate_y_cb);
    lv_obj_set_style_translate_y(s_content, 0, 0);
    update_clock();
    lv_timer_resume(s_timer);
    lockviz_sync(true);
    lockweather_sync();

    if (animate) {
        // Màn khoá trượt xuống từ phía trên, phủ lên màn hiện tại (giữ màn cũ, không xoá)
        lv_screen_load_anim(s_scr, LV_SCR_LOAD_ANIM_OVER_BOTTOM, LOCK_ANIM_MS, 0, false);
    } else {
        lv_screen_load(s_scr);
    }
    statusbar_refresh();
}

void lockscreen_unlock_animated(void)
{
    if (s_active && !s_unlocking) {
        s_dragging = false;
        start_unlock();
    }
}

bool lockscreen_is_active(void)
{
    return s_active;
}
