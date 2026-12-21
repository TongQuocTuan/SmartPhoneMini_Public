// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic "Four in a Row" 7x6 (thuần). Ô: 0 trống, 1 người, 2 máy. Hàng 0 = đáy.
#pragma once

#include <stdint.h>

#define C4_COLS 7
#define C4_ROWS 6

typedef struct {
    int8_t b[C4_ROWS][C4_COLS];
} c4_t;

int c4_drop(c4_t *g, int col, int8_t who);   // hàng rơi tới, -1 nếu cột đầy
int c4_winner(const c4_t *g);                // 1 / 2 / 3 = hoà / 0 = chưa xong
int c4_best_move(const c4_t *g, int8_t me, int depth);   // minimax alpha-beta; -1 nếu hết chỗ
