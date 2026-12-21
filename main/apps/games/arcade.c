// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/games/arcade.h"
#include "ui/font_vi.h"

#include <string.h>

static void timer_cb(lv_timer_t *t)
{
    arcade_t *a = (arcade_t *)lv_timer_get_user_data(t);
    uint32_t el = lv_tick_elaps(a->last_tick);
    a->last_tick = lv_tick_get();
    float dt = (float)el / 1000.0f;
    if (dt > 0.05f) {
        dt = 0.05f;
    }
    if (a->tick) {
        a->tick(dt);
    }
}

void arcade_init(arcade_t *a, lv_obj_t *parent, lv_color_t bg, lv_event_cb_t draw_cb,
                 lv_event_cb_t input_cb, void (*tick)(float dt))
{
    memset(a, 0, sizeof(*a));
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, lv_pct(100), lv_pct(100));   // khong doc kich thuoc parent truoc khi layout chay
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1);   // USER_1 = không vuốt-back
    lv_obj_add_event_cb(o, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(o, input_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, input_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(o, input_cb, LV_EVENT_RELEASED, NULL);
    a->obj = o;

    a->hud = lv_label_create(parent);
    lv_obj_set_style_text_font(a->hud, &font_vi_14, 0);
    lv_obj_set_style_text_color(a->hud, lv_color_white(), 0);
    lv_obj_align(a->hud, LV_ALIGN_TOP_RIGHT, -8, 6);
    lv_label_set_text(a->hud, "");

    a->msg = lv_label_create(parent);
    lv_obj_set_style_text_font(a->msg, &font_vi_20, 0);
    lv_obj_set_style_text_color(a->msg, lv_color_white(), 0);
    lv_obj_set_style_text_align(a->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(a->msg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(a->msg, 160, 0);
    lv_obj_set_style_pad_all(a->msg, 10, 0);
    lv_obj_set_style_radius(a->msg, 10, 0);
    lv_obj_center(a->msg);
    lv_obj_add_flag(a->msg, LV_OBJ_FLAG_HIDDEN);

    a->tick = tick;
    a->last_tick = lv_tick_get();
    a->timer = lv_timer_create(timer_cb, 15, a);
}

void arcade_deinit(arcade_t *a)
{
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    memset(a, 0, sizeof(*a));
}

void arcade_dirty(arcade_t *a, int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (!a->obj || w <= 0 || h <= 0) {
        return;
    }
    lv_area_t c;
    lv_obj_get_coords(a->obj, &c);
    lv_area_t r = {c.x1 + x - 1, c.y1 + y - 1, c.x1 + x + w, c.y1 + y + h};
    lv_obj_invalidate_area(a->obj, &r);
}

void arcade_dirty_all(arcade_t *a)
{
    if (a->obj) {
        lv_obj_invalidate(a->obj);
    }
}

void arcade_msg(arcade_t *a, const char *text)
{
    if (!a->msg) {
        return;
    }
    if (text) {
        lv_label_set_text(a->msg, text);
        lv_obj_center(a->msg);
        lv_obj_remove_flag(a->msg, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(a->msg, LV_OBJ_FLAG_HIDDEN);
    }
}

void arcade_rect(lv_layer_t *layer, const arcade_t *a, int32_t x, int32_t y, int32_t w, int32_t h,
                 lv_color_t c, int32_t radius)
{
    lv_area_t o;
    lv_obj_get_coords(a->obj, &o);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.bg_opa = LV_OPA_COVER;
    d.radius = radius;
    lv_area_t r = {o.x1 + x, o.y1 + y, o.x1 + x + w - 1, o.y1 + y + h - 1};
    lv_draw_rect(layer, &d, &r);
}

bool arcade_point(const arcade_t *a, int32_t *x, int32_t *y)
{
    lv_indev_t *indev = lv_indev_active();
    if (!indev || !a->obj) {
        return false;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t o;
    lv_obj_get_coords(a->obj, &o);
    *x = p.x - o.x1;
    *y = p.y - o.y1;
    return true;
}
