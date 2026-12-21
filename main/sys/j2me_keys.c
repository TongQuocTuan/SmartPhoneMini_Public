// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "sys/j2me_keys.h"

#include "freertos/FreeRTOS.h"

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static j2me_key_event_t s_q[J2ME_KEYQ_LEN];
static uint8_t s_head;       // phan tu cu nhat
static uint8_t s_count;
static uint32_t s_down;      // bit theo key_index(): dang giu
static uint32_t s_lost_rel;  // nha bi tran hang doi, tra ve sau
static bool s_ptr_down;
static bool s_ptr_lost_up;   // nha con tro bi tran, tra ve sau cac phim bi tran
static int16_t s_ptr_up_x, s_ptr_up_y;

static int key_index(int code)
{
    if (code >= J2ME_KEY_NUM0 && code <= J2ME_KEY_NUM9) {
        return code - J2ME_KEY_NUM0;          // 0..9
    }
    if (code == J2ME_KEY_STAR) {
        return 10;
    }
    if (code == J2ME_KEY_POUND) {
        return 11;
    }
    if (code <= J2ME_KEY_UP && code >= J2ME_KEY_RSK) {
        return 12 + (-code - 1);              // 12..18
    }
    return -1;
}

static int index_code(int i)
{
    if (i < 10) {
        return J2ME_KEY_NUM0 + i;
    }
    if (i == 10) {
        return J2ME_KEY_STAR;
    }
    if (i == 11) {
        return J2ME_KEY_POUND;
    }
    return -(i - 12 + 1);
}

bool j2me_key_valid(int code)
{
    return key_index(code) >= 0;
}

void j2me_keys_reset(void)
{
    portENTER_CRITICAL(&s_mux);
    s_head = 0;
    s_count = 0;
    s_down = 0;
    s_lost_rel = 0;
    s_ptr_down = false;
    s_ptr_lost_up = false;
    portEXIT_CRITICAL(&s_mux);
}

// Goi khi dang giu s_mux.
static bool push_locked(int code, bool pressed)
{
    if (s_count >= J2ME_KEYQ_LEN) {
        return false;
    }
    j2me_key_event_t *e = &s_q[(s_head + s_count) % J2ME_KEYQ_LEN];
    e->code = (int16_t)code;
    e->pressed = pressed;
    e->kind = J2ME_EV_KEY;
    e->x = e->y = 0;
    s_count++;
    return true;
}

static bool push_ptr_locked(uint8_t kind, int x, int y)
{
    if (s_count >= J2ME_KEYQ_LEN) {
        return false;
    }
    j2me_key_event_t *e = &s_q[(s_head + s_count) % J2ME_KEYQ_LEN];
    e->code = 0;
    e->pressed = kind != J2ME_EV_PTR_UP;
    e->kind = kind;
    e->x = (int16_t)x;
    e->y = (int16_t)y;
    s_count++;
    return true;
}

bool j2me_key_press(int code)
{
    int i = key_index(code);
    if (i < 0) {
        return false;
    }
    bool ok = true;
    portENTER_CRITICAL(&s_mux);
    if (!(s_down & (1u << i))) {
        // Mot lan nha dang cho cua chinh phim nay phai ra truoc lan nhan moi.
        if (s_lost_rel & (1u << i)) {
            ok = false;
        } else {
            ok = push_locked(code, true);
            if (ok) {
                s_down |= 1u << i;
            }
        }
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

bool j2me_key_release(int code)
{
    int i = key_index(code);
    if (i < 0) {
        return false;
    }
    portENTER_CRITICAL(&s_mux);
    if (s_down & (1u << i)) {
        s_down &= ~(1u << i);
        if (!push_locked(code, false)) {
            s_lost_rel |= 1u << i;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    return true;
}

void j2me_keys_release_all(void)
{
    for (int i = 0; i < 19; i++) {
        j2me_key_release(index_code(i));
    }
    int16_t x, y;
    portENTER_CRITICAL(&s_mux);
    x = s_ptr_up_x;
    y = s_ptr_up_y;
    portEXIT_CRITICAL(&s_mux);
    j2me_ptr_up(x, y);
}

bool j2me_ptr_down(int x, int y)
{
    bool ok;
    portENTER_CRITICAL(&s_mux);
    if (s_ptr_down) {
        ok = true;
        portEXIT_CRITICAL(&s_mux);
        j2me_ptr_move(x, y);
        return ok;
    }
    if (s_ptr_lost_up) {
        ok = false;   // nha truoc do chua ra: khong cho nhan moi
    } else {
        ok = push_ptr_locked(J2ME_EV_PTR_DOWN, x, y);
        if (ok) {
            s_ptr_down = true;
            s_ptr_up_x = (int16_t)x;
            s_ptr_up_y = (int16_t)y;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

void j2me_ptr_move(int x, int y)
{
    portENTER_CRITICAL(&s_mux);
    if (s_ptr_down) {
        s_ptr_up_x = (int16_t)x;
        s_ptr_up_y = (int16_t)y;
        j2me_key_event_t *last = s_count ? &s_q[(s_head + s_count - 1) % J2ME_KEYQ_LEN] : NULL;
        if (last && last->kind == J2ME_EV_PTR_MOVE) {
            last->x = (int16_t)x;
            last->y = (int16_t)y;
        } else {
            (void)push_ptr_locked(J2ME_EV_PTR_MOVE, x, y);   // day: bo, lan sau gui toa do moi
        }
    }
    portEXIT_CRITICAL(&s_mux);
}

void j2me_ptr_up(int x, int y)
{
    portENTER_CRITICAL(&s_mux);
    if (s_ptr_down) {
        s_ptr_down = false;
        if (!push_ptr_locked(J2ME_EV_PTR_UP, x, y)) {
            s_ptr_lost_up = true;
            s_ptr_up_x = (int16_t)x;
            s_ptr_up_y = (int16_t)y;
        }
    }
    portEXIT_CRITICAL(&s_mux);
}

bool j2me_ptr_is_down(void)
{
    portENTER_CRITICAL(&s_mux);
    bool d = s_ptr_down;
    portEXIT_CRITICAL(&s_mux);
    return d;
}

bool j2me_key_is_down(int code)
{
    int i = key_index(code);
    if (i < 0) {
        return false;
    }
    portENTER_CRITICAL(&s_mux);
    bool d = (s_down & (1u << i)) != 0;
    portEXIT_CRITICAL(&s_mux);
    return d;
}

bool j2me_keys_pop(j2me_key_event_t *ev)
{
    bool got = false;
    portENTER_CRITICAL(&s_mux);
    if (s_count > 0) {
        *ev = s_q[s_head];
        s_head = (uint8_t)((s_head + 1) % J2ME_KEYQ_LEN);
        s_count--;
        got = true;
    } else if (s_lost_rel) {
        int i = __builtin_ctz(s_lost_rel);
        s_lost_rel &= ~(1u << i);
        ev->code = (int16_t)index_code(i);
        ev->pressed = false;
        ev->kind = J2ME_EV_KEY;
        ev->x = ev->y = 0;
        got = true;
    } else if (s_ptr_lost_up) {
        s_ptr_lost_up = false;
        ev->code = 0;
        ev->pressed = false;
        ev->kind = J2ME_EV_PTR_UP;
        ev->x = s_ptr_up_x;
        ev->y = s_ptr_up_y;
        got = true;
    }
    portEXIT_CRITICAL(&s_mux);
    return got;
}

int j2me_keys_pending(void)
{
    portENTER_CRITICAL(&s_mux);
    int n = s_count + __builtin_popcount(s_lost_rel) + (s_ptr_lost_up ? 1 : 0);
    portEXIT_CRITICAL(&s_mux);
    return n;
}
