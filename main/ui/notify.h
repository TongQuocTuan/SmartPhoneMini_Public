// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Thông báo: danh sách 10 mục gần nhất (RAM) + banner kính trượt xuống 3 s (trừ khi DND).
// Hàm notify_* (trừ notify_post_async) gọi trong ngữ cảnh LVGL.
#pragma once

#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NOTIFY_MAX 10

typedef struct {
    char icon[8];     // LV_SYMBOL_* (UTF-8)
    char text[64];
    time_t when;
} notify_item_t;

void notify_init(void);                                   // banner + theo dõi Wi-Fi (lv_timer 1 s)
void notify_post(const char *icon, const char *text);     // thêm đầu danh sách, bỏ cũ nhất khi đầy
void notify_post_async(const char *icon, const char *text); // từ task khác (tự lock + lv_async_call)
int notify_count(void);
const notify_item_t *notify_get(int i);                   // 0 = mới nhất; NULL nếu ngoài phạm vi
void notify_clear(void);
bool notify_dnd(void);
void notify_set_dnd(bool on);
void notify_set_listener(void (*cb)(void));               // gọi sau mỗi lần danh sách đổi

#ifdef __cplusplus
}
#endif
