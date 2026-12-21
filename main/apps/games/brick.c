// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/games/brick.h"

#include <math.h>
#include <string.h>

void brick_cell_rect(int r, int c, int *x, int *y)
{
    *x = BRICK_LEFT + c * (BRICK_BW + BRICK_GAP);
    *y = BRICK_TOP + r * (BRICK_BH + BRICK_GAP);
}

float brick_speed(const brick_t *b)
{
    float s = 170.0f + 25.0f * (float)(b->level - 1);
    return s > 320.0f ? 320.0f : s;
}

static void fill_level(brick_t *b)
{
    memset(b->alive, 1, sizeof(b->alive));
    b->left = BRICK_ROWS * BRICK_COLS;
    b->stuck = true;
    b->hit_r = b->hit_c = -1;
}

static void stick_ball(brick_t *b)
{
    b->stuck = true;
    b->vx = b->vy = 0;
    b->bx = b->px;
    b->by = BRICK_PAD_Y - BRICK_BALL_R - 1;
}

void brick_new(brick_t *b)
{
    memset(b, 0, sizeof(*b));
    b->lives = 3;
    b->level = 1;
    b->px = BRICK_W / 2;
    fill_level(b);
    stick_ball(b);
}

void brick_set_paddle(brick_t *b, float x)
{
    const float half = BRICK_PAD_W / 2.0f;
    if (x < half) x = half;
    if (x > BRICK_W - half) x = BRICK_W - half;
    b->px = x;
    if (b->stuck && !b->over) {
        b->bx = x;
    }
}

void brick_launch(brick_t *b)
{
    if (!b->stuck || b->over) {
        return;
    }
    b->stuck = false;
    float s = brick_speed(b);
    b->vx = s * 0.45f;
    b->vy = -s * 0.89f;
}

// Bóng (hình vuông cạnh 2R quanh tâm) chạm viên gạch nào thì phá, đổi hướng theo phía đi vào.
static int hit_bricks(brick_t *b, float prev_x, float prev_y)
{
    const float r = BRICK_BALL_R;
    if (b->by - r > BRICK_TOP + BRICK_ROWS * (BRICK_BH + BRICK_GAP) || b->by + r < BRICK_TOP) {
        return 0;
    }
    for (int row = 0; row < BRICK_ROWS; row++) {
        for (int col = 0; col < BRICK_COLS; col++) {
            if (!b->alive[row][col]) {
                continue;
            }
            int x, y;
            brick_cell_rect(row, col, &x, &y);
            if (b->bx + r < x || b->bx - r > x + BRICK_BW || b->by + r < y || b->by - r > y + BRICK_BH) {
                continue;
            }
            b->alive[row][col] = 0;
            b->left--;
            b->score += (uint32_t)(10 * (BRICK_ROWS - row));
            b->hit_r = row;
            b->hit_c = col;
            bool was_beside = prev_x + r <= x || prev_x - r >= x + BRICK_BW;
            if (was_beside) {
                b->vx = -b->vx;
            } else {
                b->vy = -b->vy;
            }
            (void)prev_y;
            return BRICK_EV_BRICK;
        }
    }
    return 0;
}

int brick_step(brick_t *b, float dt)
{
    if (b->over || b->stuck) {
        return 0;
    }
    int ev = 0;
    const float r = BRICK_BALL_R;
    float dist = sqrtf(b->vx * b->vx + b->vy * b->vy) * dt;
    int n = (int)(dist / 3.0f) + 1;   // bước nhỏ ≤ 3 px: không xuyên gạch
    float h = dt / (float)n;
    for (int i = 0; i < n; i++) {
        float px = b->bx, py = b->by;
        b->bx += b->vx * h;
        b->by += b->vy * h;
        if (b->bx < r) { b->bx = r; b->vx = fabsf(b->vx); }
        if (b->bx > BRICK_W - r) { b->bx = BRICK_W - r; b->vx = -fabsf(b->vx); }
        if (b->by < r) { b->by = r; b->vy = fabsf(b->vy); }

        // Thanh đỡ: góc bật theo vị trí chạm (mép → xiên nhiều)
        if (b->vy > 0 && b->by + r >= BRICK_PAD_Y && py + r <= BRICK_PAD_Y + BRICK_PAD_H &&
            b->bx >= b->px - BRICK_PAD_W / 2.0f - r && b->bx <= b->px + BRICK_PAD_W / 2.0f + r) {
            float off = (b->bx - b->px) / (BRICK_PAD_W / 2.0f);
            if (off < -1) off = -1;
            if (off > 1) off = 1;
            float s = brick_speed(b);
            b->vx = s * 0.8f * off;
            b->vy = -sqrtf(s * s - b->vx * b->vx);
            b->by = BRICK_PAD_Y - r;
            ev |= BRICK_EV_PADDLE;
        }

        int hit = hit_bricks(b, px, py);
        if (hit) {
            ev |= hit;
            if (b->left == 0) {
                b->level++;
                fill_level(b);
                stick_ball(b);
                return ev | BRICK_EV_LEVEL;
            }
        }

        if (b->by - r > BRICK_H) {
            b->lives--;
            ev |= BRICK_EV_LIFE;
            if (b->lives <= 0) {
                b->over = true;
                return ev | BRICK_EV_OVER;
            }
            stick_ball(b);
            return ev;
        }
    }
    return ev;
}
