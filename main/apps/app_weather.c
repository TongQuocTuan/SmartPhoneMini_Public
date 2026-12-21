// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Weather: thời tiết hiện tại + 5 ngày từ Open-Meteo (không cần API key).
//
// Luồng dữ liệu (Review Focus 1 — không gọi LVGL ngoài task LVGL):
//   start_fetch() (task LVGL) → tạo FreeRTOS task "weather" (stack 8192, core 0) →
//   esp_http_client HTTPS (cert bundle) đọc vào bộ đệm ≤ 8 KB → cJSON → weather_data_t (heap) →
//   lvgl_port_lock(0) + lv_async_call(apply_result) + unlock → task tự xoá.
//   apply_result() chạy trong task LVGL: lưu cache (RAM, 10 phút), bỏ cờ s_fetching, rồi vẽ lại
//   UI NẾU app còn mở (s_ui.content != NULL).
//   - Task không giữ khoá nào khác khi lấy khoá LVGL; mọi bộ đệm / cJSON / client được giải
//     phóng trên mọi nhánh lỗi.
//   - s_fetching chỉ đọc/ghi trong ngữ cảnh LVGL (task LVGL hoặc đang giữ lvgl_port_lock) →
//     không bao giờ có 2 request song song, kể cả khi đóng rồi mở lại app giữa chừng.
//   - Đóng app khi đang tải: task vẫn chạy xong; destroy() đã xoá mọi con trỏ UI (s_ui) nên kết
//     quả chỉ vào cache, không chạm object nào. Nếu app đã MỞ LẠI giữa chừng, phiên mới KHÔNG tạo
//     request thứ hai (s_fetching) mà chờ chính request này → kết quả được hiển thị cho phiên
//     mới (bỏ kết quả theo "thế hệ" ở đây sẽ làm phiên mới kẹt ở "Loading..."). Vì vậy cổng an
//     toàn là s_ui.content != NULL (chỉ khác NULL khi có phiên UI sống), thay cho bộ đếm thế hệ.
//
// Vòng đời object: app_mgr xoá object ~300 ms SAU destroy(); handler LV_EVENT_DELETE của content
// chỉ xoá con trỏ khi content bị xoá đúng là content đang lưu (an toàn khi mở lại app nhanh).
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "sys/wifi_mgr.h"
#include "apps/weather.h"
#include "ui/theme.h"

// ---------- Vị trí (đổi ở đây) ----------
#define WEATHER_LAT     "21.03"
#define WEATHER_LON     "105.85"
#define WEATHER_CITY    "Hanoi"

#define WEATHER_URL "https://api.open-meteo.com/v1/forecast?latitude=" WEATHER_LAT \
                    "&longitude=" WEATHER_LON \
                    "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m" \
                    "&daily=temperature_2m_max,temperature_2m_min,weather_code" \
                    "&timezone=Asia%2FBangkok&forecast_days=5"

#define HTTP_BUF_MAX        8192            // phản hồi thực tế ~1.5 KB
#define HTTP_TIMEOUT_MS     10000
#define TASK_STACK          8192
#define TASK_PRIO           5
#define TASK_CORE           0
#define CACHE_MS            (10u * 60u * 1000u)
#define POLL_MS             1000
#define DAYS                5
#define RANGE_BAR_W         40
#define DEG                 "\xC2\xB0"      // "°" (U+00B0 có trong Montserrat của LVGL)

// LVGL 9.3 đổi tên enum long mode (9.2: LV_LABEL_LONG_DOT)
#if (LVGL_VERSION_MAJOR > 9) || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
#define LBL_DOTS  LV_LABEL_LONG_MODE_DOTS
#else
#define LBL_DOTS  LV_LABEL_LONG_DOT
#endif

static const char *TAG = "weather";

typedef struct {
    int temp;                   // °C (làm tròn)
    int humidity;               // %
    int wind;                   // km/h
    int code;                   // mã WMO
    int ndays;
    int tmax[DAYS];
    int tmin[DAYS];
    int dcode[DAYS];
    uint8_t dow[DAYS];          // 0 = Sunday
} weather_data_t;

typedef struct {
    bool ok;
    weather_data_t d;
} weather_result_t;

typedef enum { ERR_NONE, ERR_NO_NET, ERR_LOAD } weather_err_t;

// ---------- Trạng thái chỉ dùng trong ngữ cảnh LVGL ----------
static weather_data_t s_cache;
static bool s_cache_valid;
static uint32_t s_cache_tick;           // lv_tick lúc nhận dữ liệu
static bool s_fetching;
static weather_err_t s_err;
static uint32_t s_version;              // tang moi lan co du lieu moi (widget man khoa)
static uint32_t s_last_try;
static bool s_tried;

static struct {
    lv_obj_t *content;
    lv_obj_t *data_box;
    lv_obj_t *temp;
    lv_obj_t *desc;
    lv_obj_t *hilo;
    lv_obj_t *humidity;
    lv_obj_t *wind;
    lv_obj_t *rows[DAYS];
    lv_obj_t *day_lbl[DAYS];
    lv_obj_t *cond_lbl[DAYS];
    lv_obj_t *min_lbl[DAYS];
    lv_obj_t *max_lbl[DAYS];
    lv_obj_t *bar_fill[DAYS];
    lv_obj_t *footer_lbl;
    lv_obj_t *status_box;
    lv_obj_t *status_icon;
    lv_obj_t *status_msg;
    lv_obj_t *spinner;
    lv_obj_t *retry;
    lv_timer_t *poll;
} s_ui;

static void render(void);

// =====================================================================
// Phần chạy trên task "weather" (KHÔNG gọi LVGL ngoài khoá)
// =====================================================================

// Bảng WMO rút gọn
static const char *wmo_text(int code)
{
    if (code == 0) return "Clear";
    if (code >= 1 && code <= 3) return "Partly cloudy";
    if (code == 45 || code == 48) return "Fog";
    if (code >= 51 && code <= 57) return "Drizzle";
    if (code >= 61 && code <= 67) return "Rain";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "Snow";
    if (code >= 80 && code <= 82) return "Showers";
    if (code >= 95 && code <= 99) return "Thunderstorm";
    return "-";
}

// Thứ trong tuần (0 = Sunday), thuật toán Sakamoto
static int day_of_week(int y, int m, int d)
{
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 1 || m > 12) {
        return 0;
    }
    if (m < 3) {
        y -= 1;
    }
    int r = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
    return r < 0 ? r + 7 : r;
}

static bool json_num(const cJSON *obj, const char *key, double *out)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(it)) {
        return false;
    }
    *out = it->valuedouble;
    return true;
}

static bool json_arr_num(const cJSON *arr, int i, int *out)
{
    const cJSON *it = cJSON_GetArrayItem(arr, i);
    if (!cJSON_IsNumber(it)) {
        return false;
    }
    *out = (int)lround(it->valuedouble);
    return true;
}

static bool parse_weather(const char *buf, int len, weather_data_t *d)
{
    cJSON *root = cJSON_ParseWithLength(buf, (size_t)len);
    if (!root) {
        return false;
    }
    bool ok = false;
    const cJSON *cur = cJSON_GetObjectItemCaseSensitive(root, "current");
    const cJSON *daily = cJSON_GetObjectItemCaseSensitive(root, "daily");
    double t, h, c, w;
    if (cJSON_IsObject(cur) && cJSON_IsObject(daily) &&
        json_num(cur, "temperature_2m", &t) && json_num(cur, "relative_humidity_2m", &h) &&
        json_num(cur, "weather_code", &c) && json_num(cur, "wind_speed_10m", &w)) {
        d->temp = (int)lround(t);
        d->humidity = (int)lround(h);
        d->code = (int)lround(c);
        d->wind = (int)lround(w);

        const cJSON *times = cJSON_GetObjectItemCaseSensitive(daily, "time");
        const cJSON *tmax = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
        const cJSON *tmin = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
        const cJSON *codes = cJSON_GetObjectItemCaseSensitive(daily, "weather_code");
        if (cJSON_IsArray(times) && cJSON_IsArray(tmax) && cJSON_IsArray(tmin) && cJSON_IsArray(codes)) {
            int n = cJSON_GetArraySize(times);
            if (n > DAYS) {
                n = DAYS;
            }
            d->ndays = 0;
            for (int i = 0; i < n; i++) {
                const cJSON *ts = cJSON_GetArrayItem(times, i);
                int y = 0, m = 0, dd = 0;
                if (!cJSON_IsString(ts) || sscanf(ts->valuestring, "%d-%d-%d", &y, &m, &dd) != 3) {
                    break;
                }
                if (!json_arr_num(tmax, i, &d->tmax[i]) || !json_arr_num(tmin, i, &d->tmin[i]) ||
                    !json_arr_num(codes, i, &d->dcode[i])) {
                    break;
                }
                d->dow[i] = (uint8_t)day_of_week(y, m, dd);
                d->ndays = i + 1;
            }
            ok = d->ndays > 0;
        }
    }
    cJSON_Delete(root);
    return ok;
}

// GET WEATHER_URL vào buf (kết thúc '\0'). Trả về số byte, < 0 nếu lỗi.
static int http_get(char *buf, int cap)
{
    esp_http_client_config_t cfg = {
        .url = WEATHER_URL,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .buffer_size_tx = 1024,         // URL dài ~210 ký tự: dư chỗ cho dòng request + header
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return -1;
    }
    int result = -1;
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "open: %s", esp_err_to_name(err));
    } else {
        int64_t clen = esp_http_client_fetch_headers(client);
        int status = esp_http_client_get_status_code(client);
        if (clen < 0 || status != 200) {
            ESP_LOGW(TAG, "HTTP status %d (len %lld)", status, (long long)clen);
        } else if (clen >= cap) {
            ESP_LOGW(TAG, "response too large (%lld)", (long long)clen);
        } else {
            int n = esp_http_client_read_response(client, buf, cap - 1);
            if (n <= 0) {
                ESP_LOGW(TAG, "empty response");
            } else if (n >= cap - 1 && !esp_http_client_is_complete_data_received(client)) {
                ESP_LOGW(TAG, "response truncated");
            } else {
                buf[n] = '\0';
                result = n;
            }
        }
        esp_http_client_close(client);
    }
    esp_http_client_cleanup(client);
    return result;
}

static void apply_result(void *arg);

static void weather_task(void *arg)
{
    (void)arg;
    weather_result_t *res = calloc(1, sizeof(*res));
    if (res) {
        char *buf = heap_caps_malloc(HTTP_BUF_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buf) {
            buf = malloc(HTTP_BUF_MAX);
        }
        if (buf) {
            int n = http_get(buf, HTTP_BUF_MAX);
            res->ok = n > 0 && parse_weather(buf, n, &res->d);
            free(buf);
        }
        if (!res->ok) {
            ESP_LOGW(TAG, "fetch failed");
        }
    }

    // Không giữ khoá nào khác ở đây. lvgl_port_lock(0) = chờ tới khi có khoá.
    if (lvgl_port_lock(0)) {
        if (res && lv_async_call(apply_result, res) == LV_RESULT_OK) {
            res = NULL;                 // apply_result sở hữu và free
        } else {
            apply_result(NULL);         // hết bộ nhớ: báo lỗi ngay (đang giữ khoá LVGL)
        }
        lvgl_port_unlock();
    }
    free(res);
    vTaskDeleteWithCaps(NULL);   // stack PSRAM (task chỉ dùng mạng, không ghi flash)
}

// =====================================================================
// Phần chạy trong ngữ cảnh LVGL
// =====================================================================

static bool cache_fresh(void)
{
    return s_cache_valid && lv_tick_elaps(s_cache_tick) < CACHE_MS;
}

static void apply_result(void *arg)
{
    weather_result_t *res = (weather_result_t *)arg;
    s_fetching = false;
    if (res && res->ok) {
        s_cache = res->d;
        s_cache_valid = true;
        s_cache_tick = lv_tick_get();
        s_err = ERR_NONE;
        s_version++;
    } else {
        s_err = ERR_LOAD;
    }
    free(res);
    render();                           // no-op nếu app đã đóng (s_ui.content == NULL)
}

static void start_fetch(void)
{
    if (s_fetching) {
        render();                       // đã có request đang chạy → chờ kết quả của nó
        return;
    }
    if (wifi_mgr_get_state() != WIFI_MGR_CONNECTED) {
        s_err = ERR_NO_NET;
        render();
        return;
    }
    s_fetching = true;
    s_err = ERR_NONE;
    s_tried = true;
    s_last_try = lv_tick_get();
    if (xTaskCreatePinnedToCoreWithCaps(weather_task, "weather", TASK_STACK, NULL, TASK_PRIO, NULL, TASK_CORE, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "cannot create task");
        s_fetching = false;
        s_err = ERR_LOAD;
    }
    render();
}

// ---------- Vẽ ----------

static void set_text_if_changed(lv_obj_t *lbl, const char *txt)
{
    if (lbl && strcmp(lv_label_get_text(lbl), txt) != 0) {
        lv_label_set_text(lbl, txt);
    }
}

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (!obj) {
        return;
    }
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void render_footer(void)
{
    char buf[48];
    if (s_fetching) {
        snprintf(buf, sizeof(buf), "Updating...");
    } else if (s_err == ERR_NO_NET) {
        snprintf(buf, sizeof(buf), "%s", TR("No internet connection  " LV_SYMBOL_REFRESH));
    } else if (s_err == ERR_LOAD) {
        snprintf(buf, sizeof(buf), "%s", TR("Couldn't load weather  " LV_SYMBOL_REFRESH));
    } else {
        unsigned min = (unsigned)(lv_tick_elaps(s_cache_tick) / 60000u);
        if (min == 0) {
            snprintf(buf, sizeof(buf), "%s", TR("Updated just now  " LV_SYMBOL_REFRESH));
        } else {
            snprintf(buf, sizeof(buf), TR("Updated %u min ago  " LV_SYMBOL_REFRESH), min);
        }
    }
    set_text_if_changed(s_ui.footer_lbl, buf);
}

static void render_data(void)
{
    const weather_data_t *d = &s_cache;
    char buf[32];
    snprintf(buf, sizeof(buf), "%d" DEG, d->temp);
    set_text_if_changed(s_ui.temp, buf);
    set_text_if_changed(s_ui.desc, wmo_text(d->code));
    if (d->ndays > 0) {
        snprintf(buf, sizeof(buf), TR("H:%d" DEG "   L:%d" DEG), d->tmax[0], d->tmin[0]);
    } else {
        buf[0] = '\0';
    }
    set_text_if_changed(s_ui.hilo, buf);
    snprintf(buf, sizeof(buf), "%d%%", d->humidity);
    set_text_if_changed(s_ui.humidity, buf);
    snprintf(buf, sizeof(buf), "%d km/h", d->wind);
    set_text_if_changed(s_ui.wind, buf);

    // Thanh nhiệt độ kiểu iOS: vị trí/độ dài theo khoảng min..max của cả tuần
    int wmin = 1000, wmax = -1000;
    for (int i = 0; i < d->ndays; i++) {
        if (d->tmin[i] < wmin) wmin = d->tmin[i];
        if (d->tmax[i] > wmax) wmax = d->tmax[i];
    }
    int span = wmax - wmin;
    if (span < 1) {
        span = 1;
    }

    static const char *const k_dow[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    for (int i = 0; i < DAYS; i++) {
        if (i >= d->ndays) {
            set_hidden(s_ui.rows[i], true);
            continue;
        }
        set_hidden(s_ui.rows[i], false);
        set_text_if_changed(s_ui.day_lbl[i], i == 0 ? "Today" : k_dow[d->dow[i] % 7]);
        set_text_if_changed(s_ui.cond_lbl[i], wmo_text(d->dcode[i]));
        snprintf(buf, sizeof(buf), "%d" DEG, d->tmin[i]);
        set_text_if_changed(s_ui.min_lbl[i], buf);
        snprintf(buf, sizeof(buf), "%d" DEG, d->tmax[i]);
        set_text_if_changed(s_ui.max_lbl[i], buf);

        int x = (d->tmin[i] - wmin) * RANGE_BAR_W / span;
        int w = (d->tmax[i] - d->tmin[i]) * RANGE_BAR_W / span;
        if (w < 6) w = 6;
        if (x + w > RANGE_BAR_W) x = RANGE_BAR_W - w;
        if (x < 0) x = 0;
        lv_obj_set_pos(s_ui.bar_fill[i], x, 0);
        lv_obj_set_width(s_ui.bar_fill[i], w);
    }
}

static void render(void)
{
    if (!s_ui.content) {
        return;                         // app đã đóng
    }
    if (s_cache_valid) {
        set_hidden(s_ui.status_box, true);
        set_hidden(s_ui.data_box, false);
        render_data();
        render_footer();
        return;
    }
    set_hidden(s_ui.data_box, true);
    set_hidden(s_ui.status_box, false);
    bool loading = s_fetching || s_err == ERR_NONE;
    set_hidden(s_ui.spinner, !loading);
    set_hidden(s_ui.status_icon, loading);
    set_hidden(s_ui.retry, loading);
    if (loading) {
        set_text_if_changed(s_ui.status_msg, "Loading...");
    } else if (s_err == ERR_NO_NET) {
        set_text_if_changed(s_ui.status_icon, LV_SYMBOL_WIFI);
        set_text_if_changed(s_ui.status_msg, "No internet connection");
    } else {
        set_text_if_changed(s_ui.status_icon, LV_SYMBOL_WARNING);
        set_text_if_changed(s_ui.status_msg, "Couldn't load weather");
    }
}

// ---------- Sự kiện ----------

static void retry_cb(lv_event_t *e)
{
    (void)e;
    start_fetch();
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_fetching) {
        bool connected = wifi_mgr_get_state() == WIFI_MGR_CONNECTED;
        if (s_err == ERR_NO_NET && connected) {
            start_fetch();              // vừa có mạng → tự tải
            return;
        }
        if (s_err == ERR_NONE && s_cache_valid && !cache_fresh() && connected) {
            start_fetch();              // cache hết hạn trong lúc app mở
            return;
        }
    }
    if (s_cache_valid) {
        render_footer();                // "Updated N min ago"
    }
}

static void content_deleted_cb(lv_event_t *e)
{
    if (s_ui.content == lv_event_get_target(e)) {
        if (s_ui.poll) {
            lv_timer_delete(s_ui.poll);
        }
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

// ---------- Dựng UI ----------

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_opa_t opa)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    if (opa != LV_OPA_COVER) {
        lv_obj_set_style_text_opa(l, opa, 0);
    }
    return l;
}

static lv_obj_t *make_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *make_card(lv_obj_t *parent)
{
    lv_obj_t *c = make_box(parent);
    theme_apply_glass(c);
    lv_obj_set_style_radius(c, 18, 0);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    return c;
}

static lv_obj_t *make_info_cell(lv_obj_t *card, const char *title)
{
    lv_obj_t *cell = make_box(card);
    lv_obj_set_flex_grow(cell, 1);
    lv_obj_set_height(cell, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(cell, 2, 0);
    lv_obj_t *t = make_label(cell, &font_vi_14, LV_OPA_60);
    lv_label_set_text(t, title);
    return make_label(cell, &font_vi_20, LV_OPA_COVER);
}

static void build_forecast_row(lv_obj_t *card, int i)
{
    lv_obj_t *row = make_box(card);
    s_ui.rows[i] = row;
    lv_obj_set_size(row, LV_PCT(100), 30);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);
    if (i > 0) {
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_white(), 0);
        lv_obj_set_style_border_opa(row, LV_OPA_20, 0);
    }

    s_ui.day_lbl[i] = make_label(row, &font_vi_14, LV_OPA_COVER);
    lv_obj_set_width(s_ui.day_lbl[i], 42);

    s_ui.cond_lbl[i] = make_label(row, &font_vi_14, LV_OPA_70);
    lv_obj_set_flex_grow(s_ui.cond_lbl[i], 1);
    lv_obj_set_height(s_ui.cond_lbl[i], 16);               // 1 dòng → LONG_DOT cắt "..."
    lv_label_set_long_mode(s_ui.cond_lbl[i], LBL_DOTS);

    s_ui.min_lbl[i] = make_label(row, &font_vi_14, LV_OPA_60);
    lv_obj_set_width(s_ui.min_lbl[i], 30);
    lv_obj_set_style_text_align(s_ui.min_lbl[i], LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t *track = make_box(row);
    lv_obj_set_size(track, RANGE_BAR_W, 4);
    lv_obj_set_style_radius(track, 2, 0);
    lv_obj_set_style_bg_color(track, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_20, 0);

    lv_obj_t *fill = make_box(track);
    s_ui.bar_fill[i] = fill;
    lv_obj_set_size(fill, RANGE_BAR_W, 4);
    lv_obj_set_style_radius(fill, 2, 0);
    lv_obj_set_style_bg_color(fill, THEME_GREEN, 0);
    lv_obj_set_style_bg_grad_color(fill, THEME_ORANGE, 0);
    lv_obj_set_style_bg_grad_dir(fill, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);

    s_ui.max_lbl[i] = make_label(row, &font_vi_14, LV_OPA_COVER);
    lv_obj_set_width(s_ui.max_lbl[i], 30);
    lv_obj_set_style_text_align(s_ui.max_lbl[i], LV_TEXT_ALIGN_RIGHT, 0);
}

static void build_data_box(lv_obj_t *content)
{
    lv_obj_t *box = make_box(content);
    s_ui.data_box = box;
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(box, 8, 0);
    lv_obj_set_style_pad_bottom(box, 12, 0);
    lv_obj_set_style_pad_row(box, 8, 0);

    // Hero: thành phố, nhiệt độ lớn, mô tả, cao/thấp
    lv_obj_t *hero = make_box(box);
    lv_obj_set_size(hero, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(hero, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(hero, 0, 0);

    lv_obj_t *city = make_label(hero, &font_vi_20, LV_OPA_COVER);
    lv_label_set_text(city, WEATHER_CITY);
    s_ui.temp = make_label(hero, &lv_font_montserrat_48, LV_OPA_COVER);
    s_ui.desc = make_label(hero, &font_vi_14, LV_OPA_90);
    s_ui.hilo = make_label(hero, &font_vi_14, LV_OPA_COVER);

    // Độ ẩm + gió
    lv_obj_t *info = make_card(box);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(info, 8, 0);
    s_ui.humidity = make_info_cell(info, LV_SYMBOL_TINT " HUMIDITY");
    s_ui.wind = make_info_cell(info, "WIND");

    // Dự báo 5 ngày
    lv_obj_t *fc = make_card(box);
    lv_obj_set_flex_flow(fc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_ver(fc, 8, 0);
    lv_obj_set_style_pad_row(fc, 0, 0);
    lv_obj_t *hdr = make_label(fc, &font_vi_14, LV_OPA_60);
    lv_label_set_text(hdr, "5-DAY FORECAST");
    lv_obj_set_style_pad_bottom(hdr, 4, 0);
    for (int i = 0; i < DAYS; i++) {
        build_forecast_row(fc, i);
    }

    // Chân: thời điểm cập nhật; chạm = tải lại
    lv_obj_t *footer = make_box(box);
    lv_obj_add_flag(footer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(footer, LV_SIZE_CONTENT, 28);
    lv_obj_set_style_pad_hor(footer, 12, 0);
    lv_obj_set_style_radius(footer, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(footer, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(footer, LV_OPA_20, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(footer, 6);
    lv_obj_add_event_cb(footer, retry_cb, LV_EVENT_CLICKED, NULL);
    s_ui.footer_lbl = make_label(footer, &font_vi_14, LV_OPA_70);
    lv_obj_center(s_ui.footer_lbl);
}

static void build_status_box(lv_obj_t *content, int32_t h)
{
    lv_obj_t *box = make_box(content);
    s_ui.status_box = box;
    lv_obj_set_size(box, LV_PCT(100), h);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(box, 12, 0);
    lv_obj_set_style_pad_bottom(box, 24, 0);

    s_ui.spinner = lv_spinner_create(box);
    lv_spinner_set_anim_params(s_ui.spinner, 1000, 270);
    lv_obj_set_size(s_ui.spinner, 40, 40);
    lv_obj_set_style_arc_width(s_ui.spinner, 4, 0);
    lv_obj_set_style_arc_width(s_ui.spinner, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_ui.spinner, lv_color_white(), 0);
    lv_obj_set_style_arc_opa(s_ui.spinner, LV_OPA_20, 0);
    lv_obj_set_style_arc_color(s_ui.spinner, lv_color_white(), LV_PART_INDICATOR);

    s_ui.status_icon = make_label(box, &font_vi_28, LV_OPA_80);
    s_ui.status_msg = make_label(box, &font_vi_14, LV_OPA_COVER);

    lv_obj_t *btn = make_box(box);
    s_ui.retry = btn;
    theme_apply_glass_button(btn);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(btn, 96, 34);
    lv_obj_set_ext_click_area(btn, 6);
    lv_obj_add_event_cb(btn, retry_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = make_label(btn, &font_vi_14, LV_OPA_COVER);
    lv_label_set_text(l, LV_SYMBOL_REFRESH " Retry");
    lv_obj_center(l);
}

static void weather_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_add_event_cb(content, content_deleted_cb, LV_EVENT_DELETE, NULL);

    lv_obj_update_layout(content);
    int32_t h = lv_obj_get_content_height(content);

    build_data_box(content);
    build_status_box(content, h);

    // Lỗi lần trước không giữ lại khi mở app: thử lại ngay nếu cần
    if (s_err != ERR_NONE && !s_fetching) {
        s_err = ERR_NONE;
    }
    if (!cache_fresh()) {
        start_fetch();                  // tự render
    } else {
        render();
    }
    s_ui.poll = lv_timer_create(poll_cb, POLL_MS, NULL);
}

static void weather_destroy(void)
{
    if (s_ui.poll) {
        lv_timer_delete(s_ui.poll);
    }
    // Request đang chạy (nếu có) vẫn chạy xong và chỉ cập nhật cache.
    memset(&s_ui, 0, sizeof(s_ui));
}

// ---------- API cho widget (apps/weather.h) ----------

bool weather_get_now(weather_now_t *out, uint32_t *age_ms)
{
    if (!s_cache_valid) {
        return false;
    }
    out->temp = s_cache.temp;
    out->code = s_cache.code;
    out->has_hilo = s_cache.ndays > 0;
    out->tmax = s_cache.tmax[0];
    out->tmin = s_cache.tmin[0];
    if (age_ms) {
        *age_ms = lv_tick_elaps(s_cache_tick);
    }
    return true;
}

void weather_refresh(uint32_t max_age_ms)
{
    if (s_fetching || (s_cache_valid && lv_tick_elaps(s_cache_tick) < max_age_ms)) {
        return;
    }
    if (s_tried && lv_tick_elaps(s_last_try) < 120000) {
        return;   // vua thu (loi mang): khong goi lien tuc
    }
    if (wifi_mgr_get_state() != WIFI_MGR_CONNECTED) {
        return;
    }
    start_fetch();
}

uint32_t weather_version(void)
{
    return s_version;
}

const char *weather_text(int code)
{
    return wmo_text(code);
}

const app_desc_t app_weather = {
    .name = "Weather",
    .icon = LV_SYMBOL_TINT,
    .color = LV_COLOR_MAKE(0x32, 0xAD, 0xE6),
    .create = weather_create,
    .destroy = weather_destroy,
};
