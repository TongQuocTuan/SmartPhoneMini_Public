// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/games/mines.h"

#include <string.h>

static uint32_t rnd(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

void mines_new(mines_t *m, uint32_t seed)
{
    memset(m, 0, sizeof(*m));
    m->seed = seed | 1u;
}

static void place(mines_t *m, int sx, int sy)
{
    int n = 0;
    while (n < MINES_COUNT) {
        int x = (int)(rnd(&m->seed) % MINES_W), y = (int)(rnd(&m->seed) % MINES_H);
        int dx = x - sx, dy = y - sy;
        if (m->mine[y][x] || (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1)) {
            continue;
        }
        m->mine[y][x] = 1;
        n++;
    }
    for (int y = 0; y < MINES_H; y++) {
        for (int x = 0; x < MINES_W; x++) {
            int c = 0;
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = x + dx, yy = y + dy;
                    if ((dx || dy) && xx >= 0 && yy >= 0 && xx < MINES_W && yy < MINES_H) {
                        c += m->mine[yy][xx];
                    }
                }
            }
            m->adj[y][x] = (uint8_t)c;
        }
    }
    m->placed = true;
}

// Mở loang các ô 0 (ngăn xếp tường minh, không đệ quy)
static void flood(mines_t *m, int x0, int y0)
{
    uint8_t stack[MINES_W * MINES_H][2];
    int sp = 0;
    stack[sp][0] = (uint8_t)x0;
    stack[sp][1] = (uint8_t)y0;
    sp++;
    while (sp) {
        sp--;
        int x = stack[sp][0], y = stack[sp][1];
        if (m->state[y][x] != MINES_HIDDEN) {
            continue;
        }
        m->state[y][x] = MINES_OPEN;
        m->opened++;
        if (m->adj[y][x]) {
            continue;
        }
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                int xx = x + dx, yy = y + dy;
                if ((dx || dy) && xx >= 0 && yy >= 0 && xx < MINES_W && yy < MINES_H &&
                    m->state[yy][xx] == MINES_HIDDEN && sp < MINES_W * MINES_H) {
                    stack[sp][0] = (uint8_t)xx;
                    stack[sp][1] = (uint8_t)yy;
                    sp++;
                }
            }
        }
    }
}

int mines_reveal(mines_t *m, int x, int y)
{
    if (m->over || x < 0 || y < 0 || x >= MINES_W || y >= MINES_H || m->state[y][x] != MINES_HIDDEN) {
        return MINES_OK;
    }
    if (!m->placed) {
        place(m, x, y);
    }
    if (m->mine[y][x]) {
        m->state[y][x] = MINES_OPEN;
        m->over = true;
        return MINES_BOOM;
    }
    flood(m, x, y);
    if (m->opened == MINES_W * MINES_H - MINES_COUNT) {
        m->over = m->won = true;
        return MINES_WIN;
    }
    return MINES_OK;
}

void mines_toggle_flag(mines_t *m, int x, int y)
{
    if (m->over || x < 0 || y < 0 || x >= MINES_W || y >= MINES_H) {
        return;
    }
    if (m->state[y][x] == MINES_HIDDEN) {
        m->state[y][x] = MINES_FLAG;
        m->flags++;
    } else if (m->state[y][x] == MINES_FLAG) {
        m->state[y][x] = MINES_HIDDEN;
        m->flags--;
    }
}
