// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Widget thoi tiet tren man khoa (ui/lockweather.c). Goi trong ngu canh LVGL.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// Tao widget (an cho toi khi co du lieu) trong khoi noi dung man khoa, can giua, dinh o y.
void lockweather_attach(lv_obj_t *content, int32_t y);
// Goi moi giay khi man khoa hien: tai lai neu du lieu cu, cap nhat chu / icon.
void lockweather_sync(void);
