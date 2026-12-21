// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/photo_wall.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "sys/settings.h"
#include "sys/storage.h"
#include "ui/theme.h"

#define TMP_PATH "/data/wallpaper.tmp"

static const char *TAG = "photo_wall";

static bool write_once(const uint16_t *px, int *err_no)
{
    FILE *f = fopen(TMP_PATH, "wb");
    if (!f) {
        *err_no = errno;
        return false;
    }
    size_t w = fwrite(px, 1, PHOTO_WALL_BYTES, f);
    *err_no = errno;
    if (fclose(f) != 0) {
        w = 0;
        *err_no = errno;
    }
    if (w != PHOTO_WALL_BYTES) {
        remove(TMP_PATH);
        return false;
    }
    return true;
}

bool photo_wall_save(const uint16_t *px)
{
    if (!px || !storage_ready()) {
        return false;
    }
    int e = 0;
    bool ok = write_once(px, &e);
    if (!ok) {
        // SPIFFS co the bao day gia (trang da xoa chua thu gom): thu gom roi thu lai 1 lan
        ESP_LOGW(TAG, "write failed (errno %d), reclaim + retry", e);
        storage_reclaim(PHOTO_WALL_BYTES * 2);
        ok = write_once(px, &e);
    }
    if (!ok) {
        ESP_LOGE(TAG, "save failed (errno %d)", e);
        return false;
    }
    // SPIFFS khong doi ten de len file da co -> xoa file cu truoc (file tam da du lieu day du)
    remove(PHOTO_WALL_PATH);
    if (rename(TMP_PATH, PHOTO_WALL_PATH) != 0) {
        ESP_LOGE(TAG, "rename failed");
        remove(TMP_PATH);
        return false;
    }
    return true;
}

bool photo_wall_load(uint16_t *px)
{
    if (!px || !storage_ready()) {
        return false;
    }
    struct stat st;
    if (stat(PHOTO_WALL_PATH, &st) != 0 || st.st_size != (off_t)PHOTO_WALL_BYTES) {
        return false;
    }
    FILE *f = fopen(PHOTO_WALL_PATH, "rb");
    if (!f) {
        return false;
    }
    size_t r = fread(px, 1, PHOTO_WALL_BYTES, f);
    fclose(f);
    return r == PHOTO_WALL_BYTES;
}

void photo_wall_apply_boot(void)
{
    if (settings_get_wallpaper() != THEME_WALLPAPER_PHOTO) {
        return;
    }
    uint16_t *px = heap_caps_malloc(PHOTO_WALL_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!px) {
        return;
    }
    if (photo_wall_load(px)) {
        if (lvgl_port_lock(0)) {
            theme_set_wallpaper_pixels(px);
            lvgl_port_unlock();
        }
    } else {
        ESP_LOGW(TAG, "wallpaper.bin missing, keep default");
    }
    free(px);
}
