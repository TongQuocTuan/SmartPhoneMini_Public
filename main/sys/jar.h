// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Doc file JAR (ZIP): manifest J2ME, trich entry, icon PNG -> RGB565.
// Doc qua fopen/fseek (central directory o cuoi file), khong nap ca jar vao RAM.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char name[64];
    char vendor[48];
    char version[16];
    char icon_path[96];
    char main_class[96];
} jar_info_t;

// ESP_ERR_NOT_FOUND: khong mo duoc / khong phai ZIP / khong co META-INF/MANIFEST.MF.
// ESP_ERR_INVALID_RESPONSE: manifest thieu MIDlet-Name hoac MIDlet-1.
esp_err_t jar_read_info(const char *jar_path, jar_info_t *out);

// Trich entry (stored hoac deflate) vao bo dem PSRAM (them 1 byte NUL cuoi, *len khong tinh);
// nguoi goi free(). Entry lon hon max_len -> ESP_ERR_INVALID_SIZE; khong co -> ESP_ERR_NOT_FOUND.
esp_err_t jar_extract(const char *jar_path, const char *entry, uint8_t **data, size_t *len, size_t max_len);

// Giai PNG, thu/phong giu ti le vao o size x size (nearest), hoa alpha len nen den,
// ghi RGB565 (little-endian native, giong LV_COLOR_FORMAT_RGB565). Loi / > 256x256 -> ESP_FAIL.
esp_err_t jar_icon_rgb565(const uint8_t *png, size_t len, uint16_t *out, int size);

#ifdef __cplusplus
}
#endif
