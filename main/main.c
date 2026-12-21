// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// SMARTPHONEMINI — mini phone OS (LVGL 9, phong cách Liquid Glass).
// Thứ tự khởi động: board → settings (NVS) → dựng UI trong lvgl_port_lock → timesync (TZ)
// → wifi_mgr (tự chạy SNTP khi có IP).
#include "freertos/FreeRTOS.h"
#include "ui/touch_fx.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "board.h"
#include "sys/settings.h"
#include "sys/timesync.h"
#include "sys/storage.h"
#include "sys/sdcard.h"
#include "sys/sdstore.h"
#include "sys/j2me_reg.h"
#include "sys/audio.h"
#include "sys/player.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "ui/i18n.h"
#include "ui/ctrlcenter.h"
#include "ui/miniplayer.h"
#include "ui/alerts.h"
#include "ui/notify.h"
#include "sys/wifi_mgr.h"
#include "ui/theme.h"
#include "ui/home.h"
#include "ui/lockscreen.h"
#include "ui/musicfx.h"
#include "ui/statusbar.h"
#include "ui/idle.h"
#include "apps/photo_wall.h"

static const char *TAG = "main";

static void *json_malloc(size_t sz)
{
    void *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(sz, MALLOC_CAP_8BIT);
}

void app_main(void)
{
    ESP_ERROR_CHECK(board_init());

    // cJSON (Weather/Currency) tạo hàng nghìn mẩu < 4 KB → mặc định rơi vào RAM nội (rất ít) → PSRAM
    cJSON_Hooks hooks = {.malloc_fn = json_malloc, .free_fn = heap_caps_free};
    cJSON_InitHooks(&hooks);

    esp_err_t err = settings_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "settings_init: %s (dùng giá trị mặc định)", esp_err_to_name(err));
    }
    i18n_init();   // ngon ngu giao dien (truoc khi tao man hinh)
    // Am thanh (ES8311): khong co codec thi chi log canh bao, he thong van chay
    err = audio_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "audio_init: %s", esp_err_to_name(err));
    }
    // Tắt đèn nền trong lúc dựng UI để không lộ màn trắng mặc định / khung vẽ dở
    board_backlight_set(0);

    if (lvgl_port_lock(0)) {
        theme_init();
        theme_set_wallpaper(settings_get_wallpaper());
        home_init();
        // Bỏ screen trống mặc định của LVGL: màn chính là màn "nền" (mở khoá quay về đây)
        lv_obj_t *boot_scr = lv_screen_active();
        lv_screen_load(home_screen());
        if (boot_scr && boot_scr != home_screen()) {
            lv_obj_delete(boot_scr);
        }
        lockscreen_init();
        statusbar_init();
        ctrlcenter_init();
        touch_fx_init(board_touch_indev());   // loc cam ung + keo thanh trang thai tu vung tren
        miniplayer_init();
        notify_init();
        alerts_init();
        idle_init();
        musicfx_init();
        lockscreen_show(false);
        lvgl_port_unlock();
    }

    // Chờ LVGL vẽ xong khung đầu tiên rồi mới bật sáng theo cài đặt
    vTaskDelay(pdMS_TO_TICKS(60));
    board_backlight_set(settings_get_brightness());

    timesync_init();
    err = wifi_mgr_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi_mgr_init: %s", esp_err_to_name(err));
    }

    // Sau UI và Wi-Fi: lần đầu format SPIFFS (~10 MB) mất ~95 s; app kiểm tra storage_ready()
    err = storage_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "storage_init: %s", esp_err_to_name(err));
    }

    // Hinh nen tu anh (Photos): nap /data/wallpaper.bin khi /data da mount
    photo_wall_apply_boot();

    // The nho: khong chan boot khi khong co the (init tu do thoi gian vao g_sdcard_init_ms).
    // Truoc danh sach game: game da cai nam tren the (/sdcard/PhoneData/j2me).
    err = sdcard_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sdcard_init: %s", esp_err_to_name(err));
    }

    // Game J2ME da cai: home_init chay truoc storage nen dung lai luoi sau khi nap danh sach
    j2me_reg_load();
    j2me_reg_set_listener(home_rebuild);
    if (lvgl_port_lock(0)) {
        home_rebuild();
        lvgl_port_unlock();
    }
    // Ghi chu / ban ve / game con o noi bo -> chuyen nen len the (task RAM noi, khong chan UI)
    sdstore_init();
    player_init();

}
