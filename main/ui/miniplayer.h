// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Mini player tha xuong duoi thanh trang thai (cham icon nhac) + cac phan dung chung cua UI nhac:
// the dieu khien (ten bai + Prev/Play/Next/Stop) dung o mini player va Control Center, va "hub"
// cap nhat icon thanh trang thai / mini player / the Control Center theo player.
// Moi ham goi trong ngu canh LVGL.
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void miniplayer_init(void);        // sau ctrlcenter_init(); dang ky listener player + timer 500 ms
void miniplayer_toggle(void);      // mo/dong; khong mo khi Control Center dang mo hoac dang reo bao thuc
bool miniplayer_is_open(void);
void miniplayer_refresh(void);     // cap nhat icon/the/mini ngay (UI goi sau khi doi player; listener co the bi roi)
void miniplayer_close(void);

typedef struct {
    lv_obj_t *root;
    lv_obj_t *title;
    lv_obj_t *btn[4];       // Prev, Play/Pause, Next, Stop
    lv_obj_t *play_lbl;
} miniplayer_card_t;

// Ten bai (cuon neu dai) + hang 4 nut cao btn_h; tong cao MINIPLAYER_CARD_TITLE_H + btn_h.
#define MINIPLAYER_CARD_TITLE_H 20
lv_obj_t *miniplayer_card_create(lv_obj_t *parent, int32_t w, int32_t btn_h, miniplayer_card_t *out);
void miniplayer_card_sync(miniplayer_card_t *c);

#ifdef __cplusplus
}
#endif
