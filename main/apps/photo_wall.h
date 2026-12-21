// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Hinh nen tu anh: /data/wallpaper.bin = 240x320 RGB565 tho (153 600 byte, thu tu byte cua chip).
// Ghi flash: chi goi tu task co stack RAM noi (task LVGL, main).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PHOTO_WALL_PATH  "/data/wallpaper.bin"
#define PHOTO_WALL_BYTES (240u * 320u * 2u)

// Ghi file tam roi doi ten; ENOSPC -> storage_reclaim + thu lai 1 lan.
bool photo_wall_save(const uint16_t *px);
// px: PHOTO_WALL_BYTES. false neu khong co / sai kich thuoc.
bool photo_wall_load(uint16_t *px);
// Goi luc boot sau storage_init (ngoai khoa LVGL): neu settings chon hinh nen anh thi nap va ap dung.
void photo_wall_apply_boot(void);

#ifdef __cplusplus
}
#endif
