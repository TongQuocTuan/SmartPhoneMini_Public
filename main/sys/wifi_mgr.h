// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Quản lý WiFi STA: bật/tắt, scan, kết nối, lưu mạng (NVS namespace "wifi").
//
// Thread-safety: mọi getter/setter an toàn khi gọi từ bất kỳ task nào (trạng thái
// được bảo vệ bằng mutex nội bộ, getter chỉ sao chép bản chụp — rẻ, gọi mỗi giây được).
//
// CẢNH BÁO: callback đặt bằng wifi_mgr_set_callback chạy trên task event loop
// mặc định của ESP-IDF, KHÔNG phải task LVGL. Callback KHÔNG được gọi LVGL trực tiếp;
// hãy dùng lv_async_call(...) hoặc lvgl_port_lock(0)/lvgl_port_unlock(), hoặc chỉ đặt cờ.
// Callback cũng không được chặn lâu (nó chặn mọi sự kiện hệ thống khác).
//
// Yêu cầu: settings_init() (nvs_flash_init) phải được gọi trước wifi_mgr_init().
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_MGR_MAX_RETRY     5    // số lần thử lại sau STA_DISCONNECTED trước khi FAILED
#define WIFI_MGR_SCAN_MAX      20   // số mạng tối đa trong kết quả scan
#define WIFI_MGR_SAVED_MAX     5    // số mạng nhớ mật khẩu (mới dùng nhất đứng đầu)

typedef enum { WIFI_MGR_OFF, WIFI_MGR_IDLE, WIFI_MGR_CONNECTING, WIFI_MGR_CONNECTED, WIFI_MGR_FAILED } wifi_mgr_state_t;
typedef struct { char ssid[33]; int8_t rssi; bool secure; } wifi_mgr_ap_t;
typedef void (*wifi_mgr_cb_t)(void *user);     // gọi từ task event loop — KHÔNG gọi LVGL trực tiếp
esp_err_t wifi_mgr_init(void);                 // netif, event loop, STA; bật theo cờ NVS "wifi_on" (mặc định bật), tự kết nối mạng đã lưu
esp_err_t wifi_mgr_set_enabled(bool on);
bool      wifi_mgr_is_enabled(void);
wifi_mgr_state_t wifi_mgr_get_state(void);
int8_t    wifi_mgr_get_rssi(void);             // 0 nếu chưa kết nối
int       wifi_mgr_signal_bars(void);          // 0..3: rssi >= -55 → 3, >= -67 → 2, >= -80 → 1, còn lại/không kết nối → 0
const char *wifi_mgr_get_ssid(void);           // "" nếu không
void      wifi_mgr_get_ip(char *buf, size_t len);
esp_err_t wifi_mgr_scan_start(void);           // bất đồng bộ; ESP_ERR_INVALID_STATE nếu tắt hoặc đang scan
bool      wifi_mgr_is_scanning(void);          // true khi scan đang chạy (cho spinner UI)
int       wifi_mgr_scan_results(wifi_mgr_ap_t *out, int max); // tối đa 20, gộp SSID trùng, bỏ SSID rỗng, sắp RSSI giảm dần
esp_err_t wifi_mgr_connect(const char *ssid, const char *password); // lưu NVS khi có IP; password NULL = mật khẩu đã lưu
esp_err_t wifi_mgr_forget(void);               // ngắt + xoá mạng hiện tại khỏi danh sách đã lưu
bool      wifi_mgr_is_saved(const char *ssid); // mạng đã lưu mật khẩu (kết nối được với password NULL)
void      wifi_mgr_set_callback(wifi_mgr_cb_t cb, void *user); // gọi khi state/scan done thay đổi

// Ghi chú wifi_mgr_get_ssid: trả về bộ đệm tĩnh chứa bản chụp SSID của mạng đang
// kết nối/đang thử; hợp lệ tới lần gọi kế tiếp. Dành cho một người gọi (task LVGL).

#ifdef __cplusplus
}
#endif
