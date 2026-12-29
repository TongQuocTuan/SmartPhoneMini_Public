// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Cài đặt hệ thống: độ sáng, tự khóa, bảng màu, múi giờ, âm lượng, ngôn ngữ. NVS namespace "sys".
#include "sys/settings.h"

#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings";

#define NS               "sys"
#define KEY_BRIGHT       "bright"
#define KEY_AUTOLOCK     "autolock"
#define KEY_PALETTE      "pal"
#define KEY_24H          "h24"
#define KEY_TZ_MIN       "tzm"
#define KEY_VOL          "vol"
#define KEY_LANG         "lang"

#define BRIGHT_DEFAULT   80
#define BRIGHT_MIN       5
#define BRIGHT_MAX       100
#define AUTOLOCK_DEFAULT 30
#define AUTOLOCK_MAX     3600
#define PALETTE_MAX      3
#define TZ_DEFAULT_MIN   420     // UTC+7 (Vietnam)
#define TZ_MIN_OFFSET    (-720)  // UTC-12
#define TZ_MAX_OFFSET    840     // UTC+14
#define VOL_DEFAULT      50

static volatile uint8_t  s_bright   = BRIGHT_DEFAULT;
static volatile uint16_t s_autolock = AUTOLOCK_DEFAULT;
static volatile uint8_t  s_palette  = 0;
static volatile bool     s_24h      = true;
static volatile int16_t  s_tz_min   = TZ_DEFAULT_MIN;
static volatile uint8_t  s_vol      = VOL_DEFAULT;
static volatile uint8_t  s_lang     = 0;
static SemaphoreHandle_t s_mtx;
static bool s_ready;

static uint8_t clamp_bright(uint32_t v)
{
    if (v < BRIGHT_MIN) return BRIGHT_MIN;
    if (v > BRIGHT_MAX) return BRIGHT_MAX;
    return (uint8_t)v;
}

static uint16_t clamp_autolock(uint32_t v)
{
    return v > AUTOLOCK_MAX ? AUTOLOCK_MAX : (uint16_t)v;
}

static int16_t clamp_tz(int32_t v)
{
    if (v < TZ_MIN_OFFSET) return TZ_MIN_OFFSET;
    if (v > TZ_MAX_OFFSET) return TZ_MAX_OFFSET;
    return (int16_t)v;
}

esp_err_t settings_init(void)
{
    if (s_ready) return ESP_OK;

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS reset (%s)", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init failed: %s", esp_err_to_name(err));
        return err;
    }

    if (!s_mtx) {
        s_mtx = xSemaphoreCreateMutex();
        if (!s_mtx) return ESP_ERR_NO_MEM;
    }

    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t b;
        uint16_t a;
        int16_t tz;
        if (nvs_get_u8(h, KEY_BRIGHT, &b) == ESP_OK) s_bright = clamp_bright(b);
        if (nvs_get_u16(h, KEY_AUTOLOCK, &a) == ESP_OK) s_autolock = clamp_autolock(a);
        if (nvs_get_u8(h, KEY_PALETTE, &b) == ESP_OK && b <= PALETTE_MAX) s_palette = b;
        if (nvs_get_u8(h, KEY_24H, &b) == ESP_OK) s_24h = b != 0;
        if (nvs_get_i16(h, KEY_TZ_MIN, &tz) == ESP_OK) s_tz_min = clamp_tz(tz);
        if (nvs_get_u8(h, KEY_VOL, &b) == ESP_OK && b <= 100) s_vol = b;
        if (nvs_get_u8(h, KEY_LANG, &b) == ESP_OK && b <= 1) s_lang = b;
        nvs_close(h);
    }
    s_ready = true;
    ESP_LOGI(TAG, "bright=%u lock=%us pal=%u tz=%d", s_bright, s_autolock, s_palette, s_tz_min);
    return ESP_OK;
}

typedef enum { VAL_U8, VAL_U16, VAL_I16 } val_kind_t;

static void save_value(const char *key, int32_t v, val_kind_t kind)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        if (kind == VAL_U8) err = nvs_set_u8(h, key, (uint8_t)v);
        else if (kind == VAL_U16) err = nvs_set_u16(h, key, (uint16_t)v);
        else err = nvs_set_i16(h, key, (int16_t)v);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    xSemaphoreGive(s_mtx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save %s failed: %s", key, esp_err_to_name(err));
    }
}

uint8_t settings_get_brightness(void) { return s_bright; }
void settings_set_brightness(uint8_t pct)
{
    uint8_t v = clamp_bright(pct);
    if (v == s_bright && s_ready) return;
    s_bright = v;
    save_value(KEY_BRIGHT, v, VAL_U8);
}

uint16_t settings_get_autolock_s(void) { return s_autolock; }
void settings_set_autolock_s(uint16_t s)
{
    uint16_t v = clamp_autolock(s);
    if (v == s_autolock && s_ready) return;
    s_autolock = v;
    save_value(KEY_AUTOLOCK, v, VAL_U16);
}

uint8_t settings_get_palette(void) { return s_palette; }
void settings_set_palette(uint8_t idx)
{
    if (idx > PALETTE_MAX || (idx == s_palette && s_ready)) return;
    s_palette = idx;
    save_value(KEY_PALETTE, idx, VAL_U8);
}

bool settings_get_24h(void) { return s_24h; }
void settings_set_24h(bool on)
{
    if (on == s_24h && s_ready) return;
    s_24h = on;
    save_value(KEY_24H, on ? 1 : 0, VAL_U8);
}

int16_t settings_get_tz_offset_min(void) { return s_tz_min; }
void settings_set_tz_offset_min(int16_t offset_min)
{
    int16_t v = clamp_tz(offset_min);
    if (v == s_tz_min && s_ready) return;
    s_tz_min = v;
    save_value(KEY_TZ_MIN, v, VAL_I16);
}

uint8_t settings_get_volume(void) { return s_vol; }
void settings_set_volume(uint8_t pct)
{
    uint8_t v = pct > 100 ? 100 : pct;
    if (v == s_vol && s_ready) return;
    s_vol = v;
    save_value(KEY_VOL, v, VAL_U8);
}

uint8_t settings_get_lang(void) { return s_lang; }
void settings_set_lang(uint8_t lang)
{
    uint8_t v = lang > 1 ? 0 : lang;
    if (v == s_lang && s_ready) return;
    s_lang = v;
    save_value(KEY_LANG, v, VAL_U8);
}
