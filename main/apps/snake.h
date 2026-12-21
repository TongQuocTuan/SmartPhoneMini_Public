// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Snake (thuần). Hướng: 0 = lên, 1 = phải, 2 = xuống, 3 = trái. Đầu rắn = phần tử 0.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SNAKE_W      20
#define SNAKE_H      20
#define SNAKE_MAXLEN 400

typedef struct {
    uint8_t x[SNAKE_MAXLEN], y[SNAKE_MAXLEN];
    int len;
    int dir, next_dir;
    uint8_t fx, fy;      // mồi
    bool dead;
    uint32_t score;
} snake_t;

void snake_new(snake_t *s, uint32_t seed);   // dài 3 giữa bàn, hướng phải
void snake_turn(snake_t *s, int dir);        // bỏ qua quay ngược 180°
void snake_step(snake_t *s, uint32_t rnd);   // tường/thân → dead; ăn mồi → len+1, score+1, mồi mới
