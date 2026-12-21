// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Báo thức (≤ 5, lưu NVS "clock"/"alarms") + hẹn giờ đếm ngược. Khi tới: màn sáng, lớp phủ toàn màn
// (trên màn khoá và Control Center) với Stop / Snooze, LED nháy cam 2 Hz, notify_post.
// Mọi hàm (trừ alarm_due, thuần) gọi trong ngữ cảnh LVGL.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALARM_MAX 5

typedef struct {
    uint8_t hour, min;
    bool enabled;
} alarm_t;

void alerts_init(void);
int alarm_count(void);
alarm_t alarm_get(int i);
bool alarm_add(uint8_t h, uint8_t m);       // false khi đầy; bật sẵn
void alarm_set_enabled(int i, bool on);
void alarm_remove(int i);
// Thuần: enabled, giờ:phút khớp now, và phút hiện tại (mktime/60) khác last_fired_minute.
bool alarm_due(const alarm_t *a, const struct tm *now, int64_t last_fired_minute);

void timer_start(uint32_t ms);
void timer_pause(void);
void timer_resume(void);
void timer_cancel(void);
uint32_t timer_remaining_ms(void);
bool timer_running(void);                   // đang đếm hoặc đang tạm dừng
bool timer_paused(void);

bool alerts_ringing(void);
void alerts_dismiss(void);                  // như bấm Stop

#ifdef __cplusplus
}
#endif
