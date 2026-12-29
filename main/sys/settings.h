// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Cài đặt hệ thống lưu trong NVS (namespace "sys").
// Getter đọc bản sao trong RAM (rẻ, gọi được từ task LVGL mỗi giây).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t settings_init(void);
uint8_t   settings_get_brightness(void);       // mặc định 80, phạm vi 5..100
void      settings_set_brightness(uint8_t pct);
uint16_t  settings_get_autolock_s(void);       // mặc định 30; 0 = Never
void      settings_set_autolock_s(uint16_t s);
uint8_t   settings_get_palette(void);          // 0..3 (Nothing Red, TE Orange, Amber, Paper)
void      settings_set_palette(uint8_t idx);
bool      settings_get_24h(void);              // mặc định true
void      settings_set_24h(bool on);
int16_t   settings_get_tz_offset_min(void);    // mặc định +420 (UTC+7), phạm vi -720..+840
void      settings_set_tz_offset_min(int16_t offset_min);
uint8_t   settings_get_volume(void);           // 0..100, mặc định 50
void      settings_set_volume(uint8_t pct);
uint8_t   settings_get_lang(void);             // 0 = Tiếng Việt (mặc định), 1 = English
void      settings_set_lang(uint8_t lang);

#ifdef __cplusplus
}
#endif
