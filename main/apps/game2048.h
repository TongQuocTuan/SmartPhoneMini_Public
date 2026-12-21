// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic 2048 (thuần, không LVGL). Hướng: 0 = lên, 1 = phải, 2 = xuống, 3 = trái.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t c[4][4];   // [hàng][cột], 0 = trống
    uint32_t score;
} g2048_t;

void g2048_new(g2048_t *g, uint32_t seed);          // bàn trống + 2 ô ngẫu nhiên (90 % là 2)
bool g2048_move(g2048_t *g, int dir);               // true nếu bàn đổi; mỗi ô gộp ≤ 1 lần/lượt; không tự thêm ô
bool g2048_spawn(g2048_t *g, uint32_t rnd);         // thêm 1 ô vào chỗ trống; false nếu đầy
bool g2048_can_move(const g2048_t *g);
