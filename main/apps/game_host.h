// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Khung chạy game trong app Games.
// - Game dọc: trang con có tiêu đề (vùng 240x256), create(content) như app thường.
// - Game ngang: xoay màn 90° (ILI9341 xoay bằng phần cứng, LVGL tự xoay toạ độ chạm), trang toàn màn
//   320x240 nền đen, ẩn lớp top (thanh trạng thái / Control Center). Thoát: nút X góc trái, vuốt mép
//   trái, BOOT (về home), hoặc báo thức reo → xoay lại dọc.
// - destroy() của game luôn được gọi trước khi object bị xoá (pop trang hoặc đóng app).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

typedef enum { BEST_NONE, BEST_HIGH, BEST_LOW } best_kind_t;   // điểm cao tốt / số nhỏ tốt (thời gian, lượt)

typedef struct {
    const char *name;
    const char *icon;              // chữ ngắn hoặc LV_SYMBOL_*
    lv_color_t color;
    bool landscape;
    void (*create)(lv_obj_t *root);   // root: 240x256 (dọc) hoặc 320x240 (ngang)
    void (*destroy)(void);            // có thể NULL; xoá lv_timer của game
    const char *best_key;             // khoá NVS "games" (≤ 15 ký tự) hoặc NULL
    best_kind_t best_kind;
    const char *best_fmt;             // vd. "Best %u" / "Best %us"
} game_desc_t;

void game_host_launch(const game_desc_t *g);
const game_desc_t *game_host_current(void);   // game đang chạy hoặc NULL
void game_host_set_exit_cb(void (*cb)(void)); // gọi sau khi game thoát (app Games làm mới kỷ lục)

extern const game_desc_t *const game_list[];
extern const int game_list_count;

// Kỷ lục (NVS "games", u32). 0 = chưa có. submit trả về true nếu là kỷ lục mới.
uint32_t game_best_get(const char *key);
bool game_best_submit(const char *key, best_kind_t kind, uint32_t value);
