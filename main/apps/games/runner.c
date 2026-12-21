// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Runner (thuan, khong LVGL). Nguoi chay co dinh x = RUN_X, chuong ngai troi sang trai.
#include "apps/games/runner.h"

#include <string.h>

#define RUN_SPEED0   150.0f
#define RUN_SPEEDMAX 380.0f
#define RUN_ACCEL    5.0f      // px/s moi giay
#define RUN_MARGIN   2.0f      // thu hep hop va cham cho de chiu

static uint32_t rnd(runner_t *r)
{
    r->seed = r->seed * 1664525u + 1013904223u;
    return r->seed >> 8;
}

static float farthest(const runner_t *r)
{
    float m = 0;
    for (int i = 0; i < RUN_OBS; i++) {
        if (r->ox[i] > m) {
            m = r->ox[i];
        }
    }
    return m;
}

// Dat chuong ngai i sau cai xa nhat; khoang cach toi thieu tang theo toc do (du thoi gian nhay).
static void place(runner_t *r, int i)
{
    float base = farthest(r);
    if (base < RUN_W) {
        base = RUN_W;
    }
    float gap = 130.0f + r->speed * 0.45f + (float)(rnd(r) % 140);
    r->ox[i] = base + gap;
    r->ow[i] = (uint8_t)(12 + rnd(r) % 10);
    r->oh[i] = (uint8_t)(16 + rnd(r) % 18);
}

void runner_new(runner_t *r, uint32_t seed)
{
    memset(r, 0, sizeof(*r));
    r->seed = seed ? seed : 1;
    r->y = RUN_GROUND;
    r->speed = RUN_SPEED0;
    for (int i = 0; i < RUN_OBS; i++) {
        place(r, i);
    }
}

void runner_jump(runner_t *r)
{
    if (r->dead) {
        return;
    }
    r->started = true;
    if (r->y >= RUN_GROUND && r->vy == 0) {
        r->vy = RUN_JUMP;
    }
}

uint32_t runner_score(const runner_t *r)
{
    return (uint32_t)(r->dist / 10.0f);
}

int runner_step(runner_t *r, float dt)
{
    if (r->dead || !r->started) {
        return 0;
    }
    r->dist += r->speed * dt;
    r->speed += RUN_ACCEL * dt;
    if (r->speed > RUN_SPEEDMAX) {
        r->speed = RUN_SPEEDMAX;
    }

    if (r->y < RUN_GROUND || r->vy != 0) {
        r->vy += RUN_GRAV * dt;
        r->y += r->vy * dt;
        if (r->y >= RUN_GROUND) {
            r->y = RUN_GROUND;
            r->vy = 0;
        }
    }

    for (int i = 0; i < RUN_OBS; i++) {
        r->ox[i] -= r->speed * dt;
        if (r->ox[i] + r->ow[i] < 0) {
            place(r, i);
        }
        if (RUN_X + RUN_PW - RUN_MARGIN > r->ox[i] && RUN_X + RUN_MARGIN < r->ox[i] + r->ow[i] &&
            r->y - RUN_MARGIN > RUN_GROUND - r->oh[i]) {
            r->dead = true;
            return RUN_EV_DEAD;
        }
    }
    return 0;
}
