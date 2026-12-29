// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Mini phone OS với ngôn ngữ thiết kế Dot-Matrix (Nothing OS / Teenage Engineering) cho ES3C28P.
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "cJSON.h"

#include "board.h"
#include "sys/settings.h"
#include "sys/timesync.h"
#include "sys/audio.h"
#include "sys/wifi_mgr.h"
#include "ui/i18n.h"
#include "ui/theme.h"
#include "ui/home.h"
#include "ui/lockscreen.h"
#include "ui/statusbar.h"
#include "ui/ctrlcenter.h"
#include "ui/touch_fx.h"
#include "ui/notify.h"
#include "ui/alerts.h"
#include "ui/idle.h"

static const char *TAG = "dot_os";

static void *json_malloc(size_t sz)
{
    void *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(sz, MALLOC_CAP_8BIT);
}

void app_main(void)
{
    ESP_ERROR_CHECK(board_init());

    // cJSON (Weather/XiaoZhi) cấp phát nhiều khối nhỏ -> chuyển sang PSRAM
    cJSON_Hooks hooks = {.malloc_fn = json_malloc, .free_fn = heap_caps_free};
    cJSON_InitHooks(&hooks);

    esp_err_t err = settings_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "settings_init: %s (using defaults)", esp_err_to_name(err));
    }
    i18n_init();

    err = audio_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "audio_init: %s", esp_err_to_name(err));
    }

    // Áp dụng múi giờ trước khi dựng đồng hồ
    timesync_init();

    // Tắt đèn nền trong lúc dựng UI để tránh khung trắng ban đầu
    board_backlight_set(0);

    if (lvgl_port_lock(0)) {
        theme_init();
        theme_set_palette(settings_get_palette());
        home_init();

        lv_obj_t *boot_scr = lv_screen_active();
        lv_screen_load(home_screen());
        if (boot_scr && boot_scr != home_screen()) {
            lv_obj_delete(boot_scr);
        }

        lockscreen_init();
        statusbar_init();
        ctrlcenter_init();
        touch_fx_init(board_touch_indev());
        notify_init();
        alerts_init();
        idle_init();
        lockscreen_show(false);
        lvgl_port_unlock();
    }

    // Chờ LVGL vẽ xong khung đầu tiên rồi bật đèn nền theo cài đặt
    vTaskDelay(pdMS_TO_TICKS(60));
    board_backlight_set(settings_get_brightness());

    err = wifi_mgr_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi_mgr_init: %s", esp_err_to_name(err));
    }

    ESP_LOGI(TAG, "DOT OS ready (internal free=%u KB, psram free=%u KB)",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
