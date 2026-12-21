// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Converter: đổi đơn vị (units.c).
// Bố cục 240x256: hàng chọn loại (buttonmatrix 5 mục) · thẻ "từ" (ô nhập + dropdown đơn vị) ·
// nút đảo chiều · thẻ "sang" (kết quả Montserrat 28 %.6g + dropdown) · bàn phím số luôn hiện.
// Dropdown thay cho roller (kế hoạch): 2 roller 3 dòng + bàn phím không vừa 256 px.
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apps/units.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define PAD     8
#define CARD_H  46
#define KB_H    100

static const char *const k_cat_map[] = {"Length", "Weight", "Temp", "Speed", "Area", ""};

static struct {
    lv_obj_t *content;
    lv_obj_t *ta;
    lv_obj_t *from;
    lv_obj_t *to;
    lv_obj_t *result;
} s_ui;

static unit_cat_t s_cat = UC_LENGTH;
static int s_from = 1, s_to = 0;     // km → m (giữ giữa các lần mở)

static void set_options(lv_obj_t *dd)
{
    char buf[96];
    char *p = buf;
    int n = units_count(s_cat);
    for (int i = 0; i < n; i++) {
        p += snprintf(p, (size_t)(buf + sizeof(buf) - p), i ? "\n%s" : "%s", units_name(s_cat, i));
    }
    lv_dropdown_set_options(dd, buf);
}

static void compute(void)
{
    const char *txt = lv_textarea_get_text(s_ui.ta);
    char *end;
    double v = strtod(txt, &end);
    if (txt[0] == '\0' || end == txt) {
        lv_label_set_text(s_ui.result, "-");
        return;
    }
    double r = units_convert(s_cat, s_from, s_to, v);
    char out[32];
    snprintf(out, sizeof(out), "%.6g", r);
    lv_label_set_text(s_ui.result, out);
}

static void cat_cb(lv_event_t *e)
{
    lv_obj_t *bm = (lv_obj_t *)lv_event_get_target(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(bm);
    if (id >= UC_COUNT || (unit_cat_t)id == s_cat) {
        return;
    }
    s_cat = (unit_cat_t)id;
    s_from = 0;
    s_to = units_count(s_cat) > 1 ? 1 : 0;
    set_options(s_ui.from);
    set_options(s_ui.to);
    lv_dropdown_set_selected(s_ui.from, (uint32_t)s_from);
    lv_dropdown_set_selected(s_ui.to, (uint32_t)s_to);
    compute();
}

static void dd_cb(lv_event_t *e)
{
    (void)e;
    s_from = (int)lv_dropdown_get_selected(s_ui.from);
    s_to = (int)lv_dropdown_get_selected(s_ui.to);
    compute();
}

static void swap_cb(lv_event_t *e)
{
    (void)e;
    int t = s_from;
    s_from = s_to;
    s_to = t;
    lv_dropdown_set_selected(s_ui.from, (uint32_t)s_from);
    lv_dropdown_set_selected(s_ui.to, (uint32_t)s_to);
    compute();
}

static void ta_cb(lv_event_t *e)
{
    (void)e;
    compute();
}

static lv_obj_t *make_dropdown(lv_obj_t *card)
{
    lv_obj_t *dd = lv_dropdown_create(card);
    lv_obj_set_size(dd, 84, 34);
    lv_obj_align(dd, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_set_style_bg_color(dd, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(dd, 50, 0);
    lv_obj_set_style_border_width(dd, 0, 0);
    lv_obj_set_style_radius(dd, 12, 0);
    lv_obj_set_style_text_color(dd, lv_color_white(), 0);
    lv_obj_set_style_pad_ver(dd, 8, 0);
    lv_obj_t *list = lv_dropdown_get_list(dd);
    lv_obj_set_style_bg_color(list, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_text_color(list, lv_color_white(), 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_radius(list, 12, 0);
    lv_obj_set_style_bg_color(list, THEME_ACCENT, LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_add_event_cb(dd, dd_cb, LV_EVENT_VALUE_CHANGED, NULL);
    return dd;
}

static lv_obj_t *make_card(lv_obj_t *parent, int32_t y)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    theme_apply_glass(c);
    lv_obj_set_style_radius(c, 16, 0);
    lv_obj_set_size(c, THEME_SCREEN_W - 2 * PAD, CARD_H);
    lv_obj_set_pos(c, PAD, y);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return c;
}

static void converter_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bm = lv_buttonmatrix_create(content);
    static const char *map_tr[sizeof(k_cat_map) / sizeof(k_cat_map[0])];   // map phai song suot doi nut
    for (size_t i = 0; i < sizeof(k_cat_map) / sizeof(k_cat_map[0]); i++) {
        map_tr[i] = k_cat_map[i][0] ? TR(k_cat_map[i]) : "";
    }
    lv_buttonmatrix_set_map(bm, map_tr);
    lv_buttonmatrix_set_button_ctrl_all(bm, LV_BUTTONMATRIX_CTRL_CHECKABLE);
    lv_buttonmatrix_set_one_checked(bm, true);
    lv_buttonmatrix_set_button_ctrl(bm, (uint32_t)s_cat, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_set_size(bm, THEME_SCREEN_W - 2 * PAD, 30);
    lv_obj_set_pos(bm, PAD, 0);
    theme_apply_glass(bm);
    lv_obj_set_style_radius(bm, 15, 0);
    lv_obj_set_style_pad_all(bm, 2, 0);
    lv_obj_set_style_pad_gap(bm, 2, 0);
    lv_obj_set_style_radius(bm, 13, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(bm, lv_color_white(), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(bm, 90, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_width(bm, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(bm, 0, LV_PART_ITEMS);
    lv_obj_set_style_text_color(bm, lv_color_white(), LV_PART_ITEMS);
    lv_obj_set_style_text_font(bm, &font_vi_12, LV_PART_ITEMS);
    lv_obj_add_event_cb(bm, cat_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *c1 = make_card(content, 36);
    lv_obj_t *ta = lv_textarea_create(c1);
    s_ui.ta = ta;
    lv_obj_remove_style_all(ta);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_accepted_chars(ta, "0123456789.-");
    lv_textarea_set_max_length(ta, 14);
    lv_textarea_set_text(ta, "1");
    lv_obj_set_style_text_font(ta, &font_vi_20, 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_border_color(ta, THEME_ACCENT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_size(ta, 124, 30);
    lv_obj_align(ta, LV_ALIGN_LEFT_MID, 12, 2);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_VALUE_CHANGED, NULL);
    s_ui.from = make_dropdown(c1);

    lv_obj_t *sw = lv_obj_create(content);
    lv_obj_remove_style_all(sw);
    theme_apply_glass_button(sw);
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(sw, 30, 24);
    lv_obj_align(sw, LV_ALIGN_TOP_MID, 0, 36 + CARD_H + 3);
    lv_obj_add_flag(sw, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(sw, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(sw, 6);
    lv_obj_add_event_cb(sw, swap_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sl = lv_label_create(sw);
    lv_label_set_text(sl, LV_SYMBOL_UP LV_SYMBOL_DOWN);
    lv_obj_set_style_text_font(sl, &font_vi_12, 0);
    lv_obj_center(sl);

    lv_obj_t *c2 = make_card(content, 36 + CARD_H + 30);
    s_ui.result = lv_label_create(c2);
    lv_obj_set_style_text_font(s_ui.result, &font_vi_28, 0);
    lv_obj_set_width(s_ui.result, 124);
    lv_label_set_long_mode(s_ui.result, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(s_ui.result, LV_ALIGN_LEFT_MID, 12, 0);
    s_ui.to = make_dropdown(c2);

    set_options(s_ui.from);
    set_options(s_ui.to);
    lv_dropdown_set_selected(s_ui.from, (uint32_t)s_from);
    lv_dropdown_set_selected(s_ui.to, (uint32_t)s_to);

    lv_obj_t *kb = lv_keyboard_create(content);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_NUMBER);
    lv_keyboard_set_textarea(kb, ta);
    lv_obj_set_size(kb, THEME_SCREEN_W, KB_H);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    kit_style_keyboard(kb);
    lv_obj_set_style_pad_row(kb, 3, 0);
    lv_obj_set_style_text_font(kb, &font_vi_14, LV_PART_ITEMS);

    compute();
}

static void converter_destroy(void)
{
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_converter = {
    .name = "Converter",
    .icon = LV_SYMBOL_SHUFFLE,
    .color = LV_COLOR_MAKE(0xAF, 0x52, 0xDE),
    .create = converter_create,
    .destroy = converter_destroy,
};
