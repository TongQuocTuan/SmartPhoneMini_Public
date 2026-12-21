// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Cài đặt hệ thống lưu trong NVS (namespace "sys").
// Getter đọc bản sao trong RAM (rẻ, gọi được từ task LVGL mỗi giây).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t settings_init(void);                 // nvs_flash_init (erase+retry nếu NO_FREE_PAGES/NEW_VERSION)
uint8_t   settings_get_brightness(void);       // mặc định 80, phạm vi 5..100
void      settings_set_brightness(uint8_t pct);
uint16_t  settings_get_autolock_s(void);       // mặc định 30; 0 = Never
void      settings_set_autolock_s(uint16_t s);
uint8_t   settings_get_wallpaper(void);        // 0..3 (THEME_WALLPAPER_COUNT), 4 = anh /data/wallpaper.bin; mặc định 0
void      settings_set_wallpaper(uint8_t idx);
bool      settings_get_24h(void);              // mặc định true
void      settings_set_24h(bool on);
uint8_t   settings_get_volume(void);           // 0..100, mac dinh 60
void      settings_set_volume(uint8_t pct);
uint8_t   settings_get_lang(void);             // 0 = tieng Viet (mac dinh), 1 = English
void      settings_set_lang(uint8_t lang);
bool      settings_get_music_led(void);    // LED RGB nhay theo nhip nhac (ui/musicfx), mac dinh bat
void      settings_set_music_led(bool on);
bool      settings_get_lock_viz(void);     // pho nhac tren man khoa khi dang phat (ui/lockviz), mac dinh bat
void      settings_set_lock_viz(bool on);

#ifdef __cplusplus
}
#endif
