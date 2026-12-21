// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Runner (ngang 320x240, thuần): chạm để nhảy qua chướng ngại, chạy vô tận, nhanh dần.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define RUN_W       320
#define RUN_GROUND  200
#define RUN_X       50
#define RUN_PW      20
#define RUN_PH      24
#define RUN_OBS     4
#define RUN_GRAV    1500.0f
#define RUN_JUMP    -480.0f

enum { RUN_EV_DEAD = 1 };

typedef struct {
    float y, vy;              // đáy người chạy (y = RUN_GROUND khi chạm đất)
    float ox[RUN_OBS];        // mép trái chướng ngại
    uint8_t ow[RUN_OBS], oh[RUN_OBS];
    float speed, dist;
    bool started, dead;
    uint32_t seed;
} runner_t;

void runner_new(runner_t *r, uint32_t seed);
void runner_jump(runner_t *r);        // chỉ khi đang chạm đất
int runner_step(runner_t *r, float dt);
uint32_t runner_score(const runner_t *r);
