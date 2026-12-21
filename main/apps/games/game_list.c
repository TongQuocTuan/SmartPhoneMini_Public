// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Danh sách game trong app Games (thứ tự hiển thị).
#include "apps/apps.h"
#include "apps/game_host.h"

extern const game_desc_t game_brick, game_mines, game_c4, game_memory;
extern const game_desc_t game_flyer, game_runner, game_paddle, game_star;

// 3 game cũ là app_desc_t (vùng 240x256) → bọc lại
static void c2048(lv_obj_t *r) { app_2048.create(r); }
static void d2048(void) { if (app_2048.destroy) app_2048.destroy(); }
static void csnake(lv_obj_t *r) { app_snake.create(r); }
static void dsnake(void) { if (app_snake.destroy) app_snake.destroy(); }
static void cttt(lv_obj_t *r) { app_tictactoe.create(r); }
static void dttt(void) { if (app_tictactoe.destroy) app_tictactoe.destroy(); }

static const game_desc_t game_2048 = {
    .name = "2048", .icon = "2048", .color = LV_COLOR_MAKE(0xED, 0xC2, 0x2E),
    .create = c2048, .destroy = d2048, .best_key = "b2048", .best_kind = BEST_HIGH, .best_fmt = "Best %u",
};
static const game_desc_t game_snake = {
    .name = "Snake", .icon = "S", .color = LV_COLOR_MAKE(0x34, 0xC7, 0x59),
    .create = csnake, .destroy = dsnake, .best_key = "bsnake", .best_kind = BEST_HIGH, .best_fmt = "Best %u",
};
static const game_desc_t game_ttt = {
    .name = "Tic-Tac-Toe", .icon = "XO", .color = LV_COLOR_MAKE(0x0A, 0x84, 0xFF),
    .create = cttt, .destroy = dttt,
};

const game_desc_t *const game_list[] = {
    &game_brick,
    &game_star,
    &game_flyer,
    &game_runner,
    &game_paddle,
    &game_mines,
    &game_c4,
    &game_memory,
    &game_2048,
    &game_snake,
    &game_ttt,
};
const int game_list_count = (int)(sizeof(game_list) / sizeof(game_list[0]));
