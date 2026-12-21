// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Calendar: lịch tháng (lv_calendar) trong thẻ kính.
// - Tháng mở đầu: tháng hiện tại nếu timesync_is_valid(), không thì 01/2026 (không đánh dấu hôm nay).
// - Header tự dựng (kính): nút ‹ / › đổi tháng, giữa là "December 2026"; chạm tên tháng → về
//   tháng hiện tại. Không dùng lv_calendar_header_arrow (9.2: lv_calendar_header_arrow_create,
//   9.3+: lv_calendar_add_header_arrow) để giữ phong cách kính và tránh khác biệt API.
// - Ngày hôm nay: nút ma trận có ctrl LV_BUTTONMATRIX_CTRL_CUSTOM_1 (lv_calendar đặt) → ta bật
//   thêm ctrl CHECKED cho nút đó; style LV_PART_ITEMS | LV_STATE_CHECKED = hình tròn THEME_ACCENT.
//   (Không thể tô bằng sự kiện draw-task vì ô trong suốt không sinh fill task.)
// - Không timer, không tài nguyên ngoài LVGL. Con trỏ tĩnh xoá trong destroy(); handler
//   LV_EVENT_DELETE chỉ xoá khi đúng object (mở lại app trong lúc hiệu ứng đóng).
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include "sys/timesync.h"
#include "ui/theme.h"

// LVGL 9.3 đổi tên lv_calendar_set_showed_date → lv_calendar_set_month_shown
#if (LVGL_VERSION_MAJOR > 9) || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
#define CAL_SET_SHOWN(obj, y, m)  lv_calendar_set_month_shown((obj), (y), (m))
#else
#define CAL_SET_SHOWN(obj, y, m)  lv_calendar_set_showed_date((obj), (y), (m))
#endif

#define FALLBACK_YEAR   2026
#define FALLBACK_MONTH  1
#define HDR_H           44
#define NAV_BTN         34
#define GAP             8

static struct {
    lv_obj_t *content;
    lv_obj_t *cal;
    lv_obj_t *title;
} s_ui;

static int s_today_y, s_today_m, s_today_d;     // 0 nếu chưa đồng bộ giờ

static const char *const k_months[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December",
};

// Đánh dấu ô hôm nay bằng ctrl CHECKED (gọi sau mỗi lần đổi tháng / đặt ngày hôm nay)
static void mark_today(void)
{
    lv_obj_t *btnm = lv_calendar_get_btnmatrix(s_ui.cal);
    lv_buttonmatrix_clear_button_ctrl_all(btnm, LV_BUTTONMATRIX_CTRL_CHECKED);
    if (s_today_y == 0) {
        return;
    }
    for (uint32_t i = 7; i < 7 + 42; i++) {       // 7 ô tên thứ + 6 tuần x 7 ngày
        if (lv_buttonmatrix_has_button_ctrl(btnm, i, LV_BUTTONMATRIX_CTRL_CUSTOM_1)) {
            lv_buttonmatrix_set_button_ctrl(btnm, i, LV_BUTTONMATRIX_CTRL_CHECKED);
            break;
        }
    }
}

static void show_month(int y, int m)
{
    while (m < 1) {
        m += 12;
        y--;
    }
    while (m > 12) {
        m -= 12;
        y++;
    }
    CAL_SET_SHOWN(s_ui.cal, (uint32_t)y, (uint32_t)m);
    lv_label_set_text_fmt(s_ui.title, "%s %d", TR(k_months[m - 1]), y);
    mark_today();
}

static void shift_month(int delta)
{
    if (!s_ui.cal) {
        return;
    }
    const lv_calendar_date_t *d = lv_calendar_get_showed_date(s_ui.cal);
    show_month((int)d->year, (int)d->month + delta);
}

static void prev_cb(lv_event_t *e)  { (void)e; shift_month(-1); }
static void next_cb(lv_event_t *e)  { (void)e; shift_month(1); }

static void title_cb(lv_event_t *e)
{
    (void)e;
    if (s_ui.cal) {
        show_month(s_today_y ? s_today_y : FALLBACK_YEAR, s_today_y ? s_today_m : FALLBACK_MONTH);
    }
}

static void content_deleted_cb(lv_event_t *e)
{
    if (s_ui.content == lv_event_get_target(e)) {
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

static lv_obj_t *make_nav_button(lv_obj_t *parent, const char *sym, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    theme_apply_glass_button(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(b, NAV_BTN, NAV_BTN);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    return b;
}

// Hàng tên thứ (nút 0..6) bị lv_calendar đặt DISABLED → mờ như ngày tháng khác; nâng lên 70 %.
static void names_draw_cb(lv_event_t *e)
{
    lv_draw_task_t *t = lv_event_get_draw_task(e);
    lv_draw_label_dsc_t *ld = lv_draw_task_get_label_dsc(t);
    if (ld && ld->base.part == LV_PART_ITEMS && ld->base.id1 < 7) {
        ld->opa = LV_OPA_70;
    }
}

static void style_calendar(lv_obj_t *cal)
{
    // Thân lịch: kính (style theme mặc định bị đè bởi style kính thêm sau + style cục bộ)
    theme_apply_glass(cal);
    lv_obj_set_style_radius(cal, 18, 0);
    lv_obj_set_style_pad_all(cal, 6, 0);
    lv_obj_set_style_text_color(cal, lv_color_white(), 0);

    lv_obj_t *btnm = lv_calendar_get_btnmatrix(cal);
    lv_obj_set_style_bg_opa(btnm, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(btnm, 0, 0);
    lv_obj_set_style_pad_all(btnm, 0, 0);
    lv_obj_set_style_pad_row(btnm, 2, 0);
    lv_obj_set_style_pad_column(btnm, 2, 0);
    lv_obj_set_style_text_font(btnm, &font_vi_14, 0);

    // Ô ngày: trong suốt, chữ trắng, bo tròn
    static const lv_state_t states[] = {LV_STATE_DEFAULT, LV_STATE_PRESSED, LV_STATE_CHECKED, LV_STATE_DISABLED};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        lv_style_selector_t sel = LV_PART_ITEMS | states[i];
        lv_obj_set_style_radius(btnm, LV_RADIUS_CIRCLE, sel);
        lv_obj_set_style_border_width(btnm, 0, sel);
        lv_obj_set_style_shadow_width(btnm, 0, sel);
        lv_obj_set_style_outline_width(btnm, 0, sel);
        lv_obj_set_style_text_color(btnm, lv_color_white(), sel);
    }
    lv_obj_set_style_bg_opa(btnm, LV_OPA_TRANSP, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(btnm, lv_color_white(), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btnm, LV_OPA_30, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(btnm, THEME_ACCENT, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(btnm, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(btnm, LV_OPA_TRANSP, LV_PART_ITEMS | LV_STATE_DISABLED);
    lv_obj_set_style_text_opa(btnm, LV_OPA_30, LV_PART_ITEMS | LV_STATE_DISABLED);   // ngày tháng khác
    // lv_calendar đã bật LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS cho ma trận
    lv_obj_add_event_cb(btnm, names_draw_cb, LV_EVENT_DRAW_TASK_ADDED, NULL);
}

static void calendar_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_add_event_cb(content, content_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(content);
    int32_t h = lv_obj_get_content_height(content);

    s_today_y = s_today_m = s_today_d = 0;
    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm_now;
        localtime_r(&now, &tm_now);
        s_today_y = tm_now.tm_year + 1900;
        s_today_m = tm_now.tm_mon + 1;
        s_today_d = tm_now.tm_mday;
    }

    // Header kính: ‹  December 2026  ›
    lv_obj_t *hdr = lv_obj_create(content);
    lv_obj_remove_style_all(hdr);
    theme_apply_glass(hdr);
    lv_obj_set_style_radius(hdr, 18, 0);
    lv_obj_set_size(hdr, THEME_SCREEN_W - 2 * GAP, HDR_H);
    lv_obj_set_pos(hdr, GAP, 2);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *prev = make_nav_button(hdr, LV_SYMBOL_LEFT, prev_cb);
    lv_obj_align(prev, LV_ALIGN_LEFT_MID, (HDR_H - NAV_BTN) / 2, 0);
    lv_obj_t *next = make_nav_button(hdr, LV_SYMBOL_RIGHT, next_cb);
    lv_obj_align(next, LV_ALIGN_RIGHT_MID, -(HDR_H - NAV_BTN) / 2, 0);

    s_ui.title = lv_label_create(hdr);
    lv_label_set_text(s_ui.title, "");
    lv_obj_set_style_text_font(s_ui.title, &font_vi_20, 0);
    lv_obj_set_style_text_color(s_ui.title, lv_color_white(), 0);
    lv_obj_add_flag(s_ui.title, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_ui.title, 8);
    lv_obj_add_event_cb(s_ui.title, title_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(s_ui.title);

    // Lịch: phần còn lại của vùng nội dung
    s_ui.cal = lv_calendar_create(content);
    lv_calendar_set_day_names(s_ui.cal, i18n_day_names());
    lv_obj_set_size(s_ui.cal, THEME_SCREEN_W - 2 * GAP, h - HDR_H - 2 - GAP - GAP);
    lv_obj_set_pos(s_ui.cal, GAP, 2 + HDR_H + GAP);
    style_calendar(s_ui.cal);

    if (s_today_y) {
        lv_calendar_set_today_date(s_ui.cal, (uint32_t)s_today_y, (uint32_t)s_today_m, (uint32_t)s_today_d);
        show_month(s_today_y, s_today_m);
    } else {
        lv_calendar_set_today_date(s_ui.cal, 1970, 1, 1);   // ngoài tầm xem thực tế
        show_month(FALLBACK_YEAR, FALLBACK_MONTH);
    }
}

static void calendar_destroy(void)
{
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_calendar = {
    .name = "Calendar",
    .icon = "31",
    .color = LV_COLOR_MAKE(0xFF, 0x45, 0x3A),
    .create = calendar_create,
    .destroy = calendar_destroy,
};
