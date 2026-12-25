// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Đồng bộ giờ qua SNTP (esp_netif_sntp), hỗ trợ múi giờ tùy chỉnh & đặt giờ thủ công.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void timesync_init(void);
bool timesync_is_valid(void);
void timesync_on_connected(void);

// Áp dụng múi giờ (phút lệch so với UTC, vd +420 = UTC+7).
void timesync_apply_tz(int16_t offset_min);

// Định dạng chuỗi dễ đọc "UTC+7", "UTC+5:30", "UTC-5", "UTC".
void timesync_format_tz(int16_t offset_min, char *buf, size_t sz);

// Đặt giờ hệ thống thủ công (khi offline, giờ theo múi giờ hiện tại).
void timesync_set_manual(int year, int mon, int mday, int hour, int min);

#ifdef __cplusplus
}
#endif
