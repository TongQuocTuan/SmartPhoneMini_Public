// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Control Center: kéo xuống từ mép trên (dải 20 px trên lv_layer_top) — ô Wi-Fi/Torch/Auto-lock/DND,
// thanh độ sáng, danh sách thông báo. Gọi trong ngữ cảnh LVGL.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void ctrlcenter_init(void);          // sau statusbar_init()
bool ctrlcenter_is_open(void);       // true khi panel đang hiện (mở hoặc đang kéo)
void ctrlcenter_open(bool animate);
void ctrlcenter_close(bool animate);
// Cu chi tu ui/touch_fx.c (phase 0 bat dau, 1 keo, 2 tha; vy = px moi lan doc cam ung)
void ctrlcenter_pull(int phase, int32_t y, int32_t vy);    // keo xuong tu mep tren: y = vi tri ngon tay
void ctrlcenter_push(int phase, int32_t dy, int32_t vy);   // day len de dong: dy = quang duong (am)
bool ctrlcenter_push_allowed(int32_t x, int32_t y);        // diem bat dau co duoc dung de dong khong
void ctrlcenter_music_sync(void);          // the nhac theo player_state (goi tu hub cua miniplayer)

#ifdef __cplusplus
}
#endif
