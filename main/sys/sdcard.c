// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// The nho microSD qua SDMMC slot 1 (GPIO matrix) + FAT. Khong bao gio tu format the.
#include "sys/sdcard.h"

#include <string.h>
#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"

#define SD_CLK 38
#define SD_CMD 40
#define SD_D0  39
#define SD_D1  41
#define SD_D2  48
#define SD_D3  47

#define MAX_LISTENERS 8

static const char *TAG = "sdcard";

static sdmmc_card_t *s_card;
static volatile bool s_present;
static bool s_started;
static SemaphoreHandle_t s_mtx;     // bao ve s_card / mount / unmount
static SemaphoreHandle_t s_io;      // giu boi moi thao tac file tren /sdcard; sd_task chi unmount khi lay duoc
static bool s_warned;               // da log W 1 lan cho the doc khong duoc
static uint32_t s_retry_ms = 2000;  // chu ky thu mount lai (tang len khi the co phan hoi nhung mount loi)
static sdcard_listener_t s_listeners[MAX_LISTENERS];
static SemaphoreHandle_t s_lmtx;    // bao ve s_listeners

static void notify_async(void *arg)
{
    bool present = (arg != NULL);
    sdcard_listener_t copy[MAX_LISTENERS];
    xSemaphoreTake(s_lmtx, portMAX_DELAY);
    memcpy(copy, s_listeners, sizeof(copy));
    xSemaphoreGive(s_lmtx);
    for (int i = 0; i < MAX_LISTENERS; i++) {
        if (copy[i]) {
            copy[i](present);
        }
    }
}

static void notify_listeners(bool present)
{
    if (lvgl_port_lock(0)) {
        lv_async_call(notify_async, (void *)(intptr_t)(present ? 1 : 0));
        lvgl_port_unlock();
    }
}

static esp_err_t try_mount(int width)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = width;
    slot.clk = SD_CLK;
    slot.cmd = SD_CMD;
    slot.d0 = SD_D0;
    if (width == 4) {
        slot.d1 = SD_D1;
        slot.d2 = SD_D2;
        slot.d3 = SD_D3;
    }
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    const esp_vfs_fat_mount_config_t mc = {
        .format_if_mount_failed = false,
        .max_files = 6,
        .allocation_unit_size = 16 * 1024,
    };
    return esp_vfs_fat_sdmmc_mount(SDCARD_ROOT, &host, &slot, &mc, &s_card);
}

// Thu mount (4 bit, loi khac timeout thi thu 1 bit). Tra true neu thanh cong.
// *card_resp = true neu the co phan hoi nhung mount loi (exFAT / hong) -> khong phai "khong co the".
static bool mount_card(bool *card_resp)
{
    esp_err_t err = try_mount(4);
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
        ESP_LOGD(TAG, "4-bit mount failed (%s), try 1-bit", esp_err_to_name(err));
        err = try_mount(1);
    }
    if (err != ESP_OK) {
        s_card = NULL;
        *card_resp = (err != ESP_ERR_TIMEOUT);
        if (*card_resp && !s_warned) {
            s_warned = true;
            ESP_LOGW(TAG, "card present but cannot mount: %s (exFAT or corrupt?)", esp_err_to_name(err));
        }
        ESP_LOGD(TAG, "mount failed: %s", esp_err_to_name(err));
        return false;
    }
    s_warned = false;
    return true;
}

static volatile uint32_t s_gen;

uint32_t sdcard_mount_gen(void)
{
    return s_gen;
}

static void unmount_card(void)
{
    s_gen++;
    if (s_card) {
        esp_vfs_fat_sdcard_unmount(SDCARD_ROOT, s_card);
        s_card = NULL;
    }
}

static void sd_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_present) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            if (xSemaphoreTakeRecursive(s_io, 0) != pdTRUE) {
                continue;     // dang co thao tac file: de vong sau
            }
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            bool bad = !s_card || sdmmc_get_status(s_card) != ESP_OK;
            if (bad) {
                s_present = false;
                unmount_card();
            }
            xSemaphoreGive(s_mtx);
            xSemaphoreGiveRecursive(s_io);
            if (bad) {
                ESP_LOGI(TAG, "card removed");
                notify_listeners(false);
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(s_retry_ms));
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            bool resp = false;
            bool ok = mount_card(&resp);
            if (ok) {
                s_present = true;
            }
            s_retry_ms = (!ok && resp) ? 10000 : 2000;
            xSemaphoreGive(s_mtx);
            if (ok) {
                ESP_LOGI(TAG, "card inserted: %s", s_card->cid.name);
                notify_listeners(true);
            }
        }
    }
}

esp_err_t sdcard_init(void)
{
    if (s_started) {
        return ESP_OK;
    }
    int64_t t0 = esp_timer_get_time();
    s_mtx = xSemaphoreCreateMutex();
    s_lmtx = xSemaphoreCreateMutex();
    s_io = xSemaphoreCreateRecursiveMutex();
    if (!s_mtx || !s_lmtx || !s_io) {
        return ESP_ERR_NO_MEM;
    }
    // Khong co the: sdmmc_common/vfs_fat_sdmmc log E moi lan thu -> tat de khong spam
    esp_log_level_set("sdmmc_common", ESP_LOG_NONE);
    esp_log_level_set("sdmmc_cmd", ESP_LOG_NONE);
    esp_log_level_set("sdmmc_init", ESP_LOG_NONE);
    esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_NONE);
    esp_log_level_set("sdmmc_periph", ESP_LOG_NONE);
    esp_log_level_set("gpio", ESP_LOG_WARN);   // moi lan thu mount in dong cau hinh chan

    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool resp = false;
    s_present = mount_card(&resp);
    s_retry_ms = (!s_present && resp) ? 10000 : 2000;
    xSemaphoreGive(s_mtx);
    if (s_present) {
        ESP_LOGI(TAG, "card: %s", s_card->cid.name);
    } else {
        ESP_LOGI(TAG, "no card");
    }
    // Stack PSRAM (giu RAM noi): task chi dung SDMMC/FATFS, khong ghi flash noi
    if (xTaskCreatePinnedToCoreWithCaps(sd_task, "sdcard", 3072, NULL, 1, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    ESP_LOGI(TAG, "init %u ms", (unsigned)((esp_timer_get_time() - t0) / 1000));
    return ESP_OK;
}

bool sdcard_present(void)
{
    return s_present;
}

bool sdcard_io_begin(void)
{
    if (!s_io) {
        return false;
    }
    xSemaphoreTakeRecursive(s_io, portMAX_DELAY);
    if (!s_present) {
        xSemaphoreGiveRecursive(s_io);
        return false;
    }
    return true;
}

void sdcard_io_end(void)
{
    if (s_io) {
        xSemaphoreGiveRecursive(s_io);
    }
}

bool sdcard_info(uint64_t *total, uint64_t *free_bytes)
{
    if (!s_present || !s_mtx) {
        return false;
    }
    bool ok = false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_present) {
        uint64_t t = 0, f = 0;
        if (esp_vfs_fat_info(SDCARD_ROOT, &t, &f) == ESP_OK) {
            if (total) *total = t;
            if (free_bytes) *free_bytes = f;
            ok = true;
        }
    }
    xSemaphoreGive(s_mtx);
    return ok;
}

void sdcard_add_listener(sdcard_listener_t cb)
{
    if (!cb || !s_lmtx) {
        return;
    }
    xSemaphoreTake(s_lmtx, portMAX_DELAY);
    bool have = false;
    for (int i = 0; i < MAX_LISTENERS; i++) {
        if (s_listeners[i] == cb) have = true;
    }
    for (int i = 0; i < MAX_LISTENERS && !have; i++) {
        if (!s_listeners[i]) {
            s_listeners[i] = cb;
            have = true;
        }
    }
    xSemaphoreGive(s_lmtx);
}

void sdcard_remove_listener(sdcard_listener_t cb)
{
    if (!cb || !s_lmtx) {
        return;
    }
    xSemaphoreTake(s_lmtx, portMAX_DELAY);
    for (int i = 0; i < MAX_LISTENERS; i++) {
        if (s_listeners[i] == cb) s_listeners[i] = NULL;
    }
    xSemaphoreGive(s_lmtx);
}
