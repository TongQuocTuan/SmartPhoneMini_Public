// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Đồng bộ giờ: TZ "ICT-7", SNTP "pool.ntp.org" qua esp_netif_sntp.
// SNTP chỉ khởi tạo khi wifi_mgr báo có IP (timesync_on_connected).
#include "sys/timesync.h"

#include <stdlib.h>
#include <time.h>
#include "esp_log.h"
#include "esp_netif_sntp.h"

static const char *TAG = "timesync";

#define TZ_STRING    "ICT-7"
#define NTP_SERVER   "pool.ntp.org"
#define VALID_YEAR   2024

static bool s_sntp_started;   // chỉ truy cập từ task event loop

void timesync_init(void)
{
    setenv("TZ", TZ_STRING, 1);
    tzset();
}

void timesync_on_connected(void)
{
    if (!s_sntp_started) {
        esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(NTP_SERVER);
        cfg.wait_for_sync = false;   // không cần semaphore; UI tự hỏi timesync_is_valid()
        esp_err_t err = esp_netif_sntp_init(&cfg);   // cfg.start = true → chạy ngay
        if (err == ESP_OK) {
            s_sntp_started = true;
            ESP_LOGI(TAG, "SNTP started (%s)", NTP_SERVER);
        } else {
            ESP_LOGE(TAG, "esp_netif_sntp_init lỗi: %s", esp_err_to_name(err));
        }
    } else {
        // Đã có IP mới (kết nối lại) → khởi động lại để đồng bộ ngay
        esp_err_t err = esp_netif_sntp_start();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_netif_sntp_start lỗi: %s", esp_err_to_name(err));
        }
    }
}

bool timesync_is_valid(void)
{
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    return tm_now.tm_year + 1900 >= VALID_YEAR;
}
