// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Chup man hinh: hen gio (vd 3 s de nguoi dung chuyen sang man muon chup), chup man hien tai + lop
// tren cung (lv_layer_top: thanh trang thai, Control Center, lop phu) + lv_layer_sys, ghi BMP 24 bit
// vao /sdcard/Screenshots/scr-YYYYMMDD-HHMMSS.bmp o task nen, bao "Screenshot saved" (ui/notify).
// Ham screenshot_schedule / screenshot_pending_ms goi trong ngu canh LVGL.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCREENSHOT_DIR "/sdcard/Screenshots"

// Hen chup sau delay_ms (bo hen cu). false neu khong co the nho / dang ghi anh truoc.
bool screenshot_schedule(uint32_t delay_ms);
void screenshot_cancel(void);
// ms con lai toi luc chup; 0 neu khong hen.
uint32_t screenshot_pending_ms(void);
bool screenshot_busy(void);   // dang ghi file

// ---- Thuan ----
// "scr-YYYYMMDD-HHMMSS.bmp"
void screenshot_file_name(const struct tm *tm, char *out, size_t n);
// RGB565 -> B,G,R (mo rong bit, 0x1F -> 0xFF).
void screenshot_565_to_bgr(const uint16_t *src, uint8_t *dst, int n);
// Tron lop B,G,R,A (alpha thang) len dst B,G,R.
void screenshot_blend_bgra(uint8_t *dst, const uint8_t *bgra, int n);

#ifdef __cplusplus
}
#endif
