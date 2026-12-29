// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Weather: thời tiết hiện tại + dự báo 5 ngày từ Open-Meteo với giao diện Dot-Matrix.
#include "apps/apps.h"
#include "apps/weather.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/kit.h"
#include "ui/theme.h"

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

#define WEATHER_LAT     "21.03"
#define WEATHER_LON     "105.85"
#define WEATHER_CITY    "Hanoi"

#define WEATHER_URL "https://api.open-meteo.com/v1/forecast?latitude=" WEATHER_LAT \
                    "&longitude=" WEATHER_LON \
                    "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m" \
                    "&daily=temperature_2m_max,temperature_2m_min,weather_code" \
                    "&timezone=auto&forecast_days=5"

#define HTTP_BUF_MAX    8192
#define HTTP_TIMEOUT_MS 10000
#define TASK_STACK      8192
#define TASK_PRIO       5
#define TASK_CORE       0
#define CACHE_MS        (10u * 60u * 1000u)
#define POLL_MS         1000
#define DAYS            5
#define RANGE_BAR_W     42

static const char *TAG = "weather";

typedef struct {
    int temp;
    int humidity;
    int wind;
    int code;
    int ndays;
    int tmax[DAYS];
    int tmin[DAYS];
    int dcode[DAYS];
    uint8_t dow[DAYS];
} weather_data_t;

typedef struct {
    bool ok;
    weather_data_t d;
} weather_result_t;

typedef enum { ERR_NONE, ERR_NO_NET, ERR_LOAD } weather_err_t;

static weather_data_t s_cache;
static bool s_cache_valid;
static uint32_t s_cache_tick;
static bool s_fetching;
static weather_err_t s_err;
static uint32_t s_version;
static uint32_t s_last_try;
static bool s_tried;

static struct {
    lv_obj_t *content;
    lv_obj_t *data_box;
    lv_obj_t *hero_icon;
    lv_obj_t *temp;
    lv_obj_t *desc;
    lv_obj_t *hilo;
    lv_obj_t *hum_val;
    lv_obj_t *hum_bar;
    lv_obj_t *wind_val;
    lv_obj_t *rows[DAYS];
    lv_obj_t *day_lbl[DAYS];
    lv_obj_t *day_icon[DAYS];
    lv_obj_t *min_lbl[DAYS];
    lv_obj_t *max_lbl[DAYS];
    lv_obj_t *bar_fill[DAYS];
    lv_obj_t *footer_lbl;
    lv_obj_t *status_box;
    lv_obj_t *status_msg;
    lv_obj_t *retry;
    lv_timer_t *poll;
} s_ui;

static void render(void);

const char *weather_text(int code)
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

static int day_of_week(int y, int m, int d)
{
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 1 || m > 12) return 0;
    if (m < 3) y -= 1;
    int r = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
    return r < 0 ? r + 7 : r;
}

static bool json_num(const cJSON *obj, const char *key, double *out)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(it)) return false;
    *out = it->valuedouble;
    return true;
}

static bool json_arr_num(const cJSON *arr, int i, int *out)
{
    const cJSON *it = cJSON_GetArrayItem(arr, i);
    if (!cJSON_IsNumber(it)) return false;
    *out = (int)lround(it->valuedouble);
    return true;
}

static bool parse_weather(const char *buf, int len, weather_data_t *d)
{
    cJSON *root = cJSON_ParseWithLength(buf, (size_t)len);
    if (!root) return false;
    bool ok = false;
    const cJSON *cur = cJSON_GetObjectItemCaseSensitive(root, "current");
    const cJSON *daily = cJSON_GetObjectItemCaseSensitive(root, "daily");
    double t, h, c, w;
    if (cJSON_IsObject(cur) && cJSON_IsObject(daily) &&
        json_num(cur, "temperature_2m", &t) && json_num(cur, "relative_humidity_2m", &h) &&
        json_num(cur, "weather_code", &c) && json_num(cur, "wind_speed_10m", &w)) {
        d->temp     = (int)lround(t);
        d->humidity = (int)lround(h);
        d->code     = (int)lround(c);
        d->wind     = (int)lround(w);

        const cJSON *times = cJSON_GetObjectItemCaseSensitive(daily, "time");
        const cJSON *tmax  = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
        const cJSON *tmin  = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
        const cJSON *codes = cJSON_GetObjectItemCaseSensitive(daily, "weather_code");
        if (cJSON_IsArray(times) && cJSON_IsArray(tmax) && cJSON_IsArray(tmin) && cJSON_IsArray(codes)) {
            int n = cJSON_GetArraySize(times);
            if (n > DAYS) n = DAYS;
            d->ndays = 0;
            for (int i = 0; i < n; i++) {
                const cJSON *ts = cJSON_GetArrayItem(times, i);
                int y = 0, m = 0, dd = 0;
                if (!cJSON_IsString(ts) || sscanf(ts->valuestring, "%d-%d-%d", &y, &m, &dd) != 3) break;
                if (!json_arr_num(tmax, i, &d->tmax[i]) || !json_arr_num(tmin, i, &d->tmin[i]) ||
                    !json_arr_num(codes, i, &d->dcode[i])) break;
                d->dow[i] = (uint8_t)day_of_week(y, m, dd);
                d->ndays = i + 1;
            }
            ok = d->ndays > 0;
        }
    }
    cJSON_Delete(root);
    return ok;
}

static int http_get(char *buf, int cap)
{
    esp_http_client_config_t cfg = {
        .url = WEATHER_URL,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .buffer_size_tx = 1024,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return -1;
    int result = -1;
    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK) {
        int64_t clen = esp_http_client_fetch_headers(client);
        int status = esp_http_client_get_status_code(client);
        if (clen >= 0 && status == 200 && clen < cap) {
            int n = esp_http_client_read_response(client, buf, cap - 1);
            if (n > 0) {
                buf[n] = '\0';
                result = n;
            }
        }
        esp_http_client_close(client);
    }
    esp_http_client_cleanup(client);
    return result;
}

static void apply_result(void *arg)
{
    weather_result_t *r = (weather_result_t *)arg;
    s_fetching = false;
    if (r->ok) {
        s_cache = r->d;
        s_cache_valid = true;
        s_cache_tick = lv_tick_get();
        s_err = ERR_NONE;
        s_version++;
    } else {
        s_err = (wifi_mgr_get_state() == WIFI_MGR_CONNECTED) ? ERR_LOAD : ERR_NO_NET;
    }
    free(r);
    if (s_ui.content) render();
}

static void fetch_task(void *arg)
{
    (void)arg;
    weather_result_t *res = calloc(1, sizeof(*res));
    char *buf = heap_caps_malloc(HTTP_BUF_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (res && buf) {
        int n = http_get(buf, HTTP_BUF_MAX);
        if (n > 0) res->ok = parse_weather(buf, n, &res->d);
    }
    heap_caps_free(buf);

    if (res) {
        if (lvgl_port_lock(0)) {
            if (lv_async_call(apply_result, res) != LV_RESULT_OK) {
                s_fetching = false;
                free(res);
            }
            lvgl_port_unlock();
        } else {
            free(res);
        }
    }
    vTaskDelete(NULL);
}

static void start_fetch(void)
{
    if (s_fetching) return;
    if (wifi_mgr_get_state() != WIFI_MGR_CONNECTED) {
        s_err = ERR_NO_NET;
        if (s_ui.content) render();
        return;
    }
    s_fetching = true;
    s_err = ERR_NONE;
    s_last_try = lv_tick_get();
    s_tried = true;
    if (s_ui.content) render();

    BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(
        fetch_task, "weather", TASK_STACK, NULL, TASK_PRIO, NULL, TASK_CORE,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ok != pdPASS) {
        s_fetching = false;
        s_err = ERR_LOAD;
        ESP_LOGE(TAG, "task create failed");
        if (s_ui.content) render();
    }
}

// ---------- Shared weather.h API ----------

bool weather_get_now(weather_now_t *out, uint32_t *age_ms)
{
    if (!s_cache_valid) return false;
    if (out) {
        out->temp = s_cache.temp;
        out->code = s_cache.code;
        out->has_hilo = s_cache.ndays > 0;
        out->tmax = s_cache.ndays > 0 ? s_cache.tmax[0] : s_cache.temp;
        out->tmin = s_cache.ndays > 0 ? s_cache.tmin[0] : s_cache.temp;
    }
    if (age_ms) *age_ms = lv_tick_elaps(s_cache_tick);
    return true;
}

void weather_refresh(uint32_t max_age_ms)
{
    if (s_fetching || wifi_mgr_get_state() != WIFI_MGR_CONNECTED) return;
    if (s_cache_valid && lv_tick_elaps(s_cache_tick) < max_age_ms) return;
    if (s_tried && lv_tick_elaps(s_last_try) < 120000u) return;
    start_fetch();
}

uint32_t weather_version(void) { return s_version; }

// ---------- DOT OS UI ----------

static void render(void)
{
    if (!s_ui.content) return;

    if (!s_cache_valid) {
        lv_obj_add_flag(s_ui.data_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ui.status_box, LV_OBJ_FLAG_HIDDEN);
        if (s_fetching) {
            lv_label_set_text(s_ui.status_msg, "Syncing Open-Meteo...");
            lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
        } else if (s_err == ERR_NO_NET) {
            lv_label_set_text(s_ui.status_msg, "No Wi-Fi connection");
            lv_obj_remove_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(s_ui.status_msg, "Failed to load weather");
            lv_obj_remove_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    lv_obj_add_flag(s_ui.status_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_ui.data_box, LV_OBJ_FLAG_HIDDEN);

    const weather_data_t *d = &s_cache;
    dot_icon_set_id(s_ui.hero_icon, dot_icon_for_wmo(d->code));

    char buf[48];
    snprintf(buf, sizeof(buf), "%d°", d->temp);
    lv_label_set_text(s_ui.temp, buf);
    lv_label_set_text(s_ui.desc, TR(weather_text(d->code)));
    if (d->ndays > 0) {
        snprintf(buf, sizeof(buf), "H:%d°  L:%d°", d->tmax[0], d->tmin[0]);
        lv_label_set_text(s_ui.hilo, buf);
    }

    snprintf(buf, sizeof(buf), "%d%%", d->humidity);
    lv_label_set_text(s_ui.hum_val, buf);
    dot_bar_set(s_ui.hum_bar, (uint8_t)(d->humidity > 100 ? 100 : (d->humidity < 0 ? 0 : d->humidity)));

    snprintf(buf, sizeof(buf), "%d km/h", d->wind);
    lv_label_set_text(s_ui.wind_val, buf);

    int gmin = d->tmin[0], gmax = d->tmax[0];
    for (int i = 1; i < d->ndays; i++) {
        if (d->tmin[i] < gmin) gmin = d->tmin[i];
        if (d->tmax[i] > gmax) gmax = d->tmax[i];
    }
    int span = gmax - gmin;
    if (span < 1) span = 1;
    const char **wd = i18n_day_names();

    for (int i = 0; i < DAYS; i++) {
        if (i >= d->ndays) {
            lv_obj_add_flag(s_ui.rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(s_ui.rows[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_ui.day_lbl[i], i == 0 ? TR("Today") : wd[d->dow[i] % 7]);
        dot_icon_set_id(s_ui.day_icon[i], dot_icon_for_wmo(d->dcode[i]));

        snprintf(buf, sizeof(buf), "%d°", d->tmin[i]);
        lv_label_set_text(s_ui.min_lbl[i], buf);
        snprintf(buf, sizeof(buf), "%d°", d->tmax[i]);
        lv_label_set_text(s_ui.max_lbl[i], buf);

        int x1 = ((d->tmin[i] - gmin) * RANGE_BAR_W) / span;
        int x2 = ((d->tmax[i] - gmin) * RANGE_BAR_W) / span;
        int w  = x2 - x1;
        if (w < 6) w = 6;
        if (x1 + w > RANGE_BAR_W) x1 = RANGE_BAR_W - w;
        lv_obj_set_x(s_ui.bar_fill[i], x1);
        lv_obj_set_width(s_ui.bar_fill[i], w);
    }

    uint32_t mins = lv_tick_elaps(s_cache_tick) / 60000u;
    if (s_fetching) {
        lv_label_set_text(s_ui.footer_lbl, "Updating...");
    } else if (mins == 0) {
        lv_label_set_text(s_ui.footer_lbl, WEATHER_CITY " · Updated now");
    } else {
        snprintf(buf, sizeof(buf), "%s · %um ago", WEATHER_CITY, (unsigned)mins);
        i18n_label_raw(s_ui.footer_lbl, buf);
    }
}

static void refresh_cb(lv_event_t *e) { (void)e; start_fetch(); }

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_cache_valid && !s_fetching && s_err == ERR_NO_NET &&
        wifi_mgr_get_state() == WIFI_MGR_CONNECTED) {
        start_fetch();
    } else if (s_cache_valid && s_ui.content) {
        render();
    }
}

static void content_del_cb(lv_event_t *e)
{
    if (s_ui.content == lv_event_get_target(e)) {
        if (s_ui.poll) lv_timer_delete(s_ui.poll);
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

static void weather_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_add_event_cb(content, content_del_cb, LV_EVENT_DELETE, NULL);
    lv_obj_set_style_pad_hor(content, 12, 0);
    lv_obj_set_style_pad_top(content, 4, 0);
    lv_obj_set_style_pad_bottom(content, 14, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(content, 8, 0);

    kit_title_button(content, LV_SYMBOL_REFRESH, theme_c_ink(), refresh_cb, NULL);

    // Status box (offline / loading)
    s_ui.status_box = kit_card(content);
    lv_obj_set_style_pad_all(s_ui.status_box, 16, 0);
    lv_obj_set_flex_align(s_ui.status_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_ui.status_box, 12, 0);
    dot_icon_create(s_ui.status_box, DOT_ICON_WEATHER, 40);
    s_ui.status_msg = lv_label_create(s_ui.status_box);
    lv_obj_set_style_text_font(s_ui.status_msg, &font_vi_12, 0);
    theme_apply_muted(s_ui.status_msg);
    s_ui.retry = kit_accent_button(s_ui.status_box, "Retry");
    lv_obj_add_event_cb(s_ui.retry, refresh_cb, LV_EVENT_CLICKED, NULL);

    // Data container
    s_ui.data_box = lv_obj_create(content);
    lv_obj_remove_style_all(s_ui.data_box);
    lv_obj_set_size(s_ui.data_box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_ui.data_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_ui.data_box, 8, 0);

    // 1. Hero Card
    lv_obj_t *hero = kit_card(s_ui.data_box);
    lv_obj_set_style_pad_all(hero, 12, 0);
    lv_obj_t *hrow = lv_obj_create(hero);
    lv_obj_remove_style_all(hrow);
    lv_obj_set_size(hrow, LV_PCT(100), 54);
    lv_obj_remove_flag(hrow, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    s_ui.temp = lv_label_create(hrow);
    lv_obj_set_style_text_font(s_ui.temp, &font_dot_48, 0);
    theme_apply_ink(s_ui.temp);
    lv_obj_align(s_ui.temp, LV_ALIGN_LEFT_MID, 0, 2);

    s_ui.hero_icon = dot_icon_create(hrow, DOT_ICON_PARTLY, 44);
    lv_obj_align(s_ui.hero_icon, LV_ALIGN_RIGHT_MID, -2, 0);

    lv_obj_t *sub = lv_obj_create(hero);
    lv_obj_remove_style_all(sub);
    lv_obj_set_size(sub, LV_PCT(100), 18);
    lv_obj_set_style_margin_top(sub, 4, 0);
    s_ui.desc = lv_label_create(sub);
    lv_obj_set_style_text_font(s_ui.desc, &font_vi_12, 0);
    theme_apply_ink(s_ui.desc);
    lv_obj_align(s_ui.desc, LV_ALIGN_LEFT_MID, 0, 0);

    s_ui.hilo = lv_label_create(sub);
    lv_obj_set_style_text_font(s_ui.hilo, &font_vi_12, 0);
    theme_apply_accent_text(s_ui.hilo);
    lv_obj_align(s_ui.hilo, LV_ALIGN_RIGHT_MID, 0, 0);

    // 2. Metrics 2 columns (Humidity + Wind)
    lv_obj_t *mrow = lv_obj_create(s_ui.data_box);
    lv_obj_remove_style_all(mrow);
    lv_obj_set_size(mrow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(mrow, 8, 0);

    lv_obj_t *c_hum = kit_card(mrow);
    lv_obj_set_flex_grow(c_hum, 1);
    lv_obj_set_style_pad_all(c_hum, 10, 0);
    lv_obj_set_style_pad_row(c_hum, 4, 0);
    lv_obj_t *hl = lv_label_create(c_hum);
    lv_obj_set_style_text_font(hl, &font_vi_12, 0);
    theme_apply_muted(hl);
    lv_label_set_text(hl, "Humidity");
    s_ui.hum_val = lv_label_create(c_hum);
    lv_obj_set_style_text_font(s_ui.hum_val, &font_dot_16, 0);
    theme_apply_ink(s_ui.hum_val);
    s_ui.hum_bar = dot_bar_create(c_hum, 10, 80, 5, true);

    lv_obj_t *c_wnd = kit_card(mrow);
    lv_obj_set_flex_grow(c_wnd, 1);
    lv_obj_set_style_pad_all(c_wnd, 10, 0);
    lv_obj_set_style_pad_row(c_wnd, 4, 0);
    lv_obj_t *wl = lv_label_create(c_wnd);
    lv_obj_set_style_text_font(wl, &font_vi_12, 0);
    theme_apply_muted(wl);
    lv_label_set_text(wl, "Wind");
    s_ui.wind_val = lv_label_create(c_wnd);
    lv_obj_set_style_text_font(s_ui.wind_val, &font_dot_16, 0);
    theme_apply_ink(s_ui.wind_val);

    // 3. 5-day Forecast Card
    kit_section_label(s_ui.data_box, "5-DAY FORECAST");
    lv_obj_t *fcard = kit_card(s_ui.data_box);
    lv_obj_set_style_pad_hor(fcard, 10, 0);
    lv_obj_set_style_pad_ver(fcard, 6, 0);
    lv_obj_set_style_pad_row(fcard, 6, 0);

    for (int i = 0; i < DAYS; i++) {
        lv_obj_t *r = lv_obj_create(fcard);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, LV_PCT(100), 22);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        s_ui.rows[i] = r;

        s_ui.day_lbl[i] = lv_label_create(r);
        lv_obj_set_style_text_font(s_ui.day_lbl[i], &font_vi_12, 0);
        theme_apply_ink(s_ui.day_lbl[i]);
        lv_obj_align(s_ui.day_lbl[i], LV_ALIGN_LEFT_MID, 0, 0);

        s_ui.day_icon[i] = dot_icon_create(r, DOT_ICON_PARTLY, 18);
        lv_obj_align(s_ui.day_icon[i], LV_ALIGN_LEFT_MID, 54, 0);

        s_ui.min_lbl[i] = lv_label_create(r);
        lv_obj_set_style_text_font(s_ui.min_lbl[i], &font_vi_12, 0);
        theme_apply_muted(s_ui.min_lbl[i]);
        lv_obj_align(s_ui.min_lbl[i], LV_ALIGN_RIGHT_MID, -(RANGE_BAR_W + 34), 0);

        lv_obj_t *track = lv_obj_create(r);
        lv_obj_remove_style_all(track);
        lv_obj_set_size(track, RANGE_BAR_W, 4);
        lv_obj_set_style_radius(track, 2, 0);
        lv_obj_set_style_bg_color(track, theme_c_dot_grid(), 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
        lv_obj_align(track, LV_ALIGN_RIGHT_MID, -28, 0);

        s_ui.bar_fill[i] = lv_obj_create(track);
        lv_obj_remove_style_all(s_ui.bar_fill[i]);
        lv_obj_set_height(s_ui.bar_fill[i], 4);
        lv_obj_set_style_radius(s_ui.bar_fill[i], 2, 0);
        lv_obj_set_style_bg_color(s_ui.bar_fill[i], theme_c_accent(), 0);
        lv_obj_set_style_bg_opa(s_ui.bar_fill[i], LV_OPA_COVER, 0);

        s_ui.max_lbl[i] = lv_label_create(r);
        lv_obj_set_style_text_font(s_ui.max_lbl[i], &font_vi_12, 0);
        theme_apply_ink(s_ui.max_lbl[i]);
        lv_obj_align(s_ui.max_lbl[i], LV_ALIGN_RIGHT_MID, 0, 0);
    }

    s_ui.footer_lbl = lv_label_create(s_ui.data_box);
    lv_obj_set_style_text_font(s_ui.footer_lbl, &font_vi_12, 0);
    theme_apply_muted(s_ui.footer_lbl);
    lv_obj_set_width(s_ui.footer_lbl, LV_PCT(100));
    lv_obj_set_style_text_align(s_ui.footer_lbl, LV_TEXT_ALIGN_CENTER, 0);

    s_ui.poll = lv_timer_create(poll_cb, POLL_MS, NULL);
    render();
    if (!s_cache_valid || lv_tick_elaps(s_cache_tick) >= CACHE_MS) start_fetch();
}

static void weather_destroy(void)
{
    if (s_ui.poll) lv_timer_delete(s_ui.poll);
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_weather = {
    .name    = "Weather",
    .icon    = LV_SYMBOL_IMAGE,
    .color   = LV_COLOR_MAKE(0xD7, 0x19, 0x21),
    .create  = weather_create,
    .destroy = weather_destroy,
};
