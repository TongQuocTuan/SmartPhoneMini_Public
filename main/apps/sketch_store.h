// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Luu ban ve Sketch: anh RGB565 240x208 tho, toi da 8 (id 0..7).
// Tren the: /sdcard/PhoneData/sketch/sk<id>.bin; du phong noi bo /data/sk<id>.bin + chi muc NVS
// "sketch"/"ids" (nhu cu). Xem sys/sdstore.h. Ghi/xoa tu task stack RAM noi.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SKETCH_W     240
#define SKETCH_H     208
#define SKETCH_MAX   8
#define SKETCH_BYTES (SKETCH_W * SKETCH_H * 2)

// Luu duoc khong (co the hoac /data)?
bool sketch_can_save(void);
// id da luu: tren the truoc (tang dan), roi muc noi bo chua co tren the (tang dan). Khong trung.
int sketch_list(int *ids, int max);
// Co the -> ghi the (nguyen tu, doc lai) roi xoa ban noi bo; the loi / khong co -> /data.
esp_err_t sketch_save(int id, const uint16_t *px);
esp_err_t sketch_load(int id, uint16_t *px);   // ESP_ERR_INVALID_SIZE neu file khac SKETCH_BYTES
esp_err_t sketch_delete(int id);
int sketch_new_id(void);                       // id nho nhat chua dung; -1 neu da du 8 hoac khong luu duoc
// Chuyen ban ve noi bo len the (task sdstore). Tra so da chuyen; *left = con o noi bo.
int sketch_migrate(int *left, int *found);

#ifdef __cplusplus
}
#endif
