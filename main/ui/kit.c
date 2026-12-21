// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "ui/kit.h"
#include "ui/vi_ime.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdio.h>
#include <string.h>
#include "sys/audio.h"
#include "sys/settings.h"
#include "ui/theme.h"

#define TITLE_BAR_H   44
#define TITLE_BTN     34
#define TITLE_PAD     8

lv_obj_t *kit_card(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    theme_apply_glass(c);
    lv_obj_set_style_radius(c, 16, 0);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return c;
}

lv_obj_t *kit_button(lv_obj_t *parent, const char *txt, lv_color_t bg)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    if (lv_color_eq(bg, lv_color_black())) {
        theme_apply_glass_button(b);
    } else {
        lv_obj_set_style_bg_color(b, bg, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    }
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_pad_hor(b, 14, 0);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 36);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    return b;
}

lv_obj_t *kit_title_button(lv_obj_t *content, const char *sym, lv_color_t color, lv_event_cb_t cb, void *user)
{
    lv_obj_t *page = lv_obj_get_parent(content);
    lv_obj_t *b = lv_obj_create(page);
    lv_obj_remove_style_all(b);
    theme_apply_glass_button(b);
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

void kit_style_keyboard(lv_obj_t *kb)
{
    vi_ime_attach(kb);   // nut VI/EN + go Telex
    // Duc hoan toan (kieu ban phim toi): trong suot thi phim lan vao hinh nen, kho nhin; duc cung ve nhanh hon
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(kb, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(kb, 1, 0);
    lv_obj_set_style_border_color(kb, lv_color_hex(0x3A3A3C), 0);
    lv_obj_set_style_border_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(kb, 0, 0);
    lv_obj_set_style_pad_all(kb, 4, 0);
    lv_obj_set_style_pad_row(kb, 5, 0);
    lv_obj_set_style_pad_column(kb, 3, 0);

    static const lv_state_t states[] = {LV_STATE_DEFAULT, LV_STATE_CHECKED};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        lv_style_selector_t sel = LV_PART_ITEMS | states[i];
        lv_obj_set_style_radius(kb, 6, sel);
        lv_obj_set_style_border_width(kb, 0, sel);
        lv_obj_set_style_shadow_width(kb, 0, sel);
        lv_obj_set_style_text_color(kb, lv_color_white(), sel);
        lv_obj_set_style_text_font(kb, &font_vi_14, sel);
    }
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x4A4A4E), LV_PART_ITEMS);                    // phim chu
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x2C2C2E), LV_PART_ITEMS | LV_STATE_CHECKED); // phim chuc nang
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x8E8E93), LV_PART_ITEMS | LV_STATE_PRESSED); // dang bam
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
    if (h == 0) {
        h = 12;
    }
    const char *ap = TR(tm->tm_hour < 12 ? "AM" : "PM");
    if (seconds) {
        snprintf(buf, n, "%d:%02d:%02d %s", h, tm->tm_min, tm->tm_sec, ap);
    } else {
        snprintf(buf, n, "%d:%02d %s", h, tm->tm_min, ap);
    }
}

lv_obj_t *kit_pill_slider(lv_obj_t *parent, int32_t w, const char *sym, int32_t min, int32_t max)
{
    lv_obj_t *s = lv_slider_create(parent);
    lv_obj_set_size(s, w, 30);
    lv_slider_set_range(s, min, max);
    lv_obj_set_style_radius(s, 15, LV_PART_MAIN);
    lv_obj_set_style_radius(s, 15, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, 64, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s, 230, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 0, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s, 0, LV_PART_KNOB);
    lv_obj_t *ic = lv_label_create(s);   // con dau tien cua slider
    lv_label_set_text(ic, sym);
    lv_obj_set_style_text_color(ic, lv_color_hex(0x48484A), 0);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 10, 0);
    return s;
}

static void volume_icon(lv_obj_t *s, int32_t v)
{
    lv_obj_t *ic = lv_obj_get_child(s, 0);
    if (ic) {
        const char *want = v == 0 ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX;
        if (strcmp(lv_label_get_text(ic), want) != 0) {   // set_text luon invalidate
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
        settings_set_volume((uint8_t)v);   // chi tu task LVGL (NVS)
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
