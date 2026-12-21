// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Paddle (ngang 320x240): keo ngon tay len/xuong de di thanh ben trai, dau voi may. Ai du 7 diem thang.
// Moi van thang, may nhanh hon mot bac (toi da 3 bac); thua thi ve bac dau.
#include "apps/game_host.h"
#include "ui/i18n.h"

#include <stdio.h>
#include "apps/games/arcade.h"
#include "apps/games/paddle.h"

#define RESTART_MS 600

static paddle_t s_p;
static arcade_t s_a;
static int s_level;
static bool s_started;
static int32_t s_pbx, s_pby, s_pme, s_pai;
static uint32_t s_over_at;

static void hud(void)
{
    lv_label_set_text_fmt(s_a.hud, "Lv %d    %d : %d", s_level + 1, s_p.me, s_p.ai);
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    for (int y = 4; y < PAD_H; y += 16) {   // luoi giua san (tinh)
        arcade_rect(layer, &s_a, PAD_W / 2 - 1, y, 2, 8, lv_color_hex(0x3A3A3C), 0);
    }
    arcade_rect(layer, &s_a, PAD_LX, (int32_t)s_p.me_y - PAD_PH / 2, PAD_PW, PAD_PH, lv_color_hex(0x0A84FF), 3);
    arcade_rect(layer, &s_a, PAD_RX, (int32_t)s_p.ai_y - PAD_PH / 2, PAD_PW, PAD_PH, lv_color_hex(0xFF453A), 3);
    if (!s_p.over) {
        arcade_rect(layer, &s_a, (int32_t)s_p.bx - PAD_BALL / 2, (int32_t)s_p.by - PAD_BALL / 2, PAD_BALL,
                    PAD_BALL, lv_color_white(), LV_RADIUS_CIRCLE);
    }
}

static void mark_moving(void)
{
    int32_t bx = (int32_t)s_p.bx - PAD_BALL / 2, by = (int32_t)s_p.by - PAD_BALL / 2;
    int32_t me = (int32_t)s_p.me_y - PAD_PH / 2, ai = (int32_t)s_p.ai_y - PAD_PH / 2;
    if (bx != s_pbx || by != s_pby) {
        arcade_dirty(&s_a, s_pbx, s_pby, PAD_BALL, PAD_BALL);
        arcade_dirty(&s_a, bx, by, PAD_BALL, PAD_BALL);
        s_pbx = bx;
        s_pby = by;
    }
    if (me != s_pme) {
        arcade_dirty(&s_a, PAD_LX, s_pme, PAD_PW, PAD_PH);
        arcade_dirty(&s_a, PAD_LX, me, PAD_PW, PAD_PH);
        s_pme = me;
    }
    if (ai != s_pai) {
        arcade_dirty(&s_a, PAD_RX, s_pai, PAD_PW, PAD_PH);
        arcade_dirty(&s_a, PAD_RX, ai, PAD_PW, PAD_PH);
        s_pai = ai;
    }
}

static void reset(void)
{
    paddle_new(&s_p, s_level);
    s_started = false;
    s_pbx = (int32_t)s_p.bx - PAD_BALL / 2;
    s_pby = (int32_t)s_p.by - PAD_BALL / 2;
    s_pme = (int32_t)s_p.me_y - PAD_PH / 2;
    s_pai = (int32_t)s_p.ai_y - PAD_PH / 2;
    arcade_dirty_all(&s_a);
    hud();
    arcade_msg(&s_a, "Drag to move\nFirst to 7 wins");
}

static void tick(float dt)
{
    if (!s_started) {
        return;
    }
    int ev = s_p.over ? 0 : paddle_step(&s_p, dt);
    if (ev & (PAD_EV_ME | PAD_EV_AI)) {
        hud();
    }
    if (ev & PAD_EV_OVER) {
        s_over_at = lv_tick_get();
        bool won = s_p.me >= PAD_WIN;
        static char buf[64];
        snprintf(buf, sizeof(buf), TR("%s\n%d : %d\nTap to play again"), TR(won ? "You win!" : "You lose"), s_p.me, s_p.ai);
        s_level = won ? (s_level < 2 ? s_level + 1 : 2) : 0;
        arcade_msg(&s_a, buf);
        arcade_dirty_all(&s_a);
    }
    mark_moving();
}

static void input_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    int32_t x, y;
    if (!arcade_point(&s_a, &x, &y)) {
        return;
    }
    if (s_p.over) {
        if (code == LV_EVENT_PRESSED && lv_tick_elaps(s_over_at) >= RESTART_MS) {
            reset();
        }
        return;
    }
    if (!s_started && code == LV_EVENT_PRESSED) {
        s_started = true;
        arcade_msg(&s_a, NULL);
    }
    paddle_set_me(&s_p, (float)y);
}

static void create(lv_obj_t *root)
{
    s_level = 0;
    arcade_init(&s_a, root, lv_color_hex(0x101018), draw_cb, input_cb, tick);
    reset();
}

static void destroy(void)
{
    arcade_deinit(&s_a);
}

const game_desc_t game_paddle = {
    .name = "Paddle",
    .icon = "P",
    .color = LV_COLOR_MAKE(0x64, 0xD2, 0xFF),
    .landscape = true,
    .create = create,
    .destroy = destroy,
};
