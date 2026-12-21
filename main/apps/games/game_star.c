// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Star Defense (ngang 320x240): keo ngon tay ngang de lai tau, tau tu ban. Ha het dan quai = dot moi.
#include "apps/game_host.h"
#include "ui/i18n.h"

#include <stdio.h>
#include "apps/games/arcade.h"
#include "apps/games/star.h"

#define RESTART_MS 600
#define SHOT_LEN   6
#define FORM_W     ((STAR_COLS - 1) * STAR_DX + STAR_EW)
#define FORM_H     ((STAR_ROWS - 1) * STAR_DY + STAR_EH)

static star_t s_s;
static arcade_t s_a;
static bool s_started;
static int32_t s_pfx, s_pfy, s_pship;
static int32_t s_pshot[STAR_SHOTS][2], s_pbomb[STAR_BOMBS][2];   // x,y da ve; y < -50 = khong co
static uint32_t s_over_at;

static const uint32_t k_row_color[STAR_ROWS] = {0xFF375F, 0xBF5AF2, 0x64D2FF, 0x30D158};

static void hud(void)
{
    lv_label_set_text_fmt(s_a.hud, "W%d   " LV_SYMBOL_PLAY " x%d   %u", s_s.wave, s_s.lives, (unsigned)s_s.score);
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    for (int r = 0; r < STAR_ROWS; r++) {
        for (int c = 0; c < STAR_COLS; c++) {
            if (s_s.alive[r][c]) {
                float x, y;
                star_enemy_pos(&s_s, r, c, &x, &y);
                arcade_rect(layer, &s_a, (int32_t)x, (int32_t)y, STAR_EW, STAR_EH, lv_color_hex(k_row_color[r]), 3);
            }
        }
    }
    for (int i = 0; i < STAR_SHOTS; i++) {
        if (s_s.shot[i].on) {
            arcade_rect(layer, &s_a, (int32_t)s_s.shot[i].x - 1, (int32_t)s_s.shot[i].y, 2, SHOT_LEN,
                        lv_color_hex(0xFFD60A), 0);
        }
    }
    for (int i = 0; i < STAR_BOMBS; i++) {
        if (s_s.bomb[i].on) {
            arcade_rect(layer, &s_a, (int32_t)s_s.bomb[i].x - 2, (int32_t)s_s.bomb[i].y, 4, 6, lv_color_hex(0xFF453A), 2);
        }
    }
    if (!s_s.over) {
        arcade_rect(layer, &s_a, (int32_t)s_s.ship_x - STAR_SHIP_W / 2, STAR_SHIP_Y, STAR_SHIP_W, STAR_SHIP_H,
                    lv_color_hex(0xE5E5EA), 3);
        arcade_rect(layer, &s_a, (int32_t)s_s.ship_x - 2, STAR_SHIP_Y - 4, 4, 4, lv_color_hex(0xE5E5EA), 0);
    }
    arcade_rect(layer, &s_a, 0, STAR_LINE, STAR_W, 1, lv_color_hex(0x3A3A3C), 0);
}

static void track(int32_t prev[2], bool on, float fx, float fy, int32_t w, int32_t h, int32_t ox)
{
    int32_t x = on ? (int32_t)fx + ox : 0, y = on ? (int32_t)fy : -100;
    if (x == prev[0] && y == prev[1]) {
        return;
    }
    if (prev[1] > -50) {
        arcade_dirty(&s_a, prev[0], prev[1], w, h);
    }
    if (on) {
        arcade_dirty(&s_a, x, y, w, h);
    }
    prev[0] = x;
    prev[1] = y;
}

static void mark_moving(void)
{
    int32_t fx = (int32_t)s_s.fx, fy = (int32_t)s_s.fy;
    if (fx != s_pfx || fy != s_pfy) {
        // Hop bao doi hinh cu + moi (doi hinh dich it px moi khung)
        int32_t x0 = fx < s_pfx ? fx : s_pfx, y0 = fy < s_pfy ? fy : s_pfy;
        int32_t x1 = (fx > s_pfx ? fx : s_pfx) + FORM_W, y1 = (fy > s_pfy ? fy : s_pfy) + FORM_H;
        arcade_dirty(&s_a, x0, y0, x1 - x0, y1 - y0);
        s_pfx = fx;
        s_pfy = fy;
    }
    for (int i = 0; i < STAR_SHOTS; i++) {
        track(s_pshot[i], s_s.shot[i].on, s_s.shot[i].x, s_s.shot[i].y, 2, SHOT_LEN, -1);
    }
    for (int i = 0; i < STAR_BOMBS; i++) {
        track(s_pbomb[i], s_s.bomb[i].on, s_s.bomb[i].x, s_s.bomb[i].y, 4, 6, -2);
    }
    int32_t sx = (int32_t)s_s.ship_x - STAR_SHIP_W / 2;
    if (sx != s_pship) {
        arcade_dirty(&s_a, s_pship, STAR_SHIP_Y - 4, STAR_SHIP_W, STAR_SHIP_H + 4);
        arcade_dirty(&s_a, sx, STAR_SHIP_Y - 4, STAR_SHIP_W, STAR_SHIP_H + 4);
        s_pship = sx;
    }
}

static void reset(void)
{
    star_new(&s_s, lv_tick_get());
    s_started = false;
    s_pfx = (int32_t)s_s.fx;
    s_pfy = (int32_t)s_s.fy;
    s_pship = (int32_t)s_s.ship_x - STAR_SHIP_W / 2;
    for (int i = 0; i < STAR_SHOTS; i++) s_pshot[i][1] = -100;
    for (int i = 0; i < STAR_BOMBS; i++) s_pbomb[i][1] = -100;
    arcade_dirty_all(&s_a);
    hud();
    arcade_msg(&s_a, "Drag to move\nShips fire on their own");
}

static void tick(float dt)
{
    if (!s_started || s_s.over) {
        return;
    }
    int ev = star_step(&s_s, dt);
    if (ev & (STAR_EV_WAVE | STAR_EV_OVER | STAR_EV_HIT)) {
        arcade_dirty_all(&s_a);   // doi hinh dat lai / tat bom / an tau
    } else if (ev & STAR_EV_KILL) {
        arcade_dirty(&s_a, (int32_t)s_s.fx, (int32_t)s_s.fy, FORM_W, FORM_H);   // xoa quai vua no ngay
    }
    if (ev & STAR_EV_OVER) {
        s_over_at = lv_tick_get();
        bool rec = game_best_submit("bstar", BEST_HIGH, s_s.score);
        static char buf[64];
        snprintf(buf, sizeof(buf), TR("Game Over\n%u%s\nTap to play again"), (unsigned)s_s.score, rec ? TR("  NEW BEST!") : "");
        arcade_msg(&s_a, buf);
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
    if (s_s.over) {
        if (code == LV_EVENT_PRESSED && lv_tick_elaps(s_over_at) >= RESTART_MS) {
            reset();
        }
        return;
    }
    if (!s_started && code == LV_EVENT_PRESSED) {
        s_started = true;
        arcade_msg(&s_a, NULL);
    }
    star_set_ship(&s_s, (float)x);
}

static void create(lv_obj_t *root)
{
    arcade_init(&s_a, root, lv_color_hex(0x05050C), draw_cb, input_cb, tick);
    reset();
}

static void destroy(void)
{
    arcade_deinit(&s_a);
}

const game_desc_t game_star = {
    .name = "Star Defense",
    .icon = LV_SYMBOL_GPS,
    .color = LV_COLOR_MAKE(0xBF, 0x5A, 0xF2),
    .landscape = true,
    .create = create,
    .destroy = destroy,
    .best_key = "bstar",
    .best_kind = BEST_HIGH,
    .best_fmt = "Best %u",
};
