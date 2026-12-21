// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Flyer (thuan, khong LVGL). Toa do man ngang 320x240; chim co dinh x = FLY_X, cot troi sang trai.
#include "apps/games/flyer.h"

#include <string.h>

#define GAP_MIN (FLY_GAP / 2 + 16)
#define GAP_MAX (FLY_GROUND - FLY_GAP / 2 - 16)

static uint32_t rnd(flyer_t *f)
{
    f->seed = f->seed * 1664525u + 1013904223u;
    return f->seed >> 8;
}

static int new_gap(flyer_t *f)
{
    return GAP_MIN + (int)(rnd(f) % (uint32_t)(GAP_MAX - GAP_MIN + 1));
}

void flyer_new(flyer_t *f, uint32_t seed)
{
    memset(f, 0, sizeof(*f));
    f->seed = seed ? seed : 1;
    f->y = FLY_H / 2.0f;
    for (int i = 0; i < FLY_PIPES; i++) {
        f->px[i] = (float)(FLY_W + 60 + i * FLY_SPACING);
        f->gap_y[i] = new_gap(f);
    }
}

void flyer_flap(flyer_t *f)
{
    if (f->dead) {
        return;
    }
    f->started = true;
    f->vy = FLY_FLAP;
}

static float rightmost(const flyer_t *f)
{
    float m = f->px[0];
    for (int i = 1; i < FLY_PIPES; i++) {
        if (f->px[i] > m) {
            m = f->px[i];
        }
    }
    return m;
}

int flyer_step(flyer_t *f, float dt)
{
    if (f->dead || !f->started) {
        return 0;
    }
    int ev = 0;
    const float half = FLY_SIZE / 2.0f;

    f->vy += FLY_GRAV * dt;
    f->y += f->vy * dt;
    if (f->y - half < 0) {        // tran: chan lai, khong chet
        f->y = half;
        f->vy = 0;
    }

    for (int i = 0; i < FLY_PIPES; i++) {
        f->px[i] -= FLY_SPEED * dt;
        if (f->px[i] + FLY_PIPE_W < 0) {
            float nx = rightmost(f) + FLY_SPACING;
            f->px[i] = nx < FLY_W ? FLY_W : nx;
            f->gap_y[i] = new_gap(f);
            f->passed[i] = false;
        }
        if (!f->passed[i] && f->px[i] + FLY_PIPE_W < FLY_X) {
            f->passed[i] = true;
            f->score++;
            ev |= FLY_EV_SCORE;
        }
        // Va cham: hop chim (canh FLY_SIZE) giao cot ma khong nam trong khe
        if (FLY_X + half > f->px[i] && FLY_X - half < f->px[i] + FLY_PIPE_W) {
            float top = f->gap_y[i] - FLY_GAP / 2.0f, bot = f->gap_y[i] + FLY_GAP / 2.0f;
            if (f->y - half < top || f->y + half > bot) {
                f->dead = true;
                return ev | FLY_EV_DEAD;
            }
        }
    }

    if (f->y + half >= FLY_GROUND) {
        f->y = FLY_GROUND - half;
        f->vy = 0;
        f->dead = true;
        ev |= FLY_EV_DEAD;
    }
    return ev;
}
