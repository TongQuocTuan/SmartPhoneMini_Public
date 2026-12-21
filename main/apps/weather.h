// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Du lieu thoi tiet dung chung (cache cua app Weather, Open-Meteo) cho widget man khoa.
// Moi ham goi trong ngu canh LVGL (task LVGL hoac dang giu lvgl_port_lock).
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int temp;        // do C hien tai
    int code;        // ma WMO
    bool has_hilo;
    int tmax, tmin;  // hom nay
} weather_now_t;

// false neu chua co du lieu. age_ms (tuy chon) = tuoi du lieu.
bool weather_get_now(weather_now_t *out, uint32_t *age_ms);
// Tai lai neu du lieu cu hon max_age_ms, co Wi-Fi va khong vua thu that bai (< 2 phut).
void weather_refresh(uint32_t max_age_ms);
// Tang moi lan co du lieu moi.
uint32_t weather_version(void);
// "Clear", "Rain"... (tieng Anh; nhan label tu dich)
const char *weather_text(int code);
