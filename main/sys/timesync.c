// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Đồng bộ giờ qua SNTP "pool.ntp.org", hỗ trợ múi giờ động và chỉnh giờ thủ công.
#include "sys/timesync.h"
#include "sys/settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>
#include "esp_log.h"
#include "esp_netif_sntp.h"

static const char *TAG = "timesync";

#define NTP_SERVER   "pool.ntp.org"
#define VALID_YEAR   2024

static bool s_sntp_started;

void timesync_apply_tz(int16_t offset_min)
{
    // POSIX TZ đảo dấu: UTC+7 -> "UTC-7", UTC-5 -> "UTC+5"
    int pos = -offset_min;
    int abs_m = pos < 0 ? -pos : pos;
    int h = abs_m / 60;
    int m = abs_m % 60;
    char tz[20];
    if (m == 0) {
        snprintf(tz, sizeof(tz), "UTC%c%d", pos < 0 ? '-' : '+', h);
    } else {
        snprintf(tz, sizeof(tz), "UTC%c%d:%02d", pos < 0 ? '-' : '+', h, m);
    }
    setenv("TZ", tz, 1);
    tzset();
    ESP_LOGI(TAG, "TZ set to %s (offset=%d min)", tz, offset_min);
}

void timesync_format_tz(int16_t offset_min, char *buf, size_t sz)
{
    if (!buf || sz == 0) return;
    if (offset_min == 0) {
        snprintf(buf, sz, "UTC");
        return;
    }
    int abs_m = offset_min < 0 ? -offset_min : offset_min;
    int h = abs_m / 60;
    int m = abs_m % 60;
    if (m == 0) {
        snprintf(buf, sz, "UTC%c%d", offset_min > 0 ? '+' : '-', h);
    } else {
        snprintf(buf, sz, "UTC%c%d:%02d", offset_min > 0 ? '+' : '-', h, m);
    }
}

void timesync_init(void)
{
    timesync_apply_tz(settings_get_tz_offset_min());
}

void timesync_on_connected(void)
{
    if (!s_sntp_started) {
        esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(NTP_SERVER);
        cfg.wait_for_sync = false;
        esp_err_t err = esp_netif_sntp_init(&cfg);
        if (err == ESP_OK) {
            s_sntp_started = true;
            ESP_LOGI(TAG, "SNTP started (%s)", NTP_SERVER);
        } else {
            ESP_LOGE(TAG, "esp_netif_sntp_init failed: %s", esp_err_to_name(err));
        }
    } else {
        esp_err_t err = esp_netif_sntp_start();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_netif_sntp_start failed: %s", esp_err_to_name(err));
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

void timesync_set_manual(int year, int mon, int mday, int hour, int min)
{
    struct tm t = {0};
    t.tm_year = year - 1900;
    t.tm_mon  = mon - 1;
    t.tm_mday = mday;
    t.tm_hour = hour;
    t.tm_min  = min;
    t.tm_sec  = 0;
    time_t epoch = mktime(&t);
    if (epoch > 0) {
        struct timeval tv = {.tv_sec = epoch, .tv_usec = 0};
        settimeofday(&tv, NULL);
        ESP_LOGI(TAG, "Manual time set: %04d-%02d-%02d %02d:%02d", year, mon, mday, hour, min);
    }
}
