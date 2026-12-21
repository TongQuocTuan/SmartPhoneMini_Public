// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Paddle (ngang 320x240, thuần): bạn bên trái, máy bên phải, ai đủ 7 điểm thắng.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PAD_W      320
#define PAD_H      240
#define PAD_PW     6
#define PAD_PH     44
#define PAD_LX     10
#define PAD_RX     (PAD_W - 10 - PAD_PW)
#define PAD_BALL   6
#define PAD_WIN    7

enum { PAD_EV_ME = 1, PAD_EV_AI = 2, PAD_EV_HIT = 4, PAD_EV_OVER = 8 };

typedef struct {
    float me_y, ai_y;          // tâm hai thanh
    float bx, by, vx, vy;      // tâm bóng
    float speed, ai_speed;
    int me, ai;                // điểm
    bool serving, over;
    float serve_t;
} paddle_t;

void paddle_new(paddle_t *p, int level);     // level 0..2: máy nhanh dần
void paddle_set_me(paddle_t *p, float y);
int paddle_step(paddle_t *p, float dt);
