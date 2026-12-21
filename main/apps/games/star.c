// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Star Defense (thuan, khong LVGL). Tau tu ban; dan quai di ngang, cham mep thi doi chieu + xuong.
#include "apps/games/star.h"

#include <string.h>

#define FORM_W      ((STAR_COLS - 1) * STAR_DX + STAR_EW)
#define FORM_TOP    28.0f
#define DROP_PX     8.0f
#define EDGE_PX     2.0f
#define SHOT_SPEED  280.0f
#define SHOT_LEN    6
#define FIRE_S      0.35f
#define BOMB_SPEED  120.0f
#define BOMB_LEN    6

static uint32_t rnd(star_t *s)
{
    s->seed = s->seed * 1664525u + 1013904223u;
    return s->seed >> 8;
}

static void new_wave(star_t *s)
{
    memset(s->alive, 1, sizeof(s->alive));
    s->left = STAR_ROWS * STAR_COLS;
    s->fx = (STAR_W - FORM_W) / 2.0f;
    int extra = s->wave - 1 > 4 ? 4 : s->wave - 1;     // dot sau bat dau thap hon
    s->fy = FORM_TOP + (float)(extra * 8);
    s->dir = 1;
    for (int i = 0; i < STAR_SHOTS; i++) s->shot[i].on = false;
    for (int i = 0; i < STAR_BOMBS; i++) s->bomb[i].on = false;
    s->bomb_t = 1.5f;
}

void star_new(star_t *s, uint32_t seed)
{
    memset(s, 0, sizeof(*s));
    s->seed = seed ? seed : 1;
    s->ship_x = STAR_W / 2.0f;
    s->lives = 3;
    s->wave = 1;
    new_wave(s);
}

void star_set_ship(star_t *s, float x)
{
    const float half = STAR_SHIP_W / 2.0f;
    if (x < half) x = half;
    if (x > STAR_W - half) x = STAR_W - half;
    s->ship_x = x;
}

float star_speed(const star_t *s)
{
    float v = 18.0f + 3.0f * (float)(STAR_ROWS * STAR_COLS - s->left) + 6.0f * (float)(s->wave - 1);
    return v > 140.0f ? 140.0f : v;
}

void star_enemy_pos(const star_t *s, int r, int c, float *x, float *y)
{
    *x = s->fx + (float)(c * STAR_DX);
    *y = s->fy + (float)(r * STAR_DY);
}

// Cot trai/phai nhat va hang duoi nhat con quai; false neu khong con.
static bool extents(const star_t *s, int *lc, int *rc, int *br)
{
    *lc = STAR_COLS; *rc = -1; *br = -1;
    for (int r = 0; r < STAR_ROWS; r++) {
        for (int c = 0; c < STAR_COLS; c++) {
            if (s->alive[r][c]) {
                if (c < *lc) *lc = c;
                if (c > *rc) *rc = c;
                if (r > *br) *br = r;
            }
        }
    }
    return *rc >= 0;
}

static void drop_bomb(star_t *s)
{
    int slot = -1;
    for (int i = 0; i < STAR_BOMBS; i++) {
        if (!s->bomb[i].on) { slot = i; break; }
    }
    if (slot < 0) {
        return;
    }
    // Chon ngau nhien mot cot con quai, tha bom tu con duoi cung
    int c0 = (int)(rnd(s) % STAR_COLS);
    for (int k = 0; k < STAR_COLS; k++) {
        int c = (c0 + k) % STAR_COLS;
        for (int r = STAR_ROWS - 1; r >= 0; r--) {
            if (s->alive[r][c]) {
                float x, y;
                star_enemy_pos(s, r, c, &x, &y);
                s->bomb[slot].on = true;
                s->bomb[slot].x = x + STAR_EW / 2.0f;
                s->bomb[slot].y = y + STAR_EH;
                return;
            }
        }
    }
}

int star_step(star_t *s, float dt)
{
    if (s->over) {
        return 0;
    }
    int ev = 0;

    // Doi hinh
    int lc, rc, br;
    if (extents(s, &lc, &rc, &br)) {
        s->fx += s->dir * star_speed(s) * dt;
        float left = s->fx + (float)(lc * STAR_DX);
        float right = s->fx + (float)(rc * STAR_DX + STAR_EW);
        if (s->dir > 0 && right > STAR_W - EDGE_PX) {
            s->fx -= right - (STAR_W - EDGE_PX);
            s->dir = -1;
            s->fy += DROP_PX;
        } else if (s->dir < 0 && left < EDGE_PX) {
            s->fx += EDGE_PX - left;
            s->dir = 1;
            s->fy += DROP_PX;
        }
        if (s->fy + (float)(br * STAR_DY + STAR_EH) >= STAR_LINE) {
            s->over = true;
            return ev | STAR_EV_OVER;
        }
    }

    // Tu ban
    s->fire_t -= dt;
    if (s->fire_t <= 0) {
        for (int i = 0; i < STAR_SHOTS; i++) {
            if (!s->shot[i].on) {
                s->shot[i].on = true;
                s->shot[i].x = s->ship_x;
                s->shot[i].y = STAR_SHIP_Y - SHOT_LEN;
                s->fire_t = FIRE_S;
                break;
            }
        }
    }

    // Dan bay len, trung quai
    for (int i = 0; i < STAR_SHOTS; i++) {
        star_shot_t *sh = &s->shot[i];
        if (!sh->on) continue;
        sh->y -= SHOT_SPEED * dt;
        if (sh->y + SHOT_LEN < 0) {
            sh->on = false;
            continue;
        }
        for (int r = STAR_ROWS - 1; r >= 0 && sh->on; r--) {
            for (int c = 0; c < STAR_COLS; c++) {
                if (!s->alive[r][c]) continue;
                float x, y;
                star_enemy_pos(s, r, c, &x, &y);
                if (sh->x + 1 >= x && sh->x - 1 <= x + STAR_EW && sh->y <= y + STAR_EH && sh->y + SHOT_LEN >= y) {
                    s->alive[r][c] = 0;
                    s->left--;
                    s->score += (uint32_t)(10 * (STAR_ROWS - r)) * (uint32_t)s->wave;
                    sh->on = false;
                    ev |= STAR_EV_KILL;
                    break;
                }
            }
        }
    }
    if (s->left == 0) {
        s->wave++;
        new_wave(s);
        return ev | STAR_EV_WAVE;
    }

    // Bom roi xuong, trung tau
    s->bomb_t -= dt;
    if (s->bomb_t <= 0) {
        drop_bomb(s);
        float base = 1.6f - 0.15f * (float)(s->wave - 1);
        if (base < 0.6f) base = 0.6f;
        s->bomb_t = base * (0.6f + (float)(rnd(s) % 80) / 100.0f);
    }
    for (int i = 0; i < STAR_BOMBS; i++) {
        star_shot_t *b = &s->bomb[i];
        if (!b->on) continue;
        b->y += BOMB_SPEED * dt;
        if (b->y > STAR_H) {
            b->on = false;
            continue;
        }
        if (b->y + BOMB_LEN >= STAR_SHIP_Y && b->y <= STAR_SHIP_Y + STAR_SHIP_H &&
            b->x >= s->ship_x - STAR_SHIP_W / 2.0f && b->x <= s->ship_x + STAR_SHIP_W / 2.0f) {
            for (int k = 0; k < STAR_BOMBS; k++) s->bomb[k].on = false;
            s->lives--;
            ev |= STAR_EV_HIT;
            if (s->lives <= 0) {
                s->over = true;
                return ev | STAR_EV_OVER;
            }
            break;
        }
    }
    return ev;
}
