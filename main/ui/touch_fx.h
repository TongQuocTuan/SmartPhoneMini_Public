// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Loc cam ung + cu chi he thong o tang doc indev (truoc LVGL):
//  - chong rung khi cham (giu diem dau trong vong vai px), bo diem nhay vot, chong nha tay gia 1 mau
//  - keo xuong tu vung tren cung (thanh trang thai + mot doan) -> mo Trung tam dieu khien,
//    khong lay mat cu cham binh thuong o vung do (nut Back van bam ngay)
//  - Trung tam dieu khien dang mo: vuot len o bat ky dau -> dong
#pragma once

#include <stdbool.h>
#include "lvgl.h"

void touch_fx_init(lv_indev_t *indev);   // sau ctrlcenter_init

typedef struct {
    uint32_t jitter_held;   // so mau rung bi giu lai
    uint32_t drop_fixed;    // so lan nha tay gia duoc noi lai
    uint32_t spikes;        // so diem nhay vot bi bo
    uint32_t pulls;         // so lan keo mo panel
    uint32_t pushes;        // so lan day dong panel
} touch_fx_stats_t;
