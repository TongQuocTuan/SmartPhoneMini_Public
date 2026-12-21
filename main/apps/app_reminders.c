// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Reminders: danh sách việc cần làm (≤ 20, NVS qua reminders_model).
// - Thẻ kính: mỗi hàng = vòng tròn (rỗng / tick xanh) + chữ; chạm hàng = đánh dấu xong/chưa xong
//   (xong: chữ mờ, gạch ngang). "Clear Done" dưới danh sách khi có việc xong. Trống → "No Reminders".
// - Nút "+" trên thanh tiêu đề → trang con: textarea 1 dòng + bàn phím; OK = thêm và quay lại.
// - Hàng được dựng lại sau mỗi thay đổi qua lv_async_call (không xoá hàng trong sự kiện của chính nó).
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <string.h>
#include "apps/reminders_model.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define ROW_H  40
#define KB_H   144
#define PAD    8

static struct {
    lv_obj_t *content;
    lv_obj_t *card;
    lv_obj_t *empty;
    lv_obj_t *clear;
    lv_obj_t *plus;
} s_ui;

static lv_obj_t *s_ta;   // trang "New Reminder"

static void rebuild(void);

static void rebuild_async(void *arg)
{
    (void)arg;
    rebuild();
}

static void row_cb(lv_event_t *e)
{
    rem_toggle((int)(intptr_t)lv_event_get_user_data(e));
    lv_async_call(rebuild_async, NULL);
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    rem_clear_done();
    lv_async_call(rebuild_async, NULL);
}

static void rebuild(void)
{
    if (!s_ui.card) {
        return;
    }
    lv_obj_clean(s_ui.card);
    int n = rem_count();
    int done = 0;
    for (int i = 0; i < n; i++) {
        rem_item_t *it = rem_get(i);
        done += it->done;
        lv_obj_t *row = lv_obj_create(s_ui.card);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(row, ROW_H, 0);
        lv_obj_set_style_pad_hor(row, 12, 0);
        lv_obj_set_style_pad_ver(row, 8, 0);
        lv_obj_set_style_pad_column(row, 10, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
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
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *dot = lv_obj_create(row);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 20, 20);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        if (it->done) {
            lv_obj_set_style_bg_color(dot, THEME_ORANGE, 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
            lv_obj_t *tick = lv_label_create(dot);
            lv_label_set_text(tick, LV_SYMBOL_OK);
            lv_obj_set_style_text_font(tick, &font_vi_12, 0);
            lv_obj_center(tick);
        } else {
            lv_obj_set_style_border_color(dot, lv_color_white(), 0);
            lv_obj_set_style_border_width(dot, 2, 0);
            lv_obj_set_style_border_opa(dot, LV_OPA_70, 0);
        }

        lv_obj_t *l = lv_label_create(row);
        lv_label_set_text(l, it->text);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_flex_grow(l, 1);
        if (it->done) {
            lv_obj_set_style_text_opa(l, LV_OPA_50, 0);
            lv_obj_set_style_text_decor(l, LV_TEXT_DECOR_STRIKETHROUGH, 0);
        }
    }
    if (n == 0) {
        lv_obj_add_flag(s_ui.card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ui.empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_ui.card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_ui.empty, LV_OBJ_FLAG_HIDDEN);
    }
    if (done) {
        lv_obj_remove_flag(s_ui.clear, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ui.clear, LV_OBJ_FLAG_HIDDEN);
    }
    if (n >= REM_MAX) {
        lv_obj_add_state(s_ui.plus, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_ui.plus, LV_STATE_DISABLED);
    }
}

// ---------- Trang thêm ----------

static void add_deleted_cb(lv_event_t *e)
{
    (void)e;
    s_ta = NULL;
}

static void kb_ready_cb(lv_event_t *e)
{
    (void)e;
    if (!s_ta) {
        return;
    }
    if (rem_add(lv_textarea_get_text(s_ta))) {
        rebuild();
    }
    app_mgr_pop_page();
}

static void kb_cancel_cb(lv_event_t *e)
{
    (void)e;
    app_mgr_pop_page();
}

static void plus_cb(lv_event_t *e)
{
    (void)e;
    if (rem_count() >= REM_MAX) {
        return;
    }
    lv_obj_t *content = app_mgr_push_page("New Reminder");
    if (!content) {
        return;
    }
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ta = lv_textarea_create(content);
    s_ta = ta;
    lv_obj_add_event_cb(ta, add_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_remove_style_all(ta);
    theme_apply_glass(ta);
    lv_obj_set_style_radius(ta, 14, 0);
    lv_obj_set_style_pad_all(ta, 10, 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_opa(ta, LV_OPA_50, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(ta, THEME_ORANGE, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, REM_TEXT - 1);
    lv_textarea_set_placeholder_text(ta, "New reminder");
    lv_obj_set_width(ta, THEME_SCREEN_W - 2 * PAD);
    lv_obj_set_pos(ta, PAD, PAD);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);

    lv_obj_t *kb = lv_keyboard_create(content);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(kb, true);
    lv_keyboard_set_textarea(kb, ta);
    lv_obj_set_size(kb, THEME_SCREEN_W, KB_H);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    kit_style_keyboard(kb);
    lv_obj_add_event_cb(kb, kb_ready_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, kb_cancel_cb, LV_EVENT_CANCEL, NULL);
}

// ---------- App ----------

static void reminders_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    rem_load();

    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(content, PAD, 0);
    lv_obj_set_style_pad_top(content, 4, 0);
    lv_obj_set_style_pad_bottom(content, 12, 0);
    lv_obj_set_style_pad_row(content, 10, 0);

    s_ui.plus = kit_title_button(content, LV_SYMBOL_PLUS, THEME_ORANGE, plus_cb, NULL);
    s_ui.card = kit_card(content);
    s_ui.empty = lv_label_create(content);
    lv_label_set_text(s_ui.empty, "No Reminders\n\nTap " LV_SYMBOL_PLUS " to add one");
    lv_obj_set_style_text_align(s_ui.empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_opa(s_ui.empty, LV_OPA_70, 0);
    lv_obj_set_style_pad_top(s_ui.empty, 60, 0);
    s_ui.clear = kit_button(content, "Clear Done", lv_color_black());
    lv_obj_add_event_cb(s_ui.clear, clear_cb, LV_EVENT_CLICKED, NULL);

    rebuild();
}

static void reminders_destroy(void)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ta = NULL;
}

const app_desc_t app_reminders = {
    .name = "Reminders",
    .icon = LV_SYMBOL_LIST,
    .color = LV_COLOR_MAKE(0xFF, 0x9F, 0x0A),
    .create = reminders_create,
    .destroy = reminders_destroy,
};
