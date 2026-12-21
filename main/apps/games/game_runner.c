// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Runner (ngang 320x240): cham de nhay qua chuong ngai, chay vo tan, nhanh dan. Diem = quang duong.
#include "apps/game_host.h"
#include "ui/i18n.h"

#include <stdio.h>
#include "apps/games/arcade.h"
#include "apps/games/runner.h"

#define RESTART_MS 600
#define RUN_H      240

static runner_t s_r;
static arcade_t s_a;
static int32_t s_py;               // dinh nguoi chay da ve
static int32_t s_pox[RUN_OBS];     // x chuong ngai da ve
static uint32_t s_dead_at, s_shown;

static void hud(void)
{
    uint32_t sc = runner_score(&s_r);
    if (sc != s_shown) {
        s_shown = sc;
        lv_label_set_text_fmt(s_a.hud, "%u", (unsigned)sc);
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    arcade_rect(layer, &s_a, 0, RUN_GROUND, RUN_W, RUN_H - RUN_GROUND, lv_color_hex(0x3A3A3C), 0);
    for (int i = 0; i < RUN_OBS; i++) {
        arcade_rect(layer, &s_a, (int32_t)s_r.ox[i], RUN_GROUND - s_r.oh[i], s_r.ow[i], s_r.oh[i],
                    lv_color_hex(0xFF9F0A), 3);
    }
    arcade_rect(layer, &s_a, RUN_X, (int32_t)s_r.y - RUN_PH, RUN_PW, RUN_PH,
                s_r.dead ? lv_color_hex(0xFF453A) : lv_color_hex(0x0A84FF), 5);
}

static void mark_moving(void)
{
    int32_t y = (int32_t)s_r.y - RUN_PH;
    if (y != s_py) {
        arcade_dirty(&s_a, RUN_X, s_py, RUN_PW, RUN_PH);
        arcade_dirty(&s_a, RUN_X, y, RUN_PW, RUN_PH);
        s_py = y;
    }
    for (int i = 0; i < RUN_OBS; i++) {
        int32_t x = (int32_t)s_r.ox[i];
        if (x != s_pox[i]) {
            // ow/oh toi da 21/33 px: ve lai o 24x36 phu ca kich thuoc cu khi tai sinh
            arcade_dirty(&s_a, s_pox[i], RUN_GROUND - 36, 24, 36);
            arcade_dirty(&s_a, x, RUN_GROUND - 36, 24, 36);
            s_pox[i] = x;
        }
    }
}

static void reset(void)
{
    runner_new(&s_r, lv_tick_get());
    for (int i = 0; i < RUN_OBS; i++) {
        s_pox[i] = (int32_t)s_r.ox[i];
    }
    s_py = (int32_t)s_r.y - RUN_PH;
    s_shown = 1;
    hud();
    arcade_dirty_all(&s_a);
    arcade_msg(&s_a, "Tap to jump");
}

static void tick(float dt)
{
    int ev = runner_step(&s_r, dt);
    if (ev & RUN_EV_DEAD) {
        s_dead_at = lv_tick_get();
        uint32_t sc = runner_score(&s_r);
        bool rec = game_best_submit("brunner", BEST_HIGH, sc);
        static char buf[64];
        snprintf(buf, sizeof(buf), TR("Game Over\n%u%s\nTap to play again"), (unsigned)sc, rec ? TR("  NEW BEST!") : "");
        arcade_msg(&s_a, buf);
        arcade_dirty(&s_a, RUN_X, s_py, RUN_PW, RUN_PH);   // doi mau nguoi chay
    }
    hud();
    mark_moving();
}

static void input_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_PRESSED) {
        return;
    }
    if (s_r.dead) {
        if (lv_tick_elaps(s_dead_at) >= RESTART_MS) {
            reset();
        }
        return;
    }
    if (!s_r.started) {
        arcade_msg(&s_a, NULL);
    }
    runner_jump(&s_r);
}

static void create(lv_obj_t *root)
{
    arcade_init(&s_a, root, lv_color_hex(0x101018), draw_cb, input_cb, tick);
    reset();
}

static void destroy(void)
{
    arcade_deinit(&s_a);
}

const game_desc_t game_runner = {
    .name = "Runner",
    .icon = LV_SYMBOL_SHUFFLE,
    .color = LV_COLOR_MAKE(0xFF, 0x9F, 0x0A),
    .landscape = true,
    .create = create,
    .destroy = destroy,
    .best_key = "brunner",
    .best_kind = BEST_HIGH,
    .best_fmt = "Best %u",
};
