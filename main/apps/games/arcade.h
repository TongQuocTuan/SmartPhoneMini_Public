// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Tiện ích cho game hành động: MỘT object vẽ tay (LV_EVENT_DRAW_MAIN) + lv_timer khung hình.
// Chỉ invalidate vùng đổi (arcade_dirty) — vẽ cả màn qua SPI 40 MHz tốn ~31 ms/khung.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

typedef struct {
    lv_obj_t *obj;
    lv_obj_t *msg;        // nhãn giữa màn (bắt đầu / thua), ẩn khi chơi
    lv_obj_t *hud;        // nhãn điểm góc phải trên
    lv_timer_t *timer;
    uint32_t last_tick;
    void (*tick)(float dt);
} arcade_t;

// Tạo canvas phủ kín parent (nền bg), timer 15 ms gọi tick(dt giây, ≤ 0.05).
// draw_cb: LV_EVENT_DRAW_MAIN; input_cb: nhận PRESSED/PRESSING/RELEASED/CLICKED.
void arcade_init(arcade_t *a, lv_obj_t *parent, lv_color_t bg, lv_event_cb_t draw_cb,
                 lv_event_cb_t input_cb, void (*tick)(float dt));
void arcade_deinit(arcade_t *a);   // xoá timer (object bị app_mgr xoá)
void arcade_dirty(arcade_t *a, int32_t x, int32_t y, int32_t w, int32_t h);   // toạ độ trong canvas
void arcade_dirty_all(arcade_t *a);
void arcade_msg(arcade_t *a, const char *text);   // NULL = ẩn
void arcade_rect(lv_layer_t *layer, const arcade_t *a, int32_t x, int32_t y, int32_t w, int32_t h,
                 lv_color_t c, int32_t radius);
bool arcade_point(const arcade_t *a, int32_t *x, int32_t *y);   // điểm chạm trong canvas
