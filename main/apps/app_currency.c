// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Currency: quy đổi 8 đồng tiền theo tỷ giá open.er-api.com (gốc USD, không cần key).
// Luồng dữ liệu giống Weather: start_fetch() (task LVGL) → task "currency" (8192, core 0) →
// HTTPS (cert bundle) vào bộ đệm ≤ 16 KB PSRAM → cJSON → mảng tỷ giá → lvgl_port_lock +
// lv_async_call(apply_result). Cổng an toàn: s_ui.content != NULL (app còn mở). Cache 1 giờ (RAM).
// UI: thẻ trên = số tiền (chạm → bàn phím số) + dropdown đồng gốc; thẻ dưới = 7 đồng còn lại
// (%.2f, VND/JPY/KRW %.0f); chân "Updated N min ago" (chạm = tải lại). Lỗi → "Couldn't load rates"
// + Retry; không mạng → "No internet connection".
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <stdbool.h>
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
#include "ui/kit.h"
#include "ui/theme.h"

static const char *TAG = "currency";

#define RATES_URL       "https://open.er-api.com/v6/latest/USD"
#define HTTP_BUF_MAX    (16 * 1024)
#define HTTP_TIMEOUT_MS 10000
#define CACHE_MS        (60u * 60u * 1000u)
#define TASK_STACK      8192
#define N_CUR           8
#define KB_H            120

static const char *const k_code[N_CUR] = {"USD", "EUR", "VND", "JPY", "GBP", "CNY", "KRW", "THB"};
static const bool k_no_dec[N_CUR] = {false, false, true, true, false, false, true, false};

typedef struct {
    bool ok;
    double rate[N_CUR];   // 1 USD = rate[i] đơn vị
} rates_result_t;

typedef enum { ERR_NONE, ERR_NO_NET, ERR_LOAD } cur_err_t;

static double s_rate[N_CUR];
static bool s_cache_valid;
static uint32_t s_cache_tick;
static bool s_fetching;
static cur_err_t s_err;
static int s_base = 0;              // giữ giữa các lần mở
static char s_amount[16] = "1";

static struct {
    lv_obj_t *content;
    lv_obj_t *data_box;
    lv_obj_t *ta;
    lv_obj_t *base_dd;
    lv_obj_t *val[N_CUR];          // hàng theo chỉ số đồng tiền (hàng của đồng gốc bị ẩn)
    lv_obj_t *row[N_CUR];
    lv_obj_t *footer;
    lv_obj_t *status_box;
    lv_obj_t *spinner;
    lv_obj_t *status_icon;
    lv_obj_t *status_msg;
    lv_obj_t *retry;
    lv_obj_t *kb;
    lv_timer_t *poll;
} s_ui;

static void render(void);

// ---------- Task tải ----------

static int http_get(char *buf, int cap)
{
    esp_http_client_config_t cfg = {
        .url = RATES_URL,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = HTTP_TIMEOUT_MS,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return -1;
    }
    int total = -1;
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "open: %s", esp_err_to_name(err));
    } else {
        int64_t clen = esp_http_client_fetch_headers(client);
        int status = esp_http_client_get_status_code(client);
        if (status != 200 || clen >= cap) {
            ESP_LOGW(TAG, "HTTP status %d (len %lld)", status, (long long)clen);
        } else {
            // Đọc tới hết (có hoặc không có Content-Length / chunked)
            total = 0;
            while (total < cap - 1) {
                int n = esp_http_client_read(client, buf + total, cap - 1 - total);
                if (n < 0) {
                    total = -1;
                    break;
                }
                if (n == 0) {
                    break;
                }
                total += n;
            }
            if (total >= cap - 1) {
                ESP_LOGW(TAG, "response too large");
                total = -1;
            } else if (total > 0) {
                buf[total] = '\0';
            }
        }
        esp_http_client_close(client);
    }
    esp_http_client_cleanup(client);
    return total;
}

static bool parse_rates(const char *buf, int len, double *out)
{
    cJSON *root = cJSON_ParseWithLength(buf, (size_t)len);
    if (!root) {
        return false;
    }
    bool ok = false;
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(root, "result");
    const cJSON *rates = cJSON_GetObjectItemCaseSensitive(root, "rates");
    if (cJSON_IsString(res) && strcmp(res->valuestring, "success") == 0 && cJSON_IsObject(rates)) {
        ok = true;
        for (int i = 0; i < N_CUR; i++) {
            const cJSON *r = cJSON_GetObjectItemCaseSensitive(rates, k_code[i]);
            if (!cJSON_IsNumber(r) || r->valuedouble <= 0) {
                ok = false;
                break;
            }
            out[i] = r->valuedouble;
        }
    }
    cJSON_Delete(root);
    return ok;
}

static void apply_result(void *arg);

static void currency_task(void *arg)
{
    (void)arg;
    rates_result_t *res = calloc(1, sizeof(*res));
    if (res) {
        char *buf = heap_caps_malloc(HTTP_BUF_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (buf) {
            int n = http_get(buf, HTTP_BUF_MAX);
            res->ok = n > 0 && parse_rates(buf, n, res->rate);
            heap_caps_free(buf);
        }
        ESP_LOGI(TAG, "fetch %s", res->ok ? "ok" : "failed");
    }
    if (lvgl_port_lock(0)) {
        if (res && lv_async_call(apply_result, res) == LV_RESULT_OK) {
            res = NULL;
        } else {
            apply_result(NULL);
        }
        lvgl_port_unlock();
    }
    free(res);
    vTaskDeleteWithCaps(NULL);   // stack PSRAM (task chỉ dùng mạng, không ghi flash)
}

// ---------- Ngữ cảnh LVGL ----------

static bool cache_fresh(void)
{
    return s_cache_valid && lv_tick_elaps(s_cache_tick) < CACHE_MS;
}

static void apply_result(void *arg)
{
    rates_result_t *res = (rates_result_t *)arg;
    s_fetching = false;
    if (res && res->ok) {
        memcpy(s_rate, res->rate, sizeof(s_rate));
        s_cache_valid = true;
        s_cache_tick = lv_tick_get();
        s_err = ERR_NONE;
    } else {
        s_err = ERR_LOAD;
    }
    free(res);
    render();
}

static void start_fetch(void)
{
    if (s_fetching) {
        render();
        return;
    }
    if (wifi_mgr_get_state() != WIFI_MGR_CONNECTED) {
        s_err = ERR_NO_NET;
        ESP_LOGI(TAG, "no internet connection");
        render();
        return;
    }
    s_fetching = true;
    s_err = ERR_NONE;
    if (xTaskCreatePinnedToCoreWithCaps(currency_task, "currency", TASK_STACK, NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "cannot create task");
        s_fetching = false;
        s_err = ERR_LOAD;
    }
    render();
}

static void set_hidden(lv_obj_t *o, bool h)
{
    if (h) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static void render_values(void)
{
    double amount = strtod(s_amount, NULL);
    for (int i = 0; i < N_CUR; i++) {
        set_hidden(s_ui.row[i], i == s_base);
        if (i == s_base) {
            continue;
        }
        double v = amount / s_rate[s_base] * s_rate[i];
        char buf[32];
        snprintf(buf, sizeof(buf), k_no_dec[i] ? "%.0f" : "%.2f", v);
        lv_label_set_text(s_ui.val[i], buf);
    }
}

static void render_footer(void)
{
    uint32_t min = lv_tick_elaps(s_cache_tick) / 60000u;
    if (s_fetching) {
        lv_label_set_text(s_ui.footer, "Updating...");
    } else if (min == 0) {
        lv_label_set_text(s_ui.footer, "Updated just now");
    } else {
        lv_label_set_text_fmt(s_ui.footer, "Updated %u min ago", (unsigned)min);
    }
}

static void render(void)
{
    if (!s_ui.content) {
        return;
    }
    if (s_cache_valid) {
        set_hidden(s_ui.status_box, true);
        set_hidden(s_ui.data_box, false);
        render_values();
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
        lv_label_set_text(s_ui.status_msg, "Loading...");
    } else if (s_err == ERR_NO_NET) {
        lv_label_set_text(s_ui.status_icon, LV_SYMBOL_WIFI);
        lv_label_set_text(s_ui.status_msg, "No internet connection");
    } else {
        lv_label_set_text(s_ui.status_icon, LV_SYMBOL_WARNING);
        lv_label_set_text(s_ui.status_msg, "Couldn't load rates");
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
        if ((s_err == ERR_NO_NET && connected) || (s_cache_valid && !cache_fresh() && connected)) {
            start_fetch();
            return;
        }
    }
    if (s_cache_valid) {
        render_footer();
    }
}

static void kb_show(bool show)
{
    set_hidden(s_ui.kb, !show);
    if (show) {
        lv_obj_add_state(s_ui.ta, LV_STATE_FOCUSED);
    } else {
        lv_obj_remove_state(s_ui.ta, LV_STATE_FOCUSED);
    }
}

static void ta_click_cb(lv_event_t *e)
{
    (void)e;
    kb_show(true);
}

static void ta_changed_cb(lv_event_t *e)
{
    (void)e;
    snprintf(s_amount, sizeof(s_amount), "%s", lv_textarea_get_text(s_ui.ta));
    if (s_cache_valid) {
        render_values();
    }
}

static void kb_done_cb(lv_event_t *e)
{
    (void)e;
    kb_show(false);
}

static void base_cb(lv_event_t *e)
{
    (void)e;
    s_base = (int)lv_dropdown_get_selected(s_ui.base_dd);
    if (s_cache_valid) {
        render_values();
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

// ---------- Dựng ----------

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void build_data(lv_obj_t *content)
{
    lv_obj_t *b = box(content);
    s_ui.data_box = b;
    lv_obj_set_size(b, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(b, 8, 0);
    lv_obj_set_style_pad_row(b, 6, 0);

    lv_obj_t *top = kit_card(b);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(top, 6, 0);
    lv_obj_set_style_pad_left(top, 12, 0);

    lv_obj_t *ta = lv_textarea_create(top);
    s_ui.ta = ta;
    lv_obj_remove_style_all(ta);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_accepted_chars(ta, "0123456789.");
    lv_textarea_set_max_length(ta, 12);
    lv_textarea_set_text(ta, s_amount);
    lv_obj_set_style_text_font(ta, &font_vi_20, 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_border_color(ta, THEME_GREEN, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_size(ta, 120, 30);
    lv_obj_add_event_cb(ta, ta_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(ta, ta_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *dd = lv_dropdown_create(top);
    s_ui.base_dd = dd;
    lv_dropdown_set_options(dd, "USD\nEUR\nVND\nJPY\nGBP\nCNY\nKRW\nTHB");
    lv_dropdown_set_selected(dd, (uint32_t)s_base);
    lv_obj_set_size(dd, 84, 34);
    lv_obj_set_style_bg_color(dd, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(dd, 50, 0);
    lv_obj_set_style_border_width(dd, 0, 0);
    lv_obj_set_style_radius(dd, 12, 0);
    lv_obj_set_style_text_color(dd, lv_color_white(), 0);
    lv_obj_set_style_pad_ver(dd, 8, 0);
    lv_obj_t *list = lv_dropdown_get_list(dd);
    lv_obj_set_style_bg_color(list, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_text_color(list, lv_color_white(), 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_bg_color(list, THEME_GREEN, LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_add_event_cb(dd, base_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *card = kit_card(b);
    lv_obj_set_style_pad_hor(card, 12, 0);
    lv_obj_set_style_pad_ver(card, 2, 0);
    for (int i = 0; i < N_CUR; i++) {
        lv_obj_t *r = box(card);
        s_ui.row[i] = r;
        lv_obj_set_size(r, LV_PCT(100), 24);
        lv_obj_t *c = lv_label_create(r);
        lv_label_set_text(c, k_code[i]);
        lv_obj_set_style_text_opa(c, LV_OPA_70, 0);
        lv_obj_align(c, LV_ALIGN_LEFT_MID, 0, 0);
        s_ui.val[i] = lv_label_create(r);
        lv_label_set_text(s_ui.val[i], "");
        lv_obj_align(s_ui.val[i], LV_ALIGN_RIGHT_MID, 0, 0);
    }

    lv_obj_t *foot = box(b);
    lv_obj_add_flag(foot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(foot, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_pad_hor(foot, 10, 0);
    lv_obj_set_style_radius(foot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(foot, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(foot, LV_OPA_20, LV_STATE_PRESSED);
    lv_obj_add_event_cb(foot, retry_cb, LV_EVENT_CLICKED, NULL);
    s_ui.footer = lv_label_create(foot);
    lv_obj_set_style_text_font(s_ui.footer, &font_vi_12, 0);
    lv_obj_set_style_text_opa(s_ui.footer, LV_OPA_70, 0);
    lv_obj_center(s_ui.footer);
}

static void build_status(lv_obj_t *content)
{
    lv_obj_t *b = box(content);
    s_ui.status_box = b;
    lv_obj_set_size(b, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 12, 0);
    lv_obj_set_style_pad_bottom(b, 24, 0);
    s_ui.spinner = lv_spinner_create(b);
    lv_spinner_set_anim_params(s_ui.spinner, 1000, 270);
    lv_obj_set_size(s_ui.spinner, 40, 40);
    lv_obj_set_style_arc_width(s_ui.spinner, 4, 0);
    lv_obj_set_style_arc_width(s_ui.spinner, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_ui.spinner, lv_color_white(), 0);
    lv_obj_set_style_arc_opa(s_ui.spinner, LV_OPA_20, 0);
    lv_obj_set_style_arc_color(s_ui.spinner, lv_color_white(), LV_PART_INDICATOR);
    s_ui.status_icon = lv_label_create(b);
    lv_obj_set_style_text_font(s_ui.status_icon, &font_vi_28, 0);
    lv_obj_set_style_text_opa(s_ui.status_icon, LV_OPA_80, 0);
    s_ui.status_msg = lv_label_create(b);
    s_ui.retry = kit_button(b, "Retry", lv_color_black());
    lv_obj_add_event_cb(s_ui.retry, retry_cb, LV_EVENT_CLICKED, NULL);
}

static void currency_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(content, content_deleted_cb, LV_EVENT_DELETE, NULL);
    build_data(content);
    build_status(content);

    s_ui.kb = lv_keyboard_create(content);
    lv_keyboard_set_mode(s_ui.kb, LV_KEYBOARD_MODE_NUMBER);
    lv_keyboard_set_textarea(s_ui.kb, s_ui.ta);
    lv_obj_set_size(s_ui.kb, THEME_SCREEN_W, KB_H);
    lv_obj_align(s_ui.kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_flag(s_ui.kb, LV_OBJ_FLAG_IGNORE_LAYOUT);
    kit_style_keyboard(s_ui.kb);
    lv_obj_set_style_bg_opa(s_ui.kb, 230, 0);
    lv_obj_set_style_bg_color(s_ui.kb, lv_color_hex(0x1C1C1E), 0);
    lv_obj_add_event_cb(s_ui.kb, kb_done_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_ui.kb, kb_done_cb, LV_EVENT_CANCEL, NULL);
    kb_show(false);

    s_ui.poll = lv_timer_create(poll_cb, 5000, NULL);
    if (cache_fresh()) {
        render();
    } else {
        start_fetch();
    }
}

static void currency_destroy(void)
{
    if (s_ui.poll) {
        lv_timer_delete(s_ui.poll);
    }
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_currency = {
    .name = "Currency",
    .icon = "$",
    .color = LV_COLOR_MAKE(0x30, 0xD1, 0x58),
    .create = currency_create,
    .destroy = currency_destroy,
};
