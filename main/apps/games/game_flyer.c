// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Flyer (ngang 320x240): cham de bay len, lach qua khe cac cot. Diem = so cot da qua.
#include "apps/game_host.h"
#include "ui/i18n.h"

#include <stdio.h>
#include "apps/games/arcade.h"
#include "apps/games/flyer.h"

#define RESTART_MS 600   // sau khi thua, cho mot chut moi nhan cham choi lai (tranh cham nham)

static flyer_t s_f;
static arcade_t s_a;
static int32_t s_py;                 // y bird da ve lan truoc
static int32_t s_ppx[FLY_PIPES];     // x cot da ve lan truoc
static uint32_t s_dead_at;

static void hud(void)
{
    lv_label_set_text_fmt(s_a.hud, "%u", (unsigned)s_f.score);
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_color_t pipe = lv_color_hex(0x30D158);
    for (int i = 0; i < FLY_PIPES; i++) {
        int32_t x = (int32_t)s_f.px[i];
        int32_t top = s_f.gap_y[i] - FLY_GAP / 2, bot = s_f.gap_y[i] + FLY_GAP / 2;
        arcade_rect(layer, &s_a, x, 0, FLY_PIPE_W, top, pipe, 0);
        arcade_rect(layer, &s_a, x, bot, FLY_PIPE_W, FLY_GROUND - bot, pipe, 0);
    }
    arcade_rect(layer, &s_a, 0, FLY_GROUND, FLY_W, FLY_H - FLY_GROUND, lv_color_hex(0x8E6E3C), 0);
    arcade_rect(layer, &s_a, FLY_X - FLY_SIZE / 2, (int32_t)s_f.y - FLY_SIZE / 2, FLY_SIZE, FLY_SIZE,
                s_f.dead ? lv_color_hex(0xFF453A) : lv_color_hex(0xFFD60A), 4);
}

static void mark_moving(void)
{
    int32_t y = (int32_t)s_f.y - FLY_SIZE / 2;
    if (y != s_py) {
        arcade_dirty(&s_a, FLY_X - FLY_SIZE / 2, s_py, FLY_SIZE, FLY_SIZE);
        arcade_dirty(&s_a, FLY_X - FLY_SIZE / 2, y, FLY_SIZE, FLY_SIZE);
        s_py = y;
    }
    for (int i = 0; i < FLY_PIPES; i++) {
        int32_t x = (int32_t)s_f.px[i];
        if (x != s_ppx[i]) {
            // Cot di sang trai (hoac nhay ve ben phai khi tai sinh): ve lai ca vi tri cu va moi
            arcade_dirty(&s_a, s_ppx[i], 0, FLY_PIPE_W, FLY_GROUND);
            arcade_dirty(&s_a, x, 0, FLY_PIPE_W, FLY_GROUND);
            s_ppx[i] = x;
        }
    }
}

static void reset(void)
{
    flyer_new(&s_f, lv_tick_get());
    for (int i = 0; i < FLY_PIPES; i++) {
        s_ppx[i] = (int32_t)s_f.px[i];
    }
    s_py = (int32_t)s_f.y - FLY_SIZE / 2;
    arcade_dirty_all(&s_a);
    hud();
    arcade_msg(&s_a, "Tap to fly");
}

static void tick(float dt)
{
    int ev = flyer_step(&s_f, dt);
    if (ev & FLY_EV_SCORE) {
        hud();
    }
    if (ev & FLY_EV_DEAD) {
        s_dead_at = lv_tick_get();
        bool rec = game_best_submit("bflyer", BEST_HIGH, s_f.score);
        static char buf[64];
        snprintf(buf, sizeof(buf), TR("Game Over\n%u%s\nTap to play again"), (unsigned)s_f.score,
                 rec ? TR("  NEW BEST!") : "");
        arcade_msg(&s_a, buf);
    }
    mark_moving();
}

static void input_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_PRESSED) {
        return;
    }
    if (s_f.dead) {
        if (lv_tick_elaps(s_dead_at) >= RESTART_MS) {
            reset();
        }
        return;
    }
    if (!s_f.started) {
        arcade_msg(&s_a, NULL);
    }
    flyer_flap(&s_f);
}

static void create(lv_obj_t *root)
{
    arcade_init(&s_a, root, lv_color_hex(0x5AC8FA), draw_cb, input_cb, tick);
    reset();
}

static void destroy(void)
{
    arcade_deinit(&s_a);
}

const game_desc_t game_flyer = {
    .name = "Flyer",
    .icon = LV_SYMBOL_UP,
    .color = LV_COLOR_MAKE(0x5A, 0xC8, 0xFA),
    .landscape = true,
    .create = create,
    .destroy = destroy,
    .best_key = "bflyer",
    .best_kind = BEST_HIGH,
    .best_fmt = "Best %u",
};
