// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Tic-Tac-Toe (thuần). Ô: 0 trống, 1 = X, 2 = O; chỉ số 0..8 theo hàng.
#pragma once

#include <stdint.h>

int ttt_winner(const int8_t b[9]);            // 1 = X, 2 = O, 3 = hoà, 0 = chưa xong
int ttt_best_move(const int8_t b[9], int8_t me);   // minimax đầy đủ (cắt tỉa alpha-beta); -1 nếu hết ô
