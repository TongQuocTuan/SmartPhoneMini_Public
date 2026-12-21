// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Dữ liệu Reminders: ≤ 20 việc, lưu NVS "rem"/"items" (blob: n + n × {done, text[64]}).
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REM_MAX  20
#define REM_TEXT 64

typedef struct {
    char text[REM_TEXT];
    bool done;
} rem_item_t;

void rem_load(void);
void rem_save(void);
int rem_count(void);
rem_item_t *rem_get(int i);          // NULL nếu ngoài phạm vi
bool rem_add(const char *text);      // thêm cuối + lưu; false khi đầy hoặc toàn khoảng trắng
void rem_toggle(int i);              // + lưu
int rem_clear_done(void);            // xoá việc đã xong (giữ thứ tự) + lưu; trả số đã xoá

#ifdef __cplusplus
}
#endif
