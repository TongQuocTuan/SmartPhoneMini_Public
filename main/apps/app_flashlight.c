// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Flashlight: nút tròn lớn bật/tắt + 4 ô chọn màu LED (White/Red/Green/Blue).
// - Bật: vùng nội dung trắng toàn phần, board_backlight_set(100), LED RGB theo màu chọn.
//   Trong lúc bật, lv_timer 1 s giữ màn không tự khoá (lv_display_trigger_activity) và giữ đèn
//   nền 100 % sau khi mở khoá lại (idle.c đặt lại độ sáng theo settings khi đánh thức).
//   Khi đang ở màn khoá thì không đụng gì (để idle tự làm tối màn).
// - Trạng thái đèn dùng chung với Control Center qua torch_is_on()/torch_set() (apps.h):
//   đóng app KHÔNG tắt đèn (như điện thoại); tắt → đèn nền về settings_get_brightness().
// Con trỏ tĩnh xoá trong destroy(); handler LV_EVENT_DELETE chỉ xoá khi đúng object.
#include "apps/apps.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "board.h"
#include "sys/settings.h"
#include "ui/lockscreen.h"
#include "ui/theme.h"

#define BTN_D           128
#define SWATCH_D        30
#define KEEPALIVE_MS    1000

typedef struct {
    const char *name;
    uint8_t r, g, b;
    uint32_t hex;                       // màu ô chọn trên màn
} led_color_t;

static const led_color_t k_colors[] = {
    {"White", 255, 255, 255, 0xFFFFFF},
    {"Red",   255, 0,   0,   0xFF453A},
    {"Green", 0,   255, 0,   0x30D158},
    {"Blue",  0,   0,   255, 0x0A84FF},
};
#define N_COLORS ((int)(sizeof(k_colors) / sizeof(k_colors[0])))

static bool s_on;
static int s_color;                     // giữ lựa chọn màu giữa các lần mở app

static struct {
    lv_obj_t *content;
    lv_obj_t *btn;
    lv_obj_t *sym;
    lv_obj_t *hint;
    lv_obj_t *color_name;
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
        lv_display_trigger_activity(NULL);   // không tự khoá khi đang soi đèn
        board_backlight_set(100);
    }
}

static void render(void)
{
    if (!s_ui.content) {
        return;
    }
    lv_color_t fg = s_on ? lv_color_hex(0x1C1C1E) : lv_color_white();

    lv_obj_set_style_bg_opa(s_ui.content, s_on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);

    // Nút: kính khi tắt; khi bật nền trắng → nút xám nhạt viền tối
    lv_obj_set_style_bg_color(s_ui.btn, s_on ? lv_color_black() : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_ui.btn, s_on ? 20 : 64, 0);
    lv_obj_set_style_bg_opa(s_ui.btn, s_on ? 50 : 115, LV_STATE_PRESSED);   // phản hồi khi bấm
    lv_obj_set_style_border_color(s_ui.btn, s_on ? lv_color_black() : lv_color_white(), 0);
    lv_obj_set_style_border_opa(s_ui.btn, s_on ? 40 : 128, 0);
    lv_obj_set_style_text_color(s_ui.sym, s_on ? THEME_ORANGE : lv_color_white(), 0);

    lv_label_set_text(s_ui.hint, s_on ? "Tap to turn off" : "Tap to turn on");
    lv_obj_set_style_text_color(s_ui.hint, fg, 0);
    lv_label_set_text(s_ui.color_name, k_colors[s_color].name);
    lv_obj_set_style_text_color(s_ui.color_name, fg, 0);

    for (int i = 0; i < N_COLORS; i++) {
        lv_obj_t *sw = s_ui.swatches[i];
        lv_obj_set_style_border_color(sw, fg, 0);
        lv_obj_set_style_border_width(sw, i == s_color ? 3 : 1, 0);
        lv_obj_set_style_border_opa(sw, i == s_color ? LV_OPA_COVER : LV_OPA_40, 0);
    }
}

bool torch_is_on(void)
{
    return s_on;
}

void torch_set(bool on)
{
    s_on = on;
    led_apply();
    board_backlight_set(on ? 100 : settings_get_brightness());
    if (!s_ui.content) {
        return;   // app không mở: chỉ LED + đèn nền
    }
    if (on && !s_ui.keepalive) {
        s_ui.keepalive = lv_timer_create(keepalive_cb, KEEPALIVE_MS, NULL);
    } else if (!on && s_ui.keepalive) {
        lv_timer_delete(s_ui.keepalive);
        s_ui.keepalive = NULL;
    }
    render();
}

static void btn_cb(lv_event_t *e)
{
    (void)e;
    torch_set(!s_on);
}

static void swatch_cb(lv_event_t *e)
{
    s_color = (int)(intptr_t)lv_event_get_user_data(e);
    led_apply();
    render();
}

static void content_deleted_cb(lv_event_t *e)
{
    if (s_ui.content == lv_event_get_target(e)) {
        if (s_ui.keepalive) {
            lv_timer_delete(s_ui.keepalive);
        }
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

static void flashlight_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_add_event_cb(content, content_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(content, lv_color_white(), 0);
    lv_obj_update_layout(content);
    int32_t h = lv_obj_get_content_height(content);

    // Nút nguồn tròn lớn ở khoảng 40 % chiều cao
    lv_obj_t *btn = lv_obj_create(content);
    s_ui.btn = btn;
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, BTN_D, BTN_D);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, h * 2 / 5 - BTN_D / 2);
    lv_obj_add_event_cb(btn, btn_cb, LV_EVENT_CLICKED, NULL);

    s_ui.sym = lv_label_create(btn);
    lv_label_set_text(s_ui.sym, LV_SYMBOL_POWER);
    lv_obj_set_style_text_font(s_ui.sym, &lv_font_montserrat_48, 0);
    lv_obj_center(s_ui.sym);

    s_ui.hint = lv_label_create(content);
    lv_label_set_text(s_ui.hint, "");
    lv_obj_set_width(s_ui.hint, THEME_SCREEN_W);
    lv_obj_set_style_text_align(s_ui.hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align_to(s_ui.hint, btn, LV_ALIGN_OUT_BOTTOM_MID, 0, 12);

    // Hàng chọn màu LED ở đáy
    lv_obj_t *row = lv_obj_create(content);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 18, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -36);
    for (int i = 0; i < N_COLORS; i++) {
        lv_obj_t *sw = lv_obj_create(row);
        lv_obj_remove_style_all(sw);
        lv_obj_set_size(sw, SWATCH_D, SWATCH_D);
        lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(sw, lv_color_hex(k_colors[i].hex), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_remove_flag(sw, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(sw, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(sw, 8);
        lv_obj_add_event_cb(sw, swatch_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_ui.swatches[i] = sw;
    }

    s_ui.color_name = lv_label_create(content);
    lv_label_set_text(s_ui.color_name, "");
    lv_obj_set_width(s_ui.color_name, THEME_SCREEN_W);
    lv_obj_set_style_text_align(s_ui.color_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_opa(s_ui.color_name, LV_OPA_70, 0);
    lv_obj_align(s_ui.color_name, LV_ALIGN_BOTTOM_MID, 0, -12);

    if (s_on) {
        s_ui.keepalive = lv_timer_create(keepalive_cb, KEEPALIVE_MS, NULL);
    }
    render();
}

static void flashlight_destroy(void)
{
    if (s_ui.keepalive) {
        lv_timer_delete(s_ui.keepalive);
    }
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_flashlight = {
    .name = "Flashlight",
    .icon = LV_SYMBOL_CHARGE,
    .color = LV_COLOR_MAKE(0x3A, 0x3A, 0x3C),
    .create = flashlight_create,
    .destroy = flashlight_destroy,
};
