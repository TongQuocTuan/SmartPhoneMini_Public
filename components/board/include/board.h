// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "lvgl.h"
#include "board_pins.h"

#ifdef __cplusplus
extern "C" {
#endif

// Khởi tạo I2C, LCD, touch, LVGL port, đèn nền 100%, LED, nút, ADC.
esp_err_t board_init(void);

// Display LVGL (dùng lvgl_port_lock/unlock khi gọi API LVGL).
lv_display_t *board_display(void);
lv_indev_t *board_touch_indev(void);   // cam ung FT6336 (LVGL pointer)

// Bus I2C dùng chung cho các component khác (không tạo bus thứ hai).
i2c_master_bus_handle_t board_i2c_bus(void);

// Đèn nền 0..100% (LEDC 5 kHz, 10-bit, kênh 0).
void board_backlight_set(uint8_t percent);

// LED RGB WS2812.
void board_rgb_set(uint8_t r, uint8_t g, uint8_t b);

// true khi nút BOOT đang nhấn.
bool board_boot_pressed(void);

// Da diem (toi da `max`, <= 2): toa do tho cua panel (doc 240x320, chua xoay), cap nhat moi lan LVGL doc cam
// ung. Goi tu task LVGL. Tra so ngon dang cham.
int board_touch_points(int16_t *x, int16_t *y, int max);

// Điện áp pin (mV), -1 nếu lỗi.
int board_battery_mv(void);

// Phần trăm pin 0..100 (nội suy bảng Li-Po), -1 nếu lỗi đo.
int board_battery_percent(void);

#ifdef __cplusplus
}
#endif
