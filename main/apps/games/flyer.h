// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Flyer (ngang 320x240, thuần): chạm để bay lên, lách qua khe các cột.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define FLY_W       320
#define FLY_H       240
#define FLY_GROUND  224
#define FLY_X       80
#define FLY_SIZE    14
#define FLY_PIPES   3
#define FLY_PIPE_W  40
#define FLY_GAP     84
#define FLY_SPACING 140
#define FLY_SPEED   110.0f
#define FLY_GRAV    900.0f
#define FLY_FLAP    -270.0f

enum { FLY_EV_SCORE = 1, FLY_EV_DEAD = 2 };

typedef struct {
    float y, vy;
    float px[FLY_PIPES];      // mép trái cột
    int gap_y[FLY_PIPES];     // tâm khe
    bool passed[FLY_PIPES];
    bool started, dead;
    uint32_t score, seed;
} flyer_t;

void flyer_new(flyer_t *f, uint32_t seed);
void flyer_flap(flyer_t *f);
int flyer_step(flyer_t *f, float dt);
