// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/snake.h"

#include <string.h>

static const int8_t k_dx[4] = {0, 1, 0, -1};
static const int8_t k_dy[4] = {-1, 0, 1, 0};

static bool occupied(const snake_t *s, int x, int y, int upto)
{
    for (int i = 0; i < upto; i++) {
        if (s->x[i] == x && s->y[i] == y) {
            return true;
        }
    }
    return false;
}

static void place_food(snake_t *s, uint32_t rnd)
{
    int free_cells = SNAKE_W * SNAKE_H - s->len;
    if (free_cells <= 0) {
        s->fx = s->fy = 0xFF;   // bàn đầy
        return;
    }
    rnd ^= rnd << 13;
    rnd ^= rnd >> 17;
    rnd ^= rnd << 5;
    int k = (int)(rnd % (uint32_t)free_cells);
    for (int y = 0; y < SNAKE_H; y++) {
        for (int x = 0; x < SNAKE_W; x++) {
            if (!occupied(s, x, y, s->len) && k-- == 0) {
                s->fx = (uint8_t)x;
                s->fy = (uint8_t)y;
                return;
            }
        }
    }
}

void snake_new(snake_t *s, uint32_t seed)
{
    memset(s, 0, sizeof(*s));
    s->len = 3;
    for (int i = 0; i < 3; i++) {
        s->x[i] = (uint8_t)(SNAKE_W / 2 - i);
        s->y[i] = SNAKE_H / 2;
    }
    s->dir = s->next_dir = 1;
    place_food(s, seed | 1u);
}

void snake_turn(snake_t *s, int dir)
{
    if (dir < 0 || dir > 3 || (dir + 2) % 4 == s->dir) {
        return;
    }
    s->next_dir = dir;
}

void snake_step(snake_t *s, uint32_t rnd)
{
    if (s->dead) {
        return;
    }
    s->dir = s->next_dir;
    int nx = s->x[0] + k_dx[s->dir];
    int ny = s->y[0] + k_dy[s->dir];
    if (nx < 0 || ny < 0 || nx >= SNAKE_W || ny >= SNAKE_H) {
        s->dead = true;
        return;
    }
    bool eat = nx == s->fx && ny == s->fy;
    // Đuôi sẽ dời đi (nếu không ăn) → được phép đi vào ô đuôi hiện tại
    if (occupied(s, nx, ny, eat ? s->len : s->len - 1)) {
        s->dead = true;
        return;
    }
    int newlen = eat && s->len < SNAKE_MAXLEN ? s->len + 1 : s->len;
    memmove(&s->x[1], &s->x[0], (size_t)(newlen - 1));
    memmove(&s->y[1], &s->y[0], (size_t)(newlen - 1));
    s->x[0] = (uint8_t)nx;
    s->y[0] = (uint8_t)ny;
    s->len = newlen;
    if (eat) {
        s->score++;
        place_food(s, rnd);
    }
}
