// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Brick (phá gạch), sân 320x240, thuần (không LVGL).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define BRICK_W        320
#define BRICK_H        240
#define BRICK_COLS     8
#define BRICK_ROWS     5
#define BRICK_BW       36
#define BRICK_BH       12
#define BRICK_GAP      2
#define BRICK_TOP      34
#define BRICK_LEFT     ((BRICK_W - BRICK_COLS * (BRICK_BW + BRICK_GAP) + BRICK_GAP) / 2)
#define BRICK_PAD_W    56
#define BRICK_PAD_H    8
#define BRICK_PAD_Y    222
#define BRICK_BALL_R   4

enum { BRICK_EV_BRICK = 1, BRICK_EV_LIFE = 2, BRICK_EV_LEVEL = 4, BRICK_EV_OVER = 8, BRICK_EV_PADDLE = 16 };

typedef struct {
    float px;                 // tâm thanh đỡ
    float bx, by, vx, vy;     // bóng
    bool stuck;               // bóng nằm trên thanh, chờ phóng
    uint8_t alive[BRICK_ROWS][BRICK_COLS];
    int left, lives, level;
    uint32_t score;
    bool over;
    int hit_r, hit_c;         // viên vừa vỡ (để vẽ lại), -1 nếu không
} brick_t;

void brick_new(brick_t *b);
void brick_set_paddle(brick_t *b, float x);
void brick_launch(brick_t *b);
int brick_step(brick_t *b, float dt);   // bitmask BRICK_EV_*
float brick_speed(const brick_t *b);
void brick_cell_rect(int r, int c, int *x, int *y);
