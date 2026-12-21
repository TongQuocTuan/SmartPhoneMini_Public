// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Cài đặt hệ thống: độ sáng, thời gian tự khoá. NVS namespace "sys".
#include "sys/settings.h"

#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings";

#define NS              "sys"
#define KEY_BRIGHT      "bright"
#define KEY_AUTOLOCK    "autolock"
#define KEY_WALLPAPER   "wp"
#define KEY_24H         "h24"
#define KEY_VOL         "vol"
#define KEY_LANG        "lang"
#define KEY_MLED        "mled"
#define KEY_LVIZ        "lviz"
#define VOL_DEFAULT     50       // may moi: am luong vua phai
#define WALLPAPER_MAX   4        // 0..3 hinh sinh bang code, 4 = anh (THEME_WALLPAPER_PHOTO)

#define BRIGHT_DEFAULT  80
#define BRIGHT_MIN      5
#define BRIGHT_MAX      100
#define AUTOLOCK_DEFAULT 30
#define AUTOLOCK_MAX    3600     // giới hạn trên an toàn; UI chỉ dùng 0/15/30/60/300

// Bản sao RAM. Đọc/ghi 8/16 bit căn chỉnh là nguyên tử trên Xtensa,
// nên getter không cần khoá. Mutex chỉ tuần tự hoá các lần ghi NVS.
static volatile uint8_t  s_bright = BRIGHT_DEFAULT;
static volatile uint16_t s_autolock = AUTOLOCK_DEFAULT;
static volatile uint8_t  s_wallpaper;
static volatile bool     s_24h = true;
static volatile uint8_t  s_vol = VOL_DEFAULT;
static volatile uint8_t  s_lang = 0;          // 0 = tieng Viet, 1 = English
static volatile bool     s_mled = true;       // LED theo nhac
static volatile bool     s_lviz = true;       // pho nhac man khoa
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

esp_err_t settings_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS cần xoá (%s), erase + init lại", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) {
            err = nvs_flash_init();
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init lỗi: %s", esp_err_to_name(err));
        return err;
    }

    if (!s_mtx) {
        s_mtx = xSemaphoreCreateMutex();
        if (!s_mtx) {
            return ESP_ERR_NO_MEM;
        }
    }

    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {   // NOT_FOUND khi namespace chưa có → giữ mặc định
        uint8_t b;
        uint16_t a;
        if (nvs_get_u8(h, KEY_BRIGHT, &b) == ESP_OK) {
            s_bright = clamp_bright(b);
        }
        if (nvs_get_u16(h, KEY_AUTOLOCK, &a) == ESP_OK) {
            s_autolock = clamp_autolock(a);
        }
        if (nvs_get_u8(h, KEY_WALLPAPER, &b) == ESP_OK && b <= WALLPAPER_MAX) {
            s_wallpaper = b;
        }
        if (nvs_get_u8(h, KEY_24H, &b) == ESP_OK) {
            s_24h = b != 0;
        }
        if (nvs_get_u8(h, KEY_VOL, &b) == ESP_OK && b <= 100) {
            s_vol = b;
        }
        if (nvs_get_u8(h, KEY_LANG, &b) == ESP_OK && b <= 1) {
            s_lang = b;
        }
        if (nvs_get_u8(h, KEY_MLED, &b) == ESP_OK) {
            s_mled = b != 0;
        }
        if (nvs_get_u8(h, KEY_LVIZ, &b) == ESP_OK) {
            s_lviz = b != 0;
        }
        nvs_close(h);
    }
    s_ready = true;
    ESP_LOGI(TAG, "brightness=%u autolock=%us", s_bright, s_autolock);
    return ESP_OK;
}

uint8_t settings_get_brightness(void)
{
    return s_bright;
}

uint16_t settings_get_autolock_s(void)
{
    return s_autolock;
}

// Ghi một giá trị vào NVS; is_u16 chọn kiểu.
static void save_value(const char *key, uint32_t v, bool is_u16)
{
    if (!s_ready) {
        return;   // chưa init NVS: chỉ giữ trong RAM
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = is_u16 ? nvs_set_u16(h, key, (uint16_t)v) : nvs_set_u8(h, key, (uint8_t)v);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    xSemaphoreGive(s_mtx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "lưu %s lỗi: %s", key, esp_err_to_name(err));
    }
}

void settings_set_brightness(uint8_t pct)
{
    uint8_t v = clamp_bright(pct);
    if (v == s_bright && s_ready) {
        return;
    }
    s_bright = v;
    save_value(KEY_BRIGHT, v, false);
}

void settings_set_autolock_s(uint16_t s)
{
    uint16_t v = clamp_autolock(s);
    if (v == s_autolock && s_ready) {
        return;
    }
    s_autolock = v;
    save_value(KEY_AUTOLOCK, v, true);
}

uint8_t settings_get_wallpaper(void)
{
    return s_wallpaper;
}

void settings_set_wallpaper(uint8_t idx)
{
    if (idx > WALLPAPER_MAX || (idx == s_wallpaper && s_ready)) {
        return;
    }
    s_wallpaper = idx;
    save_value(KEY_WALLPAPER, idx, false);
}

bool settings_get_24h(void)
{
    return s_24h;
}

void settings_set_24h(bool on)
{
    if (on == s_24h && s_ready) {
        return;
    }
    s_24h = on;
    save_value(KEY_24H, on ? 1 : 0, false);
}

uint8_t settings_get_volume(void)
{
    return s_vol;
}

uint8_t settings_get_lang(void)
{
    return s_lang;
}

void settings_set_lang(uint8_t lang)
{
    uint8_t v = lang > 1 ? 0 : lang;
    if (v == s_lang && s_ready) {
        return;
    }
    s_lang = v;
    save_value(KEY_LANG, v, false);
}


bool settings_get_music_led(void)
{
    return s_mled;
}

void settings_set_music_led(bool on)
{
    if (on == s_mled && s_ready) {
        return;
    }
    s_mled = on;
    save_value(KEY_MLED, on ? 1 : 0, false);
}

bool settings_get_lock_viz(void)
{
    return s_lviz;
}

void settings_set_lock_viz(bool on)
{
    if (on == s_lviz && s_ready) {
        return;
    }
    s_lviz = on;
    save_value(KEY_LVIZ, on ? 1 : 0, false);
}

void settings_set_volume(uint8_t pct)
{
    uint8_t v = pct > 100 ? 100 : pct;
    if (v == s_vol && s_ready) {
        return;
    }
    s_vol = v;
    save_value(KEY_VOL, v, false);
}

