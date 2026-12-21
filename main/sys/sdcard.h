// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// The nho microSD (SDMMC slot 1, FAT) mount tai SDCARD_ROOT, tu theo doi cam/rut.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SDCARD_ROOT "/sdcard"

// Tao task theo doi va thu mount lan dau (khong chan boot khi khong co the).
esp_err_t sdcard_init(void);
bool sdcard_present(void);
// Bao ve thao tac file tren /sdcard khoi unmount (the rut): begin tra false neu khong co the
// (coi nhu "No SD card"); moi begin thanh cong phai co end. Lap lai (recursive) trong cung task.
// Khong giu trong luc cho UI; sdcard_info tu lay khoa rieng, khong goi trong begin..end cua task khac.
bool sdcard_io_begin(void);
void sdcard_io_end(void);
// Tang moi lan the bi unmount: FILE* mo tu truoc do khong con dung duoc.
uint32_t sdcard_mount_gen(void);
// false neu khong co the.
bool sdcard_info(uint64_t *total, uint64_t *free_bytes);

// Callback chay trong ngu canh LVGL (lv_async_call). Toi da 8 listener.
typedef void (*sdcard_listener_t)(bool present);
void sdcard_add_listener(sdcard_listener_t cb);
void sdcard_remove_listener(sdcard_listener_t cb);

#ifdef __cplusplus
}
#endif
