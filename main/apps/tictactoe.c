// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/tictactoe.h"

static const uint8_t k_lines[8][3] = {
    {0, 1, 2}, {3, 4, 5}, {6, 7, 8}, {0, 3, 6}, {1, 4, 7}, {2, 5, 8}, {0, 4, 8}, {2, 4, 6},
};

int ttt_winner(const int8_t b[9])
{
    for (int i = 0; i < 8; i++) {
        int8_t v = b[k_lines[i][0]];
        if (v && v == b[k_lines[i][1]] && v == b[k_lines[i][2]]) {
            return v;
        }
    }
    for (int i = 0; i < 9; i++) {
        if (!b[i]) {
            return 0;
        }
    }
    return 3;
}

// Điểm theo góc nhìn của `me`: thắng sớm điểm cao hơn, thua muộn đỡ hơn.
static int minimax(int8_t *b, int8_t me, int8_t turn, int depth, int alpha, int beta)
{
    int w = ttt_winner(b);
    if (w == me) return 10 - depth;
    if (w == 3) return 0;
    if (w) return depth - 10;
    int8_t next = (int8_t)(3 - turn);
    if (turn == me) {
        int best = -100;
        for (int i = 0; i < 9; i++) {
            if (b[i]) continue;
            b[i] = turn;
            int v = minimax(b, me, next, depth + 1, alpha, beta);
            b[i] = 0;
            if (v > best) best = v;
            if (best > alpha) alpha = best;
            if (alpha >= beta) break;
        }
        return best;
    }
    int best = 100;
    for (int i = 0; i < 9; i++) {
        if (b[i]) continue;
        b[i] = turn;
        int v = minimax(b, me, next, depth + 1, alpha, beta);
        b[i] = 0;
        if (v < best) best = v;
        if (best < beta) beta = best;
        if (alpha >= beta) break;
    }
    return best;
}

int ttt_best_move(const int8_t b_in[9], int8_t me)
{
    int8_t b[9];
    for (int i = 0; i < 9; i++) b[i] = b_in[i];
    int best = -1, best_v = -1000;
    for (int i = 0; i < 9; i++) {
        if (b[i]) continue;
        b[i] = me;
        int v = minimax(b, me, (int8_t)(3 - me), 1, -1000, 1000);
        b[i] = 0;
        if (v > best_v) {
            best_v = v;
            best = i;
        }
    }
    return best;
}
