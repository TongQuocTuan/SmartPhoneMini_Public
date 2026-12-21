// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Danh sach game J2ME da cai. Hai noi luu (xem sys/sdstore.h):
//   the:     /sdcard/PhoneData/j2me/installed.json + <id8>.ico   (uu tien khi co the)
//   noi bo:  /data/j2me_installed.json + /data/j2me_<id8>.ico    (khi khong co the; cho chuyen len the)
// Jar cai tu /data duoc task sdstore chuyen vao /sdcard/PhoneData/j2me/ (VM chi chay jar tren the).
// install/uninstall/load/set_listener goi trong ngu canh LVGL (listener thuong la home_rebuild).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"
#include "sys/jar.h"

#ifdef __cplusplus
extern "C" {
#endif

#define J2ME_MAX_GAMES 24
#define J2ME_ICON_SZ   56

typedef struct {
    uint32_t id;
    char name[64];
    char jar_path[160];
    bool has_icon;
    bool on_card;      // muc (danh sach + icon) nam tren the
} j2me_game_t;

// Nap lai tu ca hai noi (the truoc, roi noi bo; trung id -> lay ban tren the). Giu icon da nap
// cua game con trong danh sach; goi listener (neu co) truoc khi giai phong icon cua game bi bo.
void j2me_reg_load(void);
int j2me_reg_count(void);
const j2me_game_t *j2me_reg_get(int i);
const j2me_game_t *j2me_reg_find_path(const char *jar_path);
const j2me_game_t *j2me_reg_find_id(uint32_t id);

// ESP_ERR_INVALID_STATE: da cai cung duong dan; ESP_ERR_NO_MEM: du J2ME_MAX_GAMES.
// Co the -> ghi len the; khong (hoac ghi the loi) -> noi bo. Jar o /data -> yeu cau chuyen nen.
esp_err_t j2me_reg_install(const char *jar_path, const jar_info_t *info);
// Xoa muc + file icon (khong dong vao jar). Goi listener truoc khi giai phong icon.
esp_err_t j2me_reg_uninstall(uint32_t id);
// Icon 56x56 RGB565 (nap luoi vao PSRAM, cache); NULL neu khong co.
const lv_image_dsc_t *j2me_reg_icon(uint32_t id);
void j2me_reg_set_listener(void (*cb)(void));

// Task sdstore (ngoai khoa LVGL; tu lay khoa): nap danh sach tren the neu chua nap cho lan mount nay.
void j2me_reg_card_sync(void);
// Task sdstore (stack RAM noi): chuyen game noi bo / jar o /data len the. Tra so game da chuyen.
int j2me_reg_migrate(int *left, int *found);

#ifdef __cplusplus
}
#endif
