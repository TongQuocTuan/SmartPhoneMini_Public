// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Torch / Đèn pin tối giản cho Control Center & Trang 2 Home.
#include "apps/apps.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "board.h"
#include "sys/settings.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/lockscreen.h"
#include "ui/theme.h"

#define KEEPALIVE_MS 1000

typedef struct {
    const char *name;
    uint8_t r, g, b;
    uint32_t hex;
} led_color_t;

static const led_color_t k_colors[] = {
    {"White", 255, 255, 255, 0xFFFFFF},
    {"Red",   215, 25,  33,  0xD71921},
    {"Amber", 255, 160, 0,   0xFFB000},
};
#define N_COLORS ((int)(sizeof(k_colors) / sizeof(k_colors[0])))

static bool s_on;
static int s_color;

static struct {
    lv_obj_t *content;
    lv_obj_t *btn;
    lv_obj_t *icon;
    lv_obj_t *hint;
    lv_obj_t *swatches[N_COLORS];
    lv_timer_t *keepalive;
} s_ui;

static void led_apply(void)
{
    if (s_on) {
        const led_color_t *c = &k_colors[s_color];
        board_rgb_set(c->r, c->g, c->b);
    } else {
        board_rgb_set(0, 0, 0);
    }
}

static void keepalive_cb(lv_timer_t *t)
{
    (void)t;
    if (s_on && !lockscreen_is_active()) {
        lv_display_trigger_activity(NULL);
        board_backlight_set(100);
    }
}

static void render(void)
{
    if (!s_ui.content) return;
    lv_obj_set_style_bg_color(s_ui.content, lv_color_hex(k_colors[s_color].hex), 0);
    lv_obj_set_style_bg_opa(s_ui.content, s_on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);

    const dot_palette_t *p = theme_pal();
    lv_color_t fg = s_on ? lv_color_hex(0x141414) : lv_color_hex(p->ink_hex);
    lv_obj_set_style_bg_color(s_ui.btn, s_on ? lv_color_hex(0x141414) : lv_color_hex(p->surface_hex), 0);
    lv_obj_set_style_border_color(s_ui.btn, s_on ? lv_color_hex(0x141414) : lv_color_hex(p->border_hex), 0);
    dot_icon_set_inverted(s_ui.icon, s_on);

    lv_label_set_text(s_ui.hint, s_on ? "Tap to turn off" : "Tap to turn on");
    lv_obj_set_style_text_color(s_ui.hint, fg, 0);

    for (int i = 0; i < N_COLORS; i++) {
        lv_obj_set_style_border_color(s_ui.swatches[i], fg, 0);
        lv_obj_set_style_border_width(s_ui.swatches[i], i == s_color ? 3 : 1, 0);
    }
}

bool torch_is_on(void) { return s_on; }

void torch_set(bool on)
{
    s_on = on;
    led_apply();
    board_backlight_set(on ? 100 : settings_get_brightness());
    if (!s_ui.content) return;
    if (on && !s_ui.keepalive) {
        s_ui.keepalive = lv_timer_create(keepalive_cb, KEEPALIVE_MS, NULL);
    } else if (!on && s_ui.keepalive) {
        lv_timer_delete(s_ui.keepalive);
        s_ui.keepalive = NULL;
    }
    render();
}

static void btn_cb(lv_event_t *e) { (void)e; torch_set(!s_on); }

static void swatch_cb(lv_event_t *e)
{
    s_color = (int)(intptr_t)lv_event_get_user_data(e);
    led_apply();
    render();
}

static void content_del_cb(lv_event_t *e)
{
    if (s_ui.content == lv_event_get_target(e)) {
        if (s_ui.keepalive) lv_timer_delete(s_ui.keepalive);
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

static void flashlight_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_add_event_cb(content, content_del_cb, LV_EVENT_DELETE, NULL);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.btn = lv_obj_create(content);
    lv_obj_remove_style_all(s_ui.btn);
    lv_obj_set_size(s_ui.btn, 108, 108);
    lv_obj_set_style_radius(s_ui.btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_ui.btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_ui.btn, 1, 0);
    lv_obj_remove_flag(s_ui.btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_ui.btn, LV_ALIGN_TOP_MID, 0, 36);
    lv_obj_add_event_cb(s_ui.btn, btn_cb, LV_EVENT_CLICKED, NULL);

    s_ui.icon = dot_icon_create(s_ui.btn, DOT_ICON_TORCH, 48);
    lv_obj_center(s_ui.icon);

    s_ui.hint = lv_label_create(content);
    lv_obj_set_style_text_font(s_ui.hint, &font_vi_12, 0);
    lv_obj_align_to(s_ui.hint, s_ui.btn, LV_ALIGN_OUT_BOTTOM_MID, 0, 14);

    lv_obj_t *row = lv_obj_create(content);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 18, 0);
    lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -24);
    for (int i = 0; i < N_COLORS; i++) {
        lv_obj_t *sw = lv_obj_create(row);
        lv_obj_remove_style_all(sw);
        lv_obj_set_size(sw, 30, 30);
        lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(sw, lv_color_hex(k_colors[i].hex), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_add_flag(sw, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(sw, swatch_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_ui.swatches[i] = sw;
    }

    if (s_on) s_ui.keepalive = lv_timer_create(keepalive_cb, KEEPALIVE_MS, NULL);
    render();
}

static void flashlight_destroy(void)
{
    if (s_ui.keepalive) lv_timer_delete(s_ui.keepalive);
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_flashlight = {
    .name    = "Torch",
    .icon    = LV_SYMBOL_CHARGE,
    .color   = LV_COLOR_MAKE(0xD7, 0x19, 0x21),
    .create  = flashlight_create,
    .destroy = flashlight_destroy,
};
