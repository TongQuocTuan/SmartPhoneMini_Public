// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Quản lý WiFi STA. Xem wifi_mgr.h cho hợp đồng API và quy tắc thread.
//
// Máy trạng thái:
//   OFF        --set_enabled(true)--> IDLE (không có mạng lưu) | CONNECTING (có mạng lưu)
//   IDLE/FAILED/CONNECTED/CONNECTING --connect()--> CONNECTING (retry=0)
//   CONNECTING --IP_EVENT_STA_GOT_IP--> CONNECTED (đưa mạng lên đầu danh sách lưu, SNTP, retry=0)
//   CONNECTING/CONNECTED --STA_DISCONNECTED--> CONNECTING (retry++ & esp_wifi_connect) nếu retry < 5
//                                          --> FAILED nếu đã thử lại 5 lần
//   Tự kết nối (khởi động/bật Wi-Fi/mất mạng đã nối): thử lần lượt các mạng đã lưu, mạng mới
//   dùng nhất trước; NO_AP_FOUND 2 lần thì chuyển mạng kế. Hết danh sách → FAILED.
//   bất kỳ --forget()--> IDLE (không retry: s_want_connect=false trước khi ngắt)
//   bất kỳ --set_enabled(false)--> OFF (esp_wifi_stop; sự kiện ngắt sau đó bị bỏ qua)
//
// Đồng bộ: mọi biến trạng thái được bảo vệ bởi s_mtx. Không bao giờ gọi API esp_wifi_*
// hay NVS trong khi giữ s_mtx (tránh khoá chéo với task WiFi/event loop).
// Callback người dùng luôn chạy trên task event loop mặc định: sự kiện WiFi/IP gọi
// trực tiếp; các API (connect/forget/set_enabled) post sự kiện WIFI_MGR_EVENT nội bộ.
#include "sys/wifi_mgr.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "sys/timesync.h"

static const char *TAG = "wifi_mgr";

#define NVS_NS          "wifi"
#define NVS_KEY_SSID    "ssid"          // định dạng cũ (1 mạng): chỉ đọc để chuyển đổi
#define NVS_KEY_PASS    "pass"
#define NVS_KEY_SSID_N  "ssid%d"        // ssid0..ssid4, pass0..pass4
#define NVS_KEY_PASS_N  "pass%d"
#define AUTO_NOAP_RETRY 2               // tự kết nối: NO_AP_FOUND bao nhiêu lần thì sang mạng kế
#define NVS_KEY_ON      "wifi_on"

#define SSID_MAX_LEN    32
#define PASS_MAX_LEN    63
#define RSSI_CACHE_MS   1000

// Sự kiện nội bộ để chuyển thông báo từ task gọi API sang task event loop.
ESP_EVENT_DEFINE_BASE(WIFI_MGR_EVENT);
#define WIFI_MGR_EVENT_NOTIFY 0

static SemaphoreHandle_t s_mtx;
static volatile bool s_inited;

// --- trạng thái (bảo vệ bởi s_mtx) ---
static bool s_enabled;
static bool s_started;          // đã nhận WIFI_EVENT_STA_START
static bool s_want_connect;     // có mục tiêu kết nối; false → STA_DISCONNECTED không retry
static bool s_switching;        // đã esp_wifi_disconnect() để đổi mạng → bỏ qua 1 ASSOC_LEAVE
static wifi_mgr_state_t s_state = WIFI_MGR_OFF;
static int s_retry;
static char s_target_ssid[SSID_MAX_LEN + 1];
static char s_target_pass[PASS_MAX_LEN + 1];
typedef struct {
    char ssid[SSID_MAX_LEN + 1];
    char pass[PASS_MAX_LEN + 1];
} saved_net_t;
static saved_net_t s_saved[WIFI_MGR_SAVED_MAX];   // [0] = mới dùng nhất
static int s_nsaved;
static bool s_auto;             // mục tiêu lấy từ danh sách lưu: hết retry → thử s_saved[s_auto_idx + 1]
static int s_auto_idx;
static char s_ip[16];
static int8_t s_rssi;
static bool s_rssi_valid;
static TickType_t s_rssi_tick;
static bool s_scanning;
static wifi_mgr_ap_t s_scan[WIFI_MGR_SCAN_MAX];
static int s_scan_n;
static wifi_mgr_cb_t s_cb;
static void *s_cb_user;

static char s_ssid_out[SSID_MAX_LEN + 1];   // bản chụp trả về cho wifi_mgr_get_ssid

#define LOCK()   xSemaphoreTake(s_mtx, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_mtx)

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!src) {
        src = "";
    }
    size_t n = strnlen(src, cap - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

// ---------------------------------------------------------------------------
// NVS
// ---------------------------------------------------------------------------

// Đọc danh sách mạng đã lưu. Chưa có định dạng mới → đọc mạng đơn ở định dạng cũ.
static int nvs_load_list(saved_net_t *out)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < WIFI_MGR_SAVED_MAX; i++) {
        char ks[8], kp[8];
        snprintf(ks, sizeof(ks), NVS_KEY_SSID_N, i);
        snprintf(kp, sizeof(kp), NVS_KEY_PASS_N, i);
        size_t ls = sizeof(out[n].ssid), lp = sizeof(out[n].pass);
        if (nvs_get_str(h, ks, out[n].ssid, &ls) != ESP_OK || out[n].ssid[0] == '\0') {
            break;
        }
        if (nvs_get_str(h, kp, out[n].pass, &lp) != ESP_OK) {
            out[n].pass[0] = '\0';
        }
        n++;
    }
    if (n == 0) {
        size_t ls = sizeof(out[0].ssid), lp = sizeof(out[0].pass);
        if (nvs_get_str(h, NVS_KEY_SSID, out[0].ssid, &ls) == ESP_OK && out[0].ssid[0] != '\0') {
            if (nvs_get_str(h, NVS_KEY_PASS, out[0].pass, &lp) != ESP_OK) {
                out[0].pass[0] = '\0';
            }
            n = 1;
        }
    }
    nvs_close(h);
    return n;
}

// Ghi cả danh sách (bản chụp, gọi ngoài s_mtx); xoá khoá thừa và khoá định dạng cũ.
static void nvs_save_list(const saved_net_t *list, int n)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        for (int i = 0; i < WIFI_MGR_SAVED_MAX && err == ESP_OK; i++) {
            char ks[8], kp[8];
            snprintf(ks, sizeof(ks), NVS_KEY_SSID_N, i);
            snprintf(kp, sizeof(kp), NVS_KEY_PASS_N, i);
            if (i < n) {
                err = nvs_set_str(h, ks, list[i].ssid);
                if (err == ESP_OK) {
                    err = nvs_set_str(h, kp, list[i].pass);
                }
            } else {
                nvs_erase_key(h, ks);   // NOT_FOUND không sao
                nvs_erase_key(h, kp);
            }
        }
        nvs_erase_key(h, NVS_KEY_SSID);
        nvs_erase_key(h, NVS_KEY_PASS);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "lưu danh sách mạng lỗi: %s", esp_err_to_name(err));
    }
}

// --- danh sách trong RAM (gọi khi giữ s_mtx) ---
static int saved_find(const char *ssid)
{
    for (int i = 0; i < s_nsaved; i++) {
        if (strcmp(s_saved[i].ssid, ssid) == 0) {
            return i;
        }
    }
    return -1;
}

// Đưa mạng lên đầu (thêm mới nếu chưa có, đầy thì bỏ mạng cũ nhất). true nếu danh sách đổi.
static bool saved_put_front(const char *ssid, const char *pass)
{
    int i = saved_find(ssid);
    if (i == 0 && strcmp(s_saved[0].pass, pass) == 0) {
        return false;
    }
    if (i < 0) {
        i = s_nsaved < WIFI_MGR_SAVED_MAX ? s_nsaved++ : WIFI_MGR_SAVED_MAX - 1;
    }
    memmove(&s_saved[1], &s_saved[0], (size_t)i * sizeof(s_saved[0]));
    copy_str(s_saved[0].ssid, sizeof(s_saved[0].ssid), ssid);
    copy_str(s_saved[0].pass, sizeof(s_saved[0].pass), pass);
    return true;
}

static bool saved_remove(const char *ssid)
{
    int i = saved_find(ssid);
    if (i < 0) {
        return false;
    }
    memmove(&s_saved[i], &s_saved[i + 1], (size_t)(s_nsaved - i - 1) * sizeof(s_saved[0]));
    s_nsaved--;
    memset(&s_saved[s_nsaved], 0, sizeof(s_saved[0]));
    return true;
}

// Đặt mục tiêu = mạng lưu thứ idx, chế độ tự kết nối (gọi khi giữ s_mtx).
static void auto_target(int idx)
{
    s_auto = true;
    s_auto_idx = idx;
    memcpy(s_target_ssid, s_saved[idx].ssid, sizeof(s_target_ssid));
    memcpy(s_target_pass, s_saved[idx].pass, sizeof(s_target_pass));
}

static bool nvs_load_on(void)
{
    nvs_handle_t h;
    uint8_t on = 1;   // mặc định bật
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, NVS_KEY_ON, &on);   // NOT_FOUND → giữ mặc định
        nvs_close(h);
    }
    return on != 0;
}

static void nvs_save_on(bool on)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u8(h, NVS_KEY_ON, on ? 1 : 0);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "lưu wifi_on lỗi: %s", esp_err_to_name(err));
    }
}

// ---------------------------------------------------------------------------
// Tiện ích
// ---------------------------------------------------------------------------

// Gọi callback người dùng. CHỈ gọi từ task event loop.
static void notify(void)
{
    LOCK();
    wifi_mgr_cb_t cb = s_cb;
    void *user = s_cb_user;
    UNLOCK();
    if (cb) {
        cb(user);
    }
}

// Từ task gọi API: chuyển thông báo sang task event loop (không chặn; mất thì UI vẫn poll).
static void post_notify(void)
{
    esp_event_post(WIFI_MGR_EVENT, WIFI_MGR_EVENT_NOTIFY, NULL, 0, 0);
}

static esp_err_t apply_sta_config(const char *ssid, const char *pass)
{
    wifi_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    // ssid có thể dài đúng 32 byte (không cần '\0' khi đủ 32)
    memcpy(cfg.sta.ssid, ssid, strnlen(ssid, sizeof(cfg.sta.ssid)));
    memcpy(cfg.sta.password, pass, strnlen(pass, sizeof(cfg.sta.password) - 1));
    // Có mật khẩu: chấp nhận WPA/WPA2/WPA3 (mặc định IDF chỉ nhận >= WPA2 khi pass >= 8 ký tự).
    cfg.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    // Mang nhieu AP cung SSID: quet het kenh, chon AP song manh nhat. Mac dinh (fast scan) lay AP
    // dau tien tim thay: o cong ty la AP kenh 1 -88..-93 dBm -> mat beacon (reason 200) giua
    // game, socket Avatar chet ("mat ket noi"), trong khi AP kenh 11 -62..-80 dBm.
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    return esp_wifi_set_config(WIFI_IF_STA, &cfg);
}

// Huỷ scan đang chạy (nếu có) để nhường cho kết nối. Gọi ngoài s_mtx.
// esp_wifi_scan_stop không ghi rõ có post SCAN_DONE hay không → tự xoá cờ s_scanning
// ở đây; nếu SCAN_DONE (status thất bại) tới sau, handle_scan_done giữ kết quả cũ.
static bool abort_scan(bool force)
{
    LOCK();
    bool was = s_scanning;
    s_scanning = false;
    UNLOCK();
    if (was || force) {
        esp_wifi_scan_stop();   // force: scan có thể không do ta khởi tạo
    }
    return was;
}

// esp_wifi_connect, chịu được trường hợp đang scan: theo esp_wifi.h (attention 3),
// connect khi đang scan sẽ huỷ scan và trả ESP_ERR_WIFI_STATE → dừng scan rồi thử lại 1 lần.
// Gọi ngoài s_mtx.
static esp_err_t sta_connect(void)
{
    esp_err_t err = esp_wifi_connect();
    if (err == ESP_ERR_WIFI_STATE) {
        ESP_LOGW(TAG, "connect khi đang scan → dừng scan, thử lại");
        abort_scan(true);
        err = esp_wifi_connect();
    }
    return err;
}

static int cmp_rssi_desc(const void *a, const void *b)
{
    const wifi_mgr_ap_t *x = a;
    const wifi_mgr_ap_t *y = b;
    return (int)y->rssi - (int)x->rssi;
}

// WIFI_EVENT_SCAN_DONE: lấy bản ghi vào heap, gộp SSID, sắp xếp, giới hạn 20.
// Scan bị huỷ/thất bại (status != 0, vd. do abort_scan/connect) → chỉ giải phóng bộ nhớ
// driver và xoá cờ, giữ nguyên danh sách cũ.
static void handle_scan_done(const wifi_event_sta_scan_done_t *ev)
{
    uint16_t n = 0;
    wifi_ap_record_t *recs = NULL;
    wifi_mgr_ap_t *tmp = NULL;
    int cnt = 0;
    bool fetched = false;

    if (ev && ev->status != 0) {
        esp_wifi_clear_ap_list();
        LOCK();
        s_scanning = false;
        UNLOCK();
        ESP_LOGW(TAG, "scan thất bại/bị huỷ (status=%" PRIu32 ")", ev->status);
        return;
    }

    if (esp_wifi_scan_get_ap_num(&n) == ESP_OK && n > 0) {
        recs = malloc(n * sizeof(*recs));
        tmp = malloc(n * sizeof(*tmp));
        if (recs && tmp && esp_wifi_scan_get_ap_records(&n, recs) == ESP_OK) {
            fetched = true;   // get_ap_records đã giải phóng danh sách trong driver
        }
    }
    if (!fetched) {
        esp_wifi_clear_ap_list();   // luôn giải phóng bộ nhớ scan của driver
        n = 0;
    }

    for (int i = 0; i < n; i++) {
        char ssid[SSID_MAX_LEN + 1];
        memcpy(ssid, recs[i].ssid, SSID_MAX_LEN);
        ssid[SSID_MAX_LEN] = '\0';
        if (ssid[0] == '\0') {
            continue;   // mạng ẩn
        }
        bool secure = recs[i].authmode != WIFI_AUTH_OPEN;
        int j;
        for (j = 0; j < cnt; j++) {
            if (strcmp(tmp[j].ssid, ssid) == 0) {
                break;
            }
        }
        if (j < cnt) {
            if (recs[i].rssi > tmp[j].rssi) {
                tmp[j].rssi = recs[i].rssi;
                tmp[j].secure = secure;
            }
        } else {
            memcpy(tmp[cnt].ssid, ssid, sizeof(tmp[cnt].ssid));
            tmp[cnt].rssi = recs[i].rssi;
            tmp[cnt].secure = secure;
            cnt++;
        }
    }
    if (cnt > 1) {
        qsort(tmp, cnt, sizeof(*tmp), cmp_rssi_desc);
    }
    if (cnt > WIFI_MGR_SCAN_MAX) {
        cnt = WIFI_MGR_SCAN_MAX;
    }

    LOCK();
    s_scanning = false;
    if (s_enabled) {
        if (cnt > 0) {
            memcpy(s_scan, tmp, cnt * sizeof(*tmp));
        }
        s_scan_n = cnt;
    }
    UNLOCK();

    free(recs);
    free(tmp);
    ESP_LOGI(TAG, "scan xong: %d mạng", cnt);
}

// ---------------------------------------------------------------------------
// Event handlers (task event loop mặc định)
// ---------------------------------------------------------------------------

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    bool changed = false;

    switch (id) {
    case WIFI_EVENT_STA_START: {
        LOCK();
        s_started = true;
        bool go = s_enabled && s_want_connect;
        UNLOCK();
        if (go) {
            changed = true;   // sta_connect có thể đã huỷ scan → UI cập nhật spinner
            esp_err_t err = sta_connect();   // chịu được scan đang chạy
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "esp_wifi_connect lỗi: %s", esp_err_to_name(err));
                LOCK();
                if (s_want_connect) {
                    s_want_connect = false;
                    s_state = WIFI_MGR_FAILED;
                }
                UNLOCK();
                changed = true;
            }
        }
        break;
    }
    case WIFI_EVENT_STA_STOP:
        LOCK();
        s_started = false;
        s_scanning = false;   // scan đang chạy bị huỷ, có thể không có SCAN_DONE
        UNLOCK();
        changed = true;
        break;

    case WIFI_EVENT_STA_CONNECTED:
        LOCK();
        s_switching = false;   // mọi ASSOC_LEAVE của mạng cũ đã tới trước sự kiện này
        UNLOCK();
        break;

    case WIFI_EVENT_STA_DISCONNECTED: {
        const wifi_event_sta_disconnected_t *ev = data;
        bool reconnect = false;
        bool next_net = false;
        char nssid[SSID_MAX_LEN + 1];
        char npass[PASS_MAX_LEN + 1];
        LOCK();
        int max_retry = (s_auto && ev && ev->reason == WIFI_REASON_NO_AP_FOUND) ? AUTO_NOAP_RETRY
                                                                                 : WIFI_MGR_MAX_RETRY;
        s_ip[0] = '\0';
        s_rssi_valid = false;
        if (!s_enabled) {
            s_state = WIFI_MGR_OFF;                       // do esp_wifi_stop
        } else if (!s_want_connect) {
            if (s_state == WIFI_MGR_CONNECTING || s_state == WIFI_MGR_CONNECTED) {
                s_state = WIFI_MGR_IDLE;                  // người dùng ngắt/quên: không retry
            }
        } else if (s_switching && ev && ev->reason == WIFI_REASON_ASSOC_LEAVE) {
            s_switching = false;                          // rời mạng cũ khi đổi mạng: bỏ qua
        } else if (s_retry < max_retry) {
            s_retry++;
            s_state = WIFI_MGR_CONNECTING;
            reconnect = true;
        } else if (s_auto && s_auto_idx + 1 < s_nsaved) {
            auto_target(s_auto_idx + 1);   // mạng này không có ở đây: thử mạng đã lưu kế tiếp
            s_retry = 0;
            s_state = WIFI_MGR_CONNECTING;
            memcpy(nssid, s_target_ssid, sizeof(nssid));
            memcpy(npass, s_target_pass, sizeof(npass));
            next_net = true;
        } else {
            s_want_connect = false;
            s_state = WIFI_MGR_FAILED;
        }
        int retry = s_retry;
        wifi_mgr_state_t st = s_state;
        UNLOCK();
        ESP_LOGI(TAG, "disconnected reason=%d retry=%d state=%d", ev ? ev->reason : -1, retry, st);
        if (next_net) {
            ESP_LOGI(TAG, "thử mạng đã lưu \"%s\"", nssid);
            if (apply_sta_config(nssid, npass) == ESP_OK) {
                reconnect = true;
            } else {
                LOCK();
                s_want_connect = false;
                s_state = WIFI_MGR_FAILED;
                UNLOCK();
            }
        }
        if (reconnect) {
            esp_err_t err = sta_connect();   // chịu được scan đang chạy
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "reconnect lỗi: %s", esp_err_to_name(err));
                LOCK();
                if (s_want_connect) {
                    s_want_connect = false;
                    s_state = WIFI_MGR_FAILED;
                }
                UNLOCK();
            }
        }
        changed = true;
        break;
    }
    case WIFI_EVENT_SCAN_DONE:
        handle_scan_done(data);
        changed = true;
        break;

    default:
        break;
    }

    if (changed) {
        notify();
    }
}

static void on_ip_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id != IP_EVENT_STA_GOT_IP || !data) {
        return;
    }
    const ip_event_got_ip_t *ev = data;
    char ssid[SSID_MAX_LEN + 1];
    bool need_save;
    saved_net_t list[WIFI_MGR_SAVED_MAX];
    int n;

    LOCK();
    if (!s_enabled || !s_want_connect) {
        UNLOCK();
        return;   // IP tới muộn sau khi tắt/quên
    }
    snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
    s_state = WIFI_MGR_CONNECTED;
    s_retry = 0;
    s_switching = false;
    s_rssi_valid = false;
    memcpy(ssid, s_target_ssid, sizeof(ssid));
    need_save = saved_put_front(s_target_ssid, s_target_pass);
    s_auto = true;      // mạng này giờ ở s_saved[0]: mất mạng hẳn thì thử tiếp các mạng sau
    s_auto_idx = 0;
    n = s_nsaved;
    memcpy(list, s_saved, sizeof(list));
    UNLOCK();

    ESP_LOGI(TAG, "connected \"%s\" ip=" IPSTR, ssid, IP2STR(&ev->ip_info.ip));
    if (need_save) {
        nvs_save_list(list, n);
    }
    timesync_on_connected();
    notify();
}

static void on_mgr_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    notify();
}

// ---------------------------------------------------------------------------
// API
// ---------------------------------------------------------------------------

esp_err_t wifi_mgr_init(void)
{
    if (s_inited) {
        return ESP_OK;
    }
    if (!s_mtx) {
        s_mtx = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(s_mtx, ESP_ERR_NO_MEM, TAG, "mutex");
    }

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "esp_netif_init");
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {   // INVALID_STATE: đã có loop mặc định
        ESP_LOGE(TAG, "esp_event_loop_create_default: %s", esp_err_to_name(err));
        return err;
    }
    ESP_RETURN_ON_FALSE(esp_netif_create_default_wifi_sta(), ESP_FAIL, TAG, "netif sta");

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "esp_wifi_init");
    // Tự quản lý credentials trong namespace "wifi"; không để driver lưu cấu hình vào NVS.
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "set_storage");

    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL),
                        TAG, "reg wifi");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_ip_event, NULL),
                        TAG, "reg ip");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_MGR_EVENT, WIFI_MGR_EVENT_NOTIFY, on_mgr_event, NULL),
                        TAG, "reg mgr");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "set_mode");

    char ssid[SSID_MAX_LEN + 1];
    char pass[PASS_MAX_LEN + 1];
    static saved_net_t list[WIFI_MGR_SAVED_MAX];   // static: 485 B, không đặt trên stack main
    memset(list, 0, sizeof(list));
    int n = nvs_load_list(list);
    bool has_saved = n > 0;
    bool on = nvs_load_on();

    LOCK();
    s_enabled = on;
    memcpy(s_saved, list, sizeof(s_saved));
    s_nsaved = n;
    s_want_connect = on && has_saved;
    s_retry = 0;
    if (has_saved) {
        auto_target(0);
    }
    memcpy(ssid, s_target_ssid, sizeof(ssid));
    memcpy(pass, s_target_pass, sizeof(pass));
    s_state = !on ? WIFI_MGR_OFF : (s_want_connect ? WIFI_MGR_CONNECTING : WIFI_MGR_IDLE);
    UNLOCK();
    s_inited = true;

    ESP_LOGI(TAG, "init: on=%d saved=%d first=%s", on, n, has_saved ? ssid : "(none)");
    if (!on) {
        return ESP_OK;
    }
    if (has_saved) {
        err = apply_sta_config(ssid, pass);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "set_config mạng lưu lỗi: %s", esp_err_to_name(err));
            LOCK();
            s_want_connect = false;
            s_state = WIFI_MGR_FAILED;
            UNLOCK();
        }
    }
    // esp_wifi_connect được gọi trong handler WIFI_EVENT_STA_START
    return esp_wifi_start();
}

esp_err_t wifi_mgr_set_enabled(bool on)
{
    if (!s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    char ssid[SSID_MAX_LEN + 1];
    char pass[PASS_MAX_LEN + 1];
    bool want;

    LOCK();
    if (s_enabled == on) {
        UNLOCK();
        return ESP_OK;
    }
    s_enabled = on;
    s_switching = false;
    s_retry = 0;
    s_ip[0] = '\0';
    s_rssi_valid = false;
    if (!on) {
        s_want_connect = false;
        s_scanning = false;
        s_scan_n = 0;
        s_state = WIFI_MGR_OFF;
    } else {
        s_want_connect = s_nsaved > 0;
        if (s_want_connect) {
            auto_target(0);
        }
        s_state = s_want_connect ? WIFI_MGR_CONNECTING : WIFI_MGR_IDLE;
    }
    want = s_want_connect;
    memcpy(ssid, s_target_ssid, sizeof(ssid));
    memcpy(pass, s_target_pass, sizeof(pass));
    UNLOCK();

    nvs_save_on(on);

    esp_err_t err;
    if (!on) {
        err = esp_wifi_stop();   // STA_DISCONNECTED/STA_STOP tới sau sẽ thấy s_enabled=false
    } else {
        if (want && apply_sta_config(ssid, pass) != ESP_OK) {
            LOCK();
            s_want_connect = false;
            s_state = WIFI_MGR_FAILED;
            UNLOCK();
        }
        err = esp_wifi_start();  // STA_START → esp_wifi_connect nếu want
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set_enabled(%d) lỗi: %s", on, esp_err_to_name(err));
    }
    post_notify();
    return err;
}

bool wifi_mgr_is_enabled(void)
{
    if (!s_inited) {
        return false;
    }
    LOCK();
    bool on = s_enabled;
    UNLOCK();
    return on;
}

wifi_mgr_state_t wifi_mgr_get_state(void)
{
    if (!s_inited) {
        return WIFI_MGR_OFF;
    }
    LOCK();
    wifi_mgr_state_t st = s_state;
    UNLOCK();
    return st;
}

int8_t wifi_mgr_get_rssi(void)
{
    if (!s_inited) {
        return 0;
    }
    TickType_t now = xTaskGetTickCount();
    LOCK();
    bool connected = s_state == WIFI_MGR_CONNECTED;
    bool fresh = s_rssi_valid && (now - s_rssi_tick) < pdMS_TO_TICKS(RSSI_CACHE_MS);
    int8_t rssi = s_rssi_valid ? s_rssi : 0;
    UNLOCK();

    if (!connected) {
        return 0;
    }
    if (fresh) {
        return rssi;
    }
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {   // gọi ngoài mutex
        rssi = ap.rssi;
        LOCK();
        if (s_state == WIFI_MGR_CONNECTED) {
            s_rssi = rssi;
            s_rssi_valid = true;
            s_rssi_tick = now;
        }
        UNLOCK();
    }
    return rssi;
}

int wifi_mgr_signal_bars(void)
{
    if (wifi_mgr_get_state() != WIFI_MGR_CONNECTED) {
        return 0;
    }
    int rssi = wifi_mgr_get_rssi();
    if (rssi == 0) {
        return 0;   // chưa đo được
    }
    if (rssi >= -55) return 3;
    if (rssi >= -67) return 2;
    if (rssi >= -80) return 1;
    return 0;
}

const char *wifi_mgr_get_ssid(void)
{
    if (!s_inited) {
        return "";
    }
    LOCK();
    if (s_state == WIFI_MGR_CONNECTED || s_state == WIFI_MGR_CONNECTING) {
        memcpy(s_ssid_out, s_target_ssid, sizeof(s_ssid_out));
    } else {
        s_ssid_out[0] = '\0';
    }
    UNLOCK();
    return s_ssid_out;
}

void wifi_mgr_get_ip(char *buf, size_t len)
{
    if (!buf || len == 0) {
        return;
    }
    if (!s_inited) {
        buf[0] = '\0';
        return;
    }
    LOCK();
    copy_str(buf, len, s_ip);
    UNLOCK();
}

esp_err_t wifi_mgr_scan_start(void)
{
    if (!s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    LOCK();
    if (!s_enabled || !s_started || s_scanning) {
        UNLOCK();
        return ESP_ERR_INVALID_STATE;
    }
    s_scanning = true;
    UNLOCK();

    esp_err_t err = esp_wifi_scan_start(NULL, false);   // không chặn; kết quả ở WIFI_EVENT_SCAN_DONE
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan_start lỗi: %s", esp_err_to_name(err));
        LOCK();
        s_scanning = false;
        UNLOCK();
    }
    return err;
}

bool wifi_mgr_is_scanning(void)
{
    if (!s_inited) {
        return false;
    }
    LOCK();
    bool sc = s_scanning;
    UNLOCK();
    return sc;
}

int wifi_mgr_scan_results(wifi_mgr_ap_t *out, int max)
{
    if (!s_inited || !out || max <= 0) {
        return 0;
    }
    LOCK();
    int n = s_scan_n;
    if (n > max) {
        n = max;
    }
    if (n > 0) {
        memcpy(out, s_scan, n * sizeof(*out));
    }
    UNLOCK();
    return n;
}

esp_err_t wifi_mgr_connect(const char *ssid, const char *password)
{
    if (!s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!ssid || ssid[0] == '\0' || strlen(ssid) > SSID_MAX_LEN ||
        (password && strlen(password) > PASS_MAX_LEN)) {
        return ESP_ERR_INVALID_ARG;
    }
    char saved_pass[PASS_MAX_LEN + 1] = "";

    LOCK();
    if (!s_enabled) {
        UNLOCK();
        return ESP_ERR_INVALID_STATE;
    }
    if (!password) {   // dùng mật khẩu đã lưu (không có → mạng mở)
        int k = saved_find(ssid);
        if (k >= 0) {
            memcpy(saved_pass, s_saved[k].pass, sizeof(saved_pass));
        }
        password = saved_pass;
    }
    s_auto = false;   // người dùng chọn: hỏng thì báo FAILED, không tự sang mạng khác
    bool started = s_started;
    bool linked = started && (s_state == WIFI_MGR_CONNECTED || s_state == WIFI_MGR_CONNECTING);
    copy_str(s_target_ssid, sizeof(s_target_ssid), ssid);
    copy_str(s_target_pass, sizeof(s_target_pass), password);
    s_want_connect = true;
    s_switching = linked;
    s_retry = 0;
    s_state = WIFI_MGR_CONNECTING;
    s_ip[0] = '\0';
    s_rssi_valid = false;
    UNLOCK();

    // Đang scan (vd. vừa bấm Refresh rồi chọn mạng): dừng scan trước, nếu không
    // esp_wifi_connect trả ESP_ERR_WIFI_STATE. Cờ s_scanning được xoá; post_notify
    // bên dưới báo UI tắt spinner.
    if (started) {
        abort_scan(false);
    }
    if (linked) {
        esp_wifi_disconnect();   // ASSOC_LEAVE của mạng cũ bị bỏ qua nhờ s_switching
    }
    esp_err_t err = apply_sta_config(ssid, password);
    if (err == ESP_OK && started) {
        err = sta_connect();     // còn WIFI_STATE (scan nội bộ) → dừng scan, thử lại 1 lần
    }
    // chưa started: handler STA_START sẽ gọi esp_wifi_connect
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "connect \"%s\" lỗi: %s", ssid, esp_err_to_name(err));
        LOCK();
        s_want_connect = false;
        s_switching = false;
        s_state = WIFI_MGR_FAILED;
        UNLOCK();
    }
    post_notify();
    return err;
}

esp_err_t wifi_mgr_forget(void)
{
    if (!s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    saved_net_t list[WIFI_MGR_SAVED_MAX];
    LOCK();
    bool linked = s_started && (s_state == WIFI_MGR_CONNECTED || s_state == WIFI_MGR_CONNECTING);
    s_want_connect = false;   // trước khi ngắt → STA_DISCONNECTED không retry
    s_switching = false;
    s_retry = 0;
    s_auto = false;
    bool changed = s_target_ssid[0] && saved_remove(s_target_ssid);   // chỉ quên mạng này
    int n = s_nsaved;
    memcpy(list, s_saved, sizeof(list));
    s_target_ssid[0] = '\0';
    s_target_pass[0] = '\0';
    s_ip[0] = '\0';
    s_rssi_valid = false;
    if (s_enabled) {
        s_state = WIFI_MGR_IDLE;
    }
    UNLOCK();

    if (linked) {
        esp_wifi_disconnect();
    }
    if (changed) {
        nvs_save_list(list, n);
    }
    post_notify();
    return ESP_OK;
}

bool wifi_mgr_is_saved(const char *ssid)
{
    if (!s_inited || !ssid || !ssid[0]) {
        return false;
    }
    LOCK();
    bool ok = saved_find(ssid) >= 0;
    UNLOCK();
    return ok;
}

void wifi_mgr_set_callback(wifi_mgr_cb_t cb, void *user)
{
    if (!s_mtx) {
        // trước wifi_mgr_init: chưa có task nào khác dùng, gán trực tiếp
        s_cb = cb;
        s_cb_user = user;
        return;
    }
    LOCK();
    s_cb = cb;
    s_cb_user = user;
    UNLOCK();
}
