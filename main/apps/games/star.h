// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Star Defense (ngang 320x240, thuần): tàu dưới đáy tự bắn, đàn quái dàn hàng đi ngang + xuống.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define STAR_W       320
#define STAR_H       240
#define STAR_SHIP_Y  216
#define STAR_SHIP_W  20
#define STAR_SHIP_H  12
#define STAR_ROWS    4
#define STAR_COLS    8
#define STAR_EW      16
#define STAR_EH      12
#define STAR_DX      26
#define STAR_DY      20
#define STAR_SHOTS   4
#define STAR_BOMBS   3
#define STAR_LINE    200     // quái xuống tới đây = thua

enum { STAR_EV_KILL = 1, STAR_EV_HIT = 2, STAR_EV_WAVE = 4, STAR_EV_OVER = 8 };

typedef struct { float x, y; bool on; } star_shot_t;

typedef struct {
    float ship_x;                       // tâm tàu
    float fx, fy, dir;                  // góc trái-trên đội hình, hướng ±1
    uint8_t alive[STAR_ROWS][STAR_COLS];
    int left, lives, wave;
    star_shot_t shot[STAR_SHOTS], bomb[STAR_BOMBS];
    float fire_t, bomb_t;
    uint32_t score, seed;
    bool over;
} star_t;

void star_new(star_t *s, uint32_t seed);
void star_set_ship(star_t *s, float x);
int star_step(star_t *s, float dt);
float star_speed(const star_t *s);
void star_enemy_pos(const star_t *s, int r, int c, float *x, float *y);
