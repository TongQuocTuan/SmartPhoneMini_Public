// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic Paddle (thuan, khong LVGL). Ban: thanh trai; may: thanh phai, bam theo bong voi toc do gioi han.
#include "apps/games/paddle.h"

#include <math.h>
#include <string.h>

#define SERVE_S     0.8f
#define SPEED_UP    1.06f      // moi lan do bong
#define SPEED_MAX   420.0f

static void clamp_pad(float *y)
{
    const float half = PAD_PH / 2.0f;
    if (*y < half) *y = half;
    if (*y > PAD_H - half) *y = PAD_H - half;
}

// Dat bong giua san, cho giao. dir: huong bay khi giao (-1 ve phia ban, +1 ve phia may).
static void serve(paddle_t *p, float dir)
{
    p->serving = true;
    p->serve_t = SERVE_S;
    p->bx = PAD_W / 2.0f;
    p->by = PAD_H / 2.0f;
    p->vx = dir;                 // chi giu dau, toc do dat luc phat bong
    p->vy = 0;
}

void paddle_new(paddle_t *p, int level)
{
    if (level < 0) level = 0;
    if (level > 2) level = 2;
    memset(p, 0, sizeof(*p));
    p->me_y = p->ai_y = PAD_H / 2.0f;
    p->speed = 200.0f + 20.0f * (float)level;
    p->ai_speed = 130.0f + 45.0f * (float)level;
    serve(p, -1.0f);
}

void paddle_set_me(paddle_t *p, float y)
{
    clamp_pad(&y);
    p->me_y = y;
}

// Do bong: goc bat theo diem cham (mep thanh -> xien nhieu), tang toc.
static void bounce(paddle_t *p, float pad_y, float dir)
{
    float off = (p->by - pad_y) / (PAD_PH / 2.0f);
    if (off < -1) off = -1;
    if (off > 1) off = 1;
    p->speed *= SPEED_UP;
    if (p->speed > SPEED_MAX) p->speed = SPEED_MAX;
    p->vx = dir * p->speed * cosf(off * 0.9f);
    p->vy = p->speed * sinf(off * 0.9f);
}

static void move_ai(paddle_t *p, float dt)
{
    // Bong ve phia may: bam theo bong; bong di xa: tu tu ve giua
    float target = p->vx > 0 && !p->serving ? p->by : PAD_H / 2.0f;
    float d = target - p->ai_y;
    float m = p->ai_speed * dt;
    if (d > m) d = m;
    if (d < -m) d = -m;
    p->ai_y += d;
    clamp_pad(&p->ai_y);
}

static int point(paddle_t *p, bool mine)
{
    int ev;
    if (mine) {
        p->me++;
        ev = PAD_EV_ME;
    } else {
        p->ai++;
        ev = PAD_EV_AI;
    }
    if (p->me >= PAD_WIN || p->ai >= PAD_WIN) {
        p->over = true;
        p->serving = false;
        return ev | PAD_EV_OVER;
    }
    serve(p, mine ? 1.0f : -1.0f);   // giao ve phia nguoi vua thua diem
    return ev;
}

int paddle_step(paddle_t *p, float dt)
{
    if (p->over) {
        return 0;
    }
    move_ai(p, dt);
    if (p->serving) {
        p->serve_t -= dt;
        if (p->serve_t <= 0) {
            p->serving = false;
            float dir = p->vx < 0 ? -1.0f : 1.0f;
            float a = ((float)((int)(p->ai_y * 7 + p->me_y * 3) % 61) - 30.0f) / 100.0f;   // -0.3..0.3 rad
            p->vx = dir * p->speed * cosf(a);
            p->vy = p->speed * sinf(a);
        }
        return 0;
    }

    int ev = 0;
    const float r = PAD_BALL / 2.0f;
    p->bx += p->vx * dt;
    p->by += p->vy * dt;
    if (p->by < r) { p->by = r; p->vy = fabsf(p->vy); }
    if (p->by > PAD_H - r) { p->by = PAD_H - r; p->vy = -fabsf(p->vy); }

    // Thanh cua ban (trai)
    if (p->vx < 0 && p->bx - r <= PAD_LX + PAD_PW && p->bx + r >= PAD_LX &&
        fabsf(p->by - p->me_y) <= PAD_PH / 2.0f + r) {
        p->bx = PAD_LX + PAD_PW + r;
        bounce(p, p->me_y, 1.0f);
        ev |= PAD_EV_HIT;
    }
    // Thanh cua may (phai)
    if (p->vx > 0 && p->bx + r >= PAD_RX && p->bx - r <= PAD_RX + PAD_PW &&
        fabsf(p->by - p->ai_y) <= PAD_PH / 2.0f + r) {
        p->bx = PAD_RX - r;
        bounce(p, p->ai_y, -1.0f);
        ev |= PAD_EV_HIT;
    }

    if (p->bx + r < 0) {
        ev |= point(p, false);
    } else if (p->bx - r > PAD_W) {
        ev |= point(p, true);
    }
    return ev;
}
