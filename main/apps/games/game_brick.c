// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Brick (ngang 320x240): kéo ngón tay để di thanh đỡ, nhả tay để phóng bóng. 3 mạng, qua màn tăng tốc.
#include "apps/game_host.h"
#include "ui/i18n.h"

#include <stdio.h>
#include "apps/games/arcade.h"
#include "apps/games/brick.h"

static brick_t s_b;
static arcade_t s_a;
static int32_t s_pbx, s_pby, s_ppx;   // vị trí đã vẽ lần trước (để xoá)

static const uint32_t k_row_color[BRICK_ROWS] = {0xFF453A, 0xFF9F0A, 0xFFD60A, 0x30D158, 0x0A84FF};

static void hud(void)
{
    lv_label_set_text_fmt(s_a.hud, "Lv %d   " LV_SYMBOL_PLAY " x%d   %u", s_b.level, s_b.lives,
                          (unsigned)s_b.score);
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    for (int r = 0; r < BRICK_ROWS; r++) {
        for (int c = 0; c < BRICK_COLS; c++) {
            if (s_b.alive[r][c]) {
                int x, y;
                brick_cell_rect(r, c, &x, &y);
                arcade_rect(layer, &s_a, x, y, BRICK_BW, BRICK_BH, lv_color_hex(k_row_color[r]), 3);
            }
        }
    }
    arcade_rect(layer, &s_a, (int32_t)s_b.px - BRICK_PAD_W / 2, BRICK_PAD_Y, BRICK_PAD_W, BRICK_PAD_H,
                lv_color_hex(0xE5E5EA), 4);
    arcade_rect(layer, &s_a, (int32_t)s_b.bx - BRICK_BALL_R, (int32_t)s_b.by - BRICK_BALL_R,
                BRICK_BALL_R * 2, BRICK_BALL_R * 2, lv_color_white(), LV_RADIUS_CIRCLE);
}

// Đánh dấu vùng cũ + mới của bóng và thanh đỡ
static void mark_moving(void)
{
    int32_t bx = (int32_t)s_b.bx - BRICK_BALL_R, by = (int32_t)s_b.by - BRICK_BALL_R;
    int32_t px = (int32_t)s_b.px - BRICK_PAD_W / 2;
    if (bx != s_pbx || by != s_pby) {
        arcade_dirty(&s_a, s_pbx, s_pby, BRICK_BALL_R * 2, BRICK_BALL_R * 2);
        arcade_dirty(&s_a, bx, by, BRICK_BALL_R * 2, BRICK_BALL_R * 2);
    }
    if (px != s_ppx) {
        arcade_dirty(&s_a, s_ppx, BRICK_PAD_Y, BRICK_PAD_W, BRICK_PAD_H);
        arcade_dirty(&s_a, px, BRICK_PAD_Y, BRICK_PAD_W, BRICK_PAD_H);
    }
    s_pbx = bx;
    s_pby = by;
    s_ppx = px;
}

static void game_over(void)
{
    bool rec = game_best_submit("bbrick", BEST_HIGH, s_b.score);
    static char buf[64];
    snprintf(buf, sizeof(buf), TR("Game Over\n%u%s\nTap to play again"), (unsigned)s_b.score,
             rec ? TR("  NEW BEST!") : "");
    arcade_msg(&s_a, buf);
}

static void tick(float dt)
{
    int ev = brick_step(&s_b, dt);
    if (ev & BRICK_EV_BRICK && s_b.hit_r >= 0) {
        int x, y;
        brick_cell_rect(s_b.hit_r, s_b.hit_c, &x, &y);
        arcade_dirty(&s_a, x, y, BRICK_BW, BRICK_BH);
        s_b.hit_r = -1;
    }
    if (ev & BRICK_EV_LEVEL) {
        arcade_dirty_all(&s_a);
        arcade_msg(&s_a, "Level clear!\nRelease to launch");
    }
    if (ev & BRICK_EV_OVER) {
        game_over();
    } else if (ev & BRICK_EV_LIFE) {
        arcade_msg(&s_a, "Release to launch");
    }
    if (ev) {
        hud();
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
    if (code == LV_EVENT_RELEASED) {
        if (s_b.over) {
            brick_new(&s_b);
            arcade_dirty_all(&s_a);
            arcade_msg(&s_a, "Release to launch");
            hud();
            return;
        }
        if (s_b.stuck) {
            arcade_msg(&s_a, NULL);
            brick_launch(&s_b);
        }
        return;
    }
    if (!s_b.over) {
        brick_set_paddle(&s_b, (float)x);
    }
}

static void create(lv_obj_t *root)
{
    brick_new(&s_b);
    arcade_init(&s_a, root, lv_color_hex(0x101018), draw_cb, input_cb, tick);
    s_pbx = s_pby = s_ppx = 0;
    hud();
    arcade_msg(&s_a, "Drag to move\nRelease to launch");
}

static void destroy(void)
{
    arcade_deinit(&s_a);
}

const game_desc_t game_brick = {
    .name = "Brick",
    .icon = "B",
    .color = LV_COLOR_MAKE(0xFF, 0x45, 0x3A),
    .landscape = true,
    .create = create,
    .destroy = destroy,
    .best_key = "bbrick",
    .best_kind = BEST_HIGH,
    .best_fmt = "Best %u",
};
