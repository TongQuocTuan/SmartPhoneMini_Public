// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
#include "ui/kit.h"
#include "ui/vi_ime.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"
#include "ui/theme.h"

#include <stdio.h>
#include <string.h>
#include "sys/audio.h"
#include "sys/settings.h"

#define TITLE_BAR_H   44
#define TITLE_BTN     32
#define TITLE_PAD     10

lv_obj_t *kit_card(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    theme_apply_card(c);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return c;
}

lv_obj_t *kit_section_label(lv_obj_t *parent, const char *txt)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_set_style_pad_top(row, 4, 0);
    lv_obj_set_style_pad_left(row, 2, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *dot = lv_obj_create(row);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, 5, 5);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, theme_c_accent(), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *l = lv_label_create(row);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &font_vi_12, 0);
    theme_apply_muted(l);
    return row;
}

lv_obj_t *kit_button(lv_obj_t *parent, const char *txt, lv_color_t bg)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    bool is_default = lv_color_eq(bg, lv_color_black());
    if (is_default) {
        theme_apply_button(b);
    } else {
        lv_obj_set_style_bg_color(b, bg, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_set_style_radius(b, 8, 0);
    }
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_pad_hor(b, 14, 0);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 36);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &font_vi_14, 0);
    if (is_default) {
        theme_apply_ink(l);
    } else {
        lv_obj_set_style_text_color(l, theme_c_on_accent(), 0);
    }
    lv_obj_center(l);
    return b;
}

lv_obj_t *kit_accent_button(lv_obj_t *parent, const char *txt)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    theme_apply_accent_button(b);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_pad_hor(b, 16, 0);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 36);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &font_vi_14, 0);
    lv_obj_set_style_text_color(l, theme_c_on_accent(), 0);
    lv_obj_center(l);
    return b;
}

lv_obj_t *kit_title_button(lv_obj_t *content, const char *sym, lv_color_t color, lv_event_cb_t cb, void *user)
{
    lv_obj_t *page = lv_obj_get_parent(content);
    lv_obj_t *b = lv_obj_create(page);
    lv_obj_remove_style_all(b);
    theme_apply_button(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(b, TITLE_BTN, TITLE_BTN);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    }
    lv_obj_align_to(b, content, LV_ALIGN_OUT_TOP_RIGHT, -TITLE_PAD, -(TITLE_BAR_H - TITLE_BTN) / 2);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_center(l);
    return b;
}

lv_obj_t *kit_dot_switch(lv_obj_t *parent)
{
    lv_obj_t *sw = lv_switch_create(parent);
    lv_obj_set_size(sw, 44, 24);
    lv_obj_set_style_bg_color(sw, theme_c_surface_hi(), LV_PART_MAIN);
    lv_obj_set_style_border_color(sw, theme_c_border(), LV_PART_MAIN);
    lv_obj_set_style_border_width(sw, 1, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, theme_c_accent(), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, theme_c_ink(), LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, theme_c_on_accent(), LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);
    return sw;
}

void kit_style_keyboard(lv_obj_t *kb)
{
    vi_ime_attach(kb);
    const dot_palette_t *p = theme_pal();
    lv_obj_set_style_bg_color(kb, lv_color_hex(p->bg_hex), 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(kb, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(kb, 1, 0);
    lv_obj_set_style_border_color(kb, lv_color_hex(p->border_hex), 0);
    lv_obj_set_style_border_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(kb, 0, 0);
    lv_obj_set_style_pad_all(kb, 4, 0);
    lv_obj_set_style_pad_row(kb, 4, 0);
    lv_obj_set_style_pad_column(kb, 3, 0);

    static const lv_state_t states[] = {LV_STATE_DEFAULT, LV_STATE_CHECKED};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        lv_style_selector_t sel = LV_PART_ITEMS | states[i];
        lv_obj_set_style_radius(kb, 5, sel);
        lv_obj_set_style_border_width(kb, 1, sel);
        lv_obj_set_style_border_color(kb, lv_color_hex(p->border_hex), sel);
        lv_obj_set_style_shadow_width(kb, 0, sel);
        lv_obj_set_style_text_color(kb, lv_color_hex(p->ink_hex), sel);
        lv_obj_set_style_text_font(kb, &font_vi_14, sel);
    }
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(p->surface_hi_hex), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(p->surface_hex), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(p->accent_hex), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(kb, lv_color_hex(p->on_accent_hex), LV_PART_ITEMS | LV_STATE_PRESSED);
}

void kit_format_time(char *buf, size_t n, const struct tm *tm, bool seconds)
{
    if (settings_get_24h()) {
        if (seconds) {
            snprintf(buf, n, "%02d:%02d:%02d", tm->tm_hour, tm->tm_min, tm->tm_sec);
        } else {
            snprintf(buf, n, "%02d:%02d", tm->tm_hour, tm->tm_min);
        }
        return;
    }
    int h = tm->tm_hour % 12;
    if (h == 0) h = 12;
    const char *ap = TR(tm->tm_hour < 12 ? "AM" : "PM");
    if (seconds) {
        snprintf(buf, n, "%d:%02d:%02d %s", h, tm->tm_min, tm->tm_sec, ap);
    } else {
        snprintf(buf, n, "%d:%02d %s", h, tm->tm_min, ap);
    }
}

// Vẽ vạch chấm kỹ thuật đè lên slider (phong cách TE / Nothing)
static void slider_dot_overlay_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(s, &coords);
    int32_t w = lv_area_get_width(&coords);
    int32_t cy = (coords.y1 + coords.y2) / 2;

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = theme_c_bg();
    dsc.bg_opa = LV_OPA_50;
    dsc.border_width = 0;

    for (int32_t x = coords.x1 + 32; x < coords.x2 - 10; x += 12) {
        lv_area_t a = {x, cy - 1, x + 1, cy};
        lv_draw_rect(layer, &dsc, &a);
    }
    (void)w;
}

void kit_slider_refresh_style(lv_obj_t *s)
{
    if (!s) return;
    const dot_palette_t *p = theme_pal();
    lv_obj_set_style_bg_color(s, lv_color_hex(p->surface_hex), LV_PART_MAIN);
    lv_obj_set_style_border_color(s, lv_color_hex(p->border_hex), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, lv_color_hex(p->accent_hex), LV_PART_INDICATOR);
    lv_obj_t *ic = lv_obj_get_child(s, 0);
    if (ic) {
        lv_obj_set_style_text_color(ic, lv_color_hex(p->on_accent_hex), 0);
    }
}

lv_obj_t *kit_pill_slider(lv_obj_t *parent, int32_t w, const char *sym, int32_t min, int32_t max)
{
    lv_obj_t *s = lv_slider_create(parent);
    lv_obj_set_size(s, w, 30);
    lv_slider_set_range(s, min, max);
    lv_obj_set_style_radius(s, 8, LV_PART_MAIN);
    lv_obj_set_style_radius(s, 8, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s, 1, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 0, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s, 0, LV_PART_KNOB);

    lv_obj_t *ic = lv_label_create(s);
    lv_label_set_text(ic, sym);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_add_event_cb(s, slider_dot_overlay_cb, LV_EVENT_DRAW_POST, NULL);
    kit_slider_refresh_style(s);
    return s;
}

static void volume_icon(lv_obj_t *s, int32_t v)
{
    lv_obj_t *ic = lv_obj_get_child(s, 0);
    if (ic) {
        const char *want = v == 0 ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX;
        if (strcmp(lv_label_get_text(ic), want) != 0) {
            lv_label_set_text(ic, want);
        }
    }
}

static void volume_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target_obj(e);
    int32_t v = lv_slider_get_value(s);
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        audio_set_volume((uint8_t)v);
        volume_icon(s, v);
    } else {
        settings_set_volume((uint8_t)v);
    }
}

lv_obj_t *kit_volume_slider(lv_obj_t *parent, int32_t w)
{
    lv_obj_t *s = kit_pill_slider(parent, w, LV_SYMBOL_VOLUME_MAX, 0, 100);
    lv_obj_add_event_cb(s, volume_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s, volume_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s, volume_cb, LV_EVENT_PRESS_LOST, NULL);
    kit_volume_slider_sync(s);
    return s;
}

void kit_volume_slider_sync(lv_obj_t *s)
{
    int32_t v = audio_get_volume();
    lv_slider_set_value(s, v, LV_ANIM_OFF);
    volume_icon(s, v);
}
