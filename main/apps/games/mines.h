// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic dò mìn (thuần). Mìn rải ở lần mở đầu tiên, tránh ô đó và 8 ô quanh.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MINES_W     9
#define MINES_H     9
#define MINES_COUNT 10

enum { MINES_HIDDEN = 0, MINES_OPEN = 1, MINES_FLAG = 2 };
enum { MINES_OK = 0, MINES_BOOM = 1, MINES_WIN = 2 };

typedef struct {
    uint8_t mine[MINES_H][MINES_W];   // 1 = mìn
    uint8_t adj[MINES_H][MINES_W];    // số mìn quanh
    uint8_t state[MINES_H][MINES_W];  // MINES_HIDDEN/OPEN/FLAG
    bool placed, over, won;
    int opened, flags;
    uint32_t seed;
} mines_t;

void mines_new(mines_t *m, uint32_t seed);
int mines_reveal(mines_t *m, int x, int y);   // MINES_OK / BOOM / WIN
void mines_toggle_flag(mines_t *m, int x, int y);
