// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Xem ui/touch_fx.h. Chay trong task LVGL (read_cb cua indev), duoc goi moi ~10 ms.
#include "ui/touch_fx.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "ui/ctrlcenter.h"
#include "ui/theme.h"

#define JITTER_PX     5     // cham: dich chuyen nho hon -> coi nhu dung yen
#define SPIKE_PX      90    // 1 mau nhay xa hon -> nhieu (bo 1 lan)
#define RELEASE_N     2     // can 2 mau "nha" lien tiep moi tinh la nha
#define TOP_ZONE      40    // vung bat dau keo thanh trang thai (px tu mep tren)
#define PULL_START    10    // keo xuong >= 10 px (va doc hon ngang) -> mo panel
#define PUSH_START    16    // panel mo: vuot len >= 16 px -> dong panel

typedef enum { G_NONE, G_TOP_WATCH, G_PULL, G_PUSH_WATCH, G_PUSH } gmode_t;

static struct {
    lv_indev_t *indev;
    lv_indev_read_cb_t cb;
} s_orig[2];   // toi da 2 thiet bi cham
static touch_fx_stats_t s_st;

typedef struct {
    bool down;                      // trang thai da bao cho LVGL
    lv_point_t out;                 // diem da bao
    lv_point_t anchor;              // diem dat ngon
    bool moved;                     // da vuot nguong rung
    int rel_cnt;
    int spike_cnt;
    gmode_t g;
    lv_point_t g0;                  // diem bat dau cu chi
    int32_t vy_hist[3];
    int32_t last_y;
} fx_t;
static fx_t s_fx[2];                // rieng cho tung indev
static fx_t *S;                     // indev dang doc

static void vy_push(int32_t dy)
{
    S->vy_hist[0] = S->vy_hist[1];
    S->vy_hist[1] = S->vy_hist[2];
    S->vy_hist[2] = dy;
}

static int32_t vy_avg(void)
{
    return (S->vy_hist[0] + S->vy_hist[1] + S->vy_hist[2]) / 3;
}

// Nhan cu cham ve cho cu chi he thong: huy doi tuong dang bam (khong CLICKED), LVGL thay "nha".
static void steal(lv_indev_t *indev)
{
    lv_indev_reset(indev, NULL);
}

static void fx_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    int slot = -1;
    for (int i = 0; i < 2; i++) {
        if (s_orig[i].indev == indev) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    s_orig[slot].cb(indev, data);
    S = &s_fx[slot];
    bool raw_down = data->state == LV_INDEV_STATE_PRESSED;
    lv_point_t p = data->point;

    // ---- chong nha tay gia: giu trang thai bam them RELEASE_N-1 mau
    if (!raw_down && S->down) {
        if (++S->rel_cnt < RELEASE_N) {
            raw_down = true;
            p = S->out;
        }
    } else if (raw_down && S->rel_cnt) {
        S->rel_cnt = 0;
        s_st.drop_fixed++;   // mat cham 1 mau roi cham lai: noi lien, khong thanh 2 lan bam
    }

    if (raw_down) {
        if (!S->down) {
            // ---- bat dau cham
            S->down = true;
            S->anchor = p;
            S->moved = false;
            S->spike_cnt = 0;
            S->vy_hist[0] = S->vy_hist[1] = S->vy_hist[2] = 0;
            S->last_y = p.y;
            S->g = G_NONE;
            if (ctrlcenter_is_open()) {
                if (ctrlcenter_push_allowed(p.x, p.y)) {
                    S->g = G_PUSH_WATCH;
                }
            } else if (p.y < TOP_ZONE && !lv_obj_has_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN)) {
                // Lop top an = game toan man (J2ME, game ngang): mep tren la cua game
                S->g = G_TOP_WATCH;
            }
            S->g0 = p;
        } else {
            // ---- diem nhay vot (nhieu): bo 1 mau
            if ((abs(p.x - S->out.x) > SPIKE_PX || abs(p.y - S->out.y) > SPIKE_PX) && S->spike_cnt == 0) {
                S->spike_cnt = 1;
                s_st.spikes++;
                p = S->out;
            } else {
                S->spike_cnt = 0;
            }
            // ---- chong rung: chua di xa khoi diem dat -> giu nguyen diem dat
            if (!S->moved) {
                if (abs(p.x - S->anchor.x) <= JITTER_PX && abs(p.y - S->anchor.y) <= JITTER_PX) {
                    if (p.x != S->anchor.x || p.y != S->anchor.y) {
                        s_st.jitter_held++;
                    }
                    p = S->anchor;
                } else {
                    S->moved = true;
                }
            }
        }
        vy_push(p.y - S->last_y);
        S->last_y = p.y;

        int32_t dx = p.x - S->g0.x, dy = p.y - S->g0.y;
        switch (S->g) {
        case G_TOP_WATCH:
            if (dy >= PULL_START && dy > 2 * abs(dx)) {
                steal(indev);
                S->g = G_PULL;
                s_st.pulls++;
                ctrlcenter_pull(0, p.y, 0);
            } else if (abs(dx) >= PULL_START || dy <= -PULL_START) {
                S->g = G_NONE;
            }
            break;
        case G_PUSH_WATCH:
            if (dy <= -PUSH_START && -dy > 2 * abs(dx)) {
                steal(indev);
                S->g = G_PUSH;
                s_st.pushes++;
                ctrlcenter_push(0, dy, 0);
            } else if (abs(dx) >= PUSH_START || dy >= PUSH_START) {
                S->g = G_NONE;
            }
            break;
        case G_PULL:
            ctrlcenter_pull(1, p.y, 0);
            break;
        case G_PUSH:
            ctrlcenter_push(1, dy, 0);
            break;
        default:
            break;
        }
        S->out = p;
        if (S->g == G_PULL || S->g == G_PUSH) {
            data->state = LV_INDEV_STATE_RELEASED;   // LVGL khong thay cu cham nay
        } else {
            data->state = LV_INDEV_STATE_PRESSED;
        }
        data->point = p;
        return;
    }

    // ---- nha tay
    if (S->down) {
        if (S->g == G_PULL) {
            ctrlcenter_pull(2, S->out.y, vy_avg());
        } else if (S->g == G_PUSH) {
            ctrlcenter_push(2, S->out.y - S->g0.y, vy_avg());
        }
    }
    S->down = false;
    S->g = G_NONE;
    S->rel_cnt = 0;
    data->state = LV_INDEV_STATE_RELEASED;
    data->point = S->out;
}

void touch_fx_init(lv_indev_t *indev)
{
    if (!indev || lv_indev_get_read_cb(indev) == fx_read) {
        return;
    }
    for (int i = 0; i < 2; i++) {
        if (!s_orig[i].indev || !lv_indev_get_read_cb(s_orig[i].indev)) {
            s_orig[i].indev = indev;
            memset(&s_fx[i], 0, sizeof(s_fx[i]));
            s_orig[i].cb = lv_indev_get_read_cb(indev);
            lv_indev_set_read_cb(indev, fx_read);
            break;
        }
    }
    ESP_LOGI("touch_fx", "on");
}

