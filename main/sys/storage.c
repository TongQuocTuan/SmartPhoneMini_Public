// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// SPIFFS "/data" trên phân vùng "storage".
#include "sys/storage.h"

#include "esp_log.h"
#include "esp_spiffs.h"

static const char *TAG = "storage";
static volatile bool s_ready;

esp_err_t storage_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    const esp_vfs_spiffs_conf_t conf = {
        .base_path = STORAGE_ROOT,
        .partition_label = "storage",
        .max_files = 4,
        .format_if_mount_failed = true,
    };
    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mount lỗi: %s", esp_err_to_name(err));
        return err;
    }
    size_t total = 0, used = 0;
    esp_spiffs_info(conf.partition_label, &total, &used);
    ESP_LOGI(TAG, "SPIFFS %s: %u/%u KB", STORAGE_ROOT, (unsigned)(used / 1024), (unsigned)(total / 1024));
    s_ready = true;
    return ESP_OK;
}

bool storage_ready(void)
{
    return s_ready;
}

esp_err_t storage_reclaim(size_t bytes)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    /* SPIFFS can report ENOSPC while almost empty when every block holds
     * deleted pages; an explicit GC frees them. NOT_FINISHED still means
     * some blocks were reclaimed. */
    /* IDF logs a partial GC as an error ("SPIFFS_gc failed"); it is not one here. */
    esp_log_level_set("SPIFFS", ESP_LOG_NONE);
    esp_err_t err = esp_spiffs_gc("storage", bytes);
    esp_log_level_set("SPIFFS", ESP_LOG_WARN);
    ESP_LOGW(TAG, "gc %u bytes: %s", (unsigned)bytes, esp_err_to_name(err));
    return (err == ESP_OK || err == ESP_ERR_NOT_FINISHED) ? ESP_OK : err;
}
