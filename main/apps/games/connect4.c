// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/games/connect4.h"

#include <stdbool.h>

int c4_drop(c4_t *g, int col, int8_t who)
{
    if (col < 0 || col >= C4_COLS) {
        return -1;
    }
    for (int r = 0; r < C4_ROWS; r++) {
        if (!g->b[r][col]) {
            g->b[r][col] = who;
            return r;
        }
    }
    return -1;
}

static void undrop(c4_t *g, int col)
{
    for (int r = C4_ROWS - 1; r >= 0; r--) {
        if (g->b[r][col]) {
            g->b[r][col] = 0;
            return;
        }
    }
}

static const int8_t k_dir[4][2] = {{0, 1}, {1, 0}, {1, 1}, {1, -1}};   // (dr, dc)

int c4_winner(const c4_t *g)
{
    bool full = true;
    for (int r = 0; r < C4_ROWS; r++) {
        for (int c = 0; c < C4_COLS; c++) {
            int8_t v = g->b[r][c];
            if (!v) {
                full = false;
                continue;
            }
            for (int d = 0; d < 4; d++) {
                int k = 1;
                for (; k < 4; k++) {
                    int rr = r + k_dir[d][0] * k, cc = c + k_dir[d][1] * k;
                    if (rr < 0 || rr >= C4_ROWS || cc < 0 || cc >= C4_COLS || g->b[rr][cc] != v) {
                        break;
                    }
                }
                if (k == 4) {
                    return v;
                }
            }
        }
    }
    return full ? 3 : 0;
}

// Điểm thế cờ cho `me`: mỗi cửa sổ 4 ô chỉ có quân một bên → điểm theo số quân; ưu tiên cột giữa.
static int evaluate(const c4_t *g, int8_t me)
{
    static const int w[5] = {0, 1, 5, 50, 1000};
    int8_t op = (int8_t)(3 - me);
    int s = 0;
    for (int r = 0; r < C4_ROWS; r++) {
        if (g->b[r][3] == me) s += 3;
        else if (g->b[r][3] == op) s -= 3;
    }
    for (int r = 0; r < C4_ROWS; r++) {
        for (int c = 0; c < C4_COLS; c++) {
            for (int d = 0; d < 4; d++) {
                int er = r + k_dir[d][0] * 3, ec = c + k_dir[d][1] * 3;
                if (er < 0 || er >= C4_ROWS || ec < 0 || ec >= C4_COLS) {
                    continue;
                }
                int mine = 0, theirs = 0;
                for (int k = 0; k < 4; k++) {
                    int8_t v = g->b[r + k_dir[d][0] * k][c + k_dir[d][1] * k];
                    mine += v == me;
                    theirs += v == op;
                }
                if (!theirs) s += w[mine];
                else if (!mine) s -= w[theirs];
            }
        }
    }
    return s;
}

static const int k_order[C4_COLS] = {3, 2, 4, 1, 5, 0, 6};

static int search(c4_t *g, int8_t me, int8_t turn, int depth, int alpha, int beta)
{
    int w = c4_winner(g);
    if (w == me) return 100000 + depth;
    if (w == 3) return 0;
    if (w) return -100000 - depth;
    if (depth == 0) return evaluate(g, me);
    bool maxing = turn == me;
    int best = maxing ? -1000000 : 1000000;
    for (int i = 0; i < C4_COLS; i++) {
        int c = k_order[i];
        if (c4_drop(g, c, turn) < 0) continue;
        int v = search(g, me, (int8_t)(3 - turn), depth - 1, alpha, beta);
        undrop(g, c);
        if (maxing) {
            if (v > best) best = v;
            if (best > alpha) alpha = best;
        } else {
            if (v < best) best = v;
            if (best < beta) beta = best;
        }
        if (alpha >= beta) break;
    }
    return best;
}

int c4_best_move(const c4_t *g_in, int8_t me, int depth)
{
    c4_t g = *g_in;
    int best = -1, best_v = -2000000;
    for (int i = 0; i < C4_COLS; i++) {
        int c = k_order[i];
        if (c4_drop(&g, c, me) < 0) continue;
        int v = search(&g, me, (int8_t)(3 - me), depth - 1, -2000000, 2000000);
        undrop(&g, c);
        if (v > best_v) {
            best_v = v;
            best = c;
        }
    }
    return best;
}
