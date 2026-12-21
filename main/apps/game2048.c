// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/game2048.h"

#include <string.h>

static uint32_t xorshift(uint32_t x)
{
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x ? x : 0x9E3779B9u;
}

bool g2048_spawn(g2048_t *g, uint32_t rnd)
{
    int empty = 0;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            empty += g->c[r][c] == 0;
        }
    }
    if (!empty) {
        return false;
    }
    rnd = xorshift(rnd);
    int k = (int)(rnd % (uint32_t)empty);
    uint16_t v = ((rnd >> 8) % 10u) == 0 ? 4 : 2;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (g->c[r][c] == 0 && k-- == 0) {
                g->c[r][c] = v;
                return true;
            }
        }
    }
    return false;
}

void g2048_new(g2048_t *g, uint32_t seed)
{
    memset(g, 0, sizeof(*g));
    uint32_t r = xorshift(seed | 1u);
    g2048_spawn(g, r);
    g2048_spawn(g, xorshift(r));
}

// Đọc/ghi một "đường" 4 ô theo hướng: i = 0 là ô ở phía đích dồn tới.
static uint16_t *cell(g2048_t *g, int dir, int line, int i)
{
    switch (dir) {
    case 0: return &g->c[i][line];         // lên: dồn về hàng 0
    case 1: return &g->c[line][3 - i];     // phải: dồn về cột 3
    case 2: return &g->c[3 - i][line];     // xuống
    default: return &g->c[line][i];        // trái
    }
}

bool g2048_move(g2048_t *g, int dir)
{
    bool changed = false;
    for (int line = 0; line < 4; line++) {
        uint16_t in[4], out[4] = {0, 0, 0, 0};
        int n = 0;
        for (int i = 0; i < 4; i++) {
            uint16_t v = *cell(g, dir, line, i);
            if (v) {
                in[n++] = v;
            }
        }
        int w = 0;
        for (int i = 0; i < n; i++) {
            if (i + 1 < n && in[i] == in[i + 1]) {
                out[w] = (uint16_t)(in[i] * 2);
                g->score += out[w];
                w++;
                i++;   // ô thứ hai đã gộp; ô mới không gộp tiếp trong lượt này
            } else {
                out[w++] = in[i];
            }
        }
        for (int i = 0; i < 4; i++) {
            uint16_t *p = cell(g, dir, line, i);
            if (*p != out[i]) {
                *p = out[i];
                changed = true;
            }
        }
    }
    return changed;
}

bool g2048_can_move(const g2048_t *g)
{
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            uint16_t v = g->c[r][c];
            if (!v) return true;
            if (c < 3 && g->c[r][c + 1] == v) return true;
            if (r < 3 && g->c[r + 1][c] == v) return true;
        }
    }
    return false;
}
