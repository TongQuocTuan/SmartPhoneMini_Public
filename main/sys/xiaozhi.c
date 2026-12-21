// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Client xiaozhi (tro ly giong noi, may chu xiaozhi.me): xem sys/xiaozhi.h.
// Ba task stack PSRAM (khong dung flash/NVS trong task): "xz_net" so huu socket (moi doc/ghi TLS o day),
// "xz_play" giu duong am thanh duplex va phat (hang nhan -> Opus -> loa), "xz_mic" doc mic lien tuc
// (WakeNet "Jarvis"; khi ghi am: Opus -> hang gui).
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   // strcasestr
#endif
#include "sys/xiaozhi.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_crt_bundle.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"
#include "esp_wifi.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "encoder/impl/esp_opus_enc.h"
#include "decoder/impl/esp_opus_dec.h"
#include "sys/audio.h"
#include "sys/settings.h"
#include "sys/wakeword.h"
#include "sys/wifi_mgr.h"
#include "ui/alerts.h"

static const char *TAG = "xz";

#define OTA_URL         "https://api.tenclass.net/xiaozhi/ota/"
#define BOARD_TYPE      "esp32s3-mini-phone"
#define LANG_CODE       "vi-VN"
#define AUDIO_OWNER     "xiaozhi"
#define RATE            16000
#define FRAME_MS        60
#define FRAME_SAMPLES   (RATE * FRAME_MS / 1000)     // 960
#define OPUS_MAX        1500
#define RX_CAP          (16 * 1024)
#define HTTP_CAP        4096
#define HELLO_MS        10000
#define CONNECT_MS      10000
#define OUTQ_LEN        64
#define INQ_LEN         256
#define NET_STACK       10240
#define MIC_STACK       32768   // Opus encoder + WakeNet
#define PLAY_STACK      24576   // Opus decoder
#define WAKE_REC_MS     12000   // nghe tu dong toi da (may chu VAD thuong ket thuc som hon)
#define RELISTEN_MS     8000    // sau cau tra loi (che do tu dong): nghe tiep, im lang qua lau -> nghi
#define BEEP_MS         120
#define PSRAM           (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

enum { PK_OPUS, PK_TEXT, PK_LISTEN_STOP };
enum { CMD_PTT_DOWN = 1, CMD_PTT_UP, CMD_WAKE };
enum { AM_IDLE, AM_RECORD };

typedef struct {
    uint16_t len;
    uint8_t kind;
    uint8_t data[];
} pkt_t;

typedef struct {
    volatile bool stop;
    xz_cbs_t cb;
    char uuid[40];
    char mac[18];
    char ws_url[192];
    char ws_token[192];
    char session[96];
    QueueHandle_t outq;    // pkt_t* -> may chu (task am thanh dat vao)
    QueueHandle_t inq;     // pkt_t* Opus tu may chu (task am thanh lay ra)
    QueueHandle_t cmdq;    // int (LVGL -> task mang)
    volatile int amode;
    volatile bool flush;
    volatile bool tts_stopped;
    volatile bool ptt_held;
    volatile bool pre_rec;      // dang ghi am truoc khi ket noi lai xong (goi cho trong outq)
    volatile bool relisten;     // task phat: tra loi xong trong che do tu dong -> nghe tiep
    volatile bool auto_mode;    // luot hien tai do tu danh thuc: listen auto, may chu VAD ket thuc
    volatile bool have_audio;   // task phat dang giu loa/mic (duplex mo)
    volatile bool want_audio;   // task mic xin mo lai am thanh (sau khi bi bao thuc lay)
    volatile bool beep;         // phat tieng bip xac nhan
    const char *volatile wake_word;   // tu vua nghe thay (gui trong listen detect)
    volatile bool self_name;    // cau dang noi co ten tro ly (de tu danh thuc khong tu kich)
    volatile bool audio_lost;   // bi chu khac (bao thuc) lay loa
    volatile xz_state_t st;
    SemaphoreHandle_t preempt_done;
    int refs;               // task con song (giu s_mux)
} xz_ctx_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static xz_ctx_t *s_ctx;          // phien hien tai (chi LVGL doc/ghi)
static volatile int s_alive;     // task con song (moi phien)

// ---------------------------------------------------------------- tien ich

static void *ps_malloc(size_t n)
{
    return heap_caps_malloc(n, PSRAM);
}

static pkt_t *pkt_new(uint8_t kind, const void *data, size_t len)
{
    pkt_t *p = ps_malloc(sizeof(pkt_t) + len + 1);
    if (!p) {
        return NULL;
    }
    p->kind = kind;
    p->len = (uint16_t)len;
    if (len) {
        memcpy(p->data, data, len);
    }
    p->data[len] = 0;
    return p;
}

static void q_drain(QueueHandle_t q)
{
    pkt_t *p;
    while (q && xQueueReceive(q, &p, 0) == pdTRUE) {
        free(p);
    }
}

static void ctx_unref(xz_ctx_t *c)
{
    bool last;
    taskENTER_CRITICAL(&s_mux);
    last = --c->refs == 0;
    s_alive--;
    taskEXIT_CRITICAL(&s_mux);
    if (!last) {
        return;
    }
    q_drain(c->outq);
    q_drain(c->inq);
    if (c->outq) {
        vQueueDeleteWithCaps(c->outq);
    }
    if (c->inq) {
        vQueueDeleteWithCaps(c->inq);
    }
    if (c->cmdq) {
        vQueueDeleteWithCaps(c->cmdq);
    }
    if (c->preempt_done) {
        vSemaphoreDelete(c->preempt_done);
    }
    ESP_LOGI(TAG, "session freed");
    heap_caps_free(c);
}

static void set_state(xz_ctx_t *c, xz_state_t s)
{
    if (c->st == s) {
        return;
    }
    c->st = s;
    if (!c->stop && c->cb.state) {
        c->cb.state(s);
    }
}

static void status(xz_ctx_t *c, const char *t)
{
    if (!c->stop && c->cb.status) {
        c->cb.status(t);
    }
}

// Cho `ms` nhung thoat som khi stop.
static void nap(xz_ctx_t *c, int ms)
{
    while (ms > 0 && !c->stop) {
        vTaskDelay(pdMS_TO_TICKS(ms > 100 ? 100 : ms));
        ms -= 100;
    }
}

// ---------------------------------------------------------------- chay trong task LVGL (NVS / LVGL)

typedef struct {
    void (*fn)(void *arg);
    void *arg;
    SemaphoreHandle_t done;
} lv_job_t;

static void lv_job_cb(void *p)
{
    lv_job_t *j = p;
    j->fn(j->arg);
    xSemaphoreGive(j->done);
}

// Chay fn(arg) tren task LVGL va cho xong (task mang co stack PSRAM: khong duoc ghi NVS).
static bool run_on_lvgl(void (*fn)(void *), void *arg)
{
    lv_job_t j = {.fn = fn, .arg = arg, .done = xSemaphoreCreateBinary()};
    if (!j.done) {
        return false;
    }
    bool ok = false;
    if (lvgl_port_lock(0)) {
        ok = lv_async_call(lv_job_cb, &j) == LV_RESULT_OK;
        lvgl_port_unlock();
    }
    if (ok) {
        xSemaphoreTake(j.done, portMAX_DELAY);
    }
    vSemaphoreDelete(j.done);
    return ok;
}

// ---------------------------------------------------------------- HTTP (OTA / kich hoat)

static void set_common_headers(xz_ctx_t *c, esp_http_client_handle_t h)
{
    const esp_app_desc_t *app = esp_app_get_description();
    char ua[64];
    snprintf(ua, sizeof(ua), BOARD_TYPE "/%s", app->version);
    esp_http_client_set_header(h, "Activation-Version", "1");
    esp_http_client_set_header(h, "Device-Id", c->mac);
    esp_http_client_set_header(h, "Client-Id", c->uuid);
    esp_http_client_set_header(h, "User-Agent", ua);
    esp_http_client_set_header(h, "Accept-Language", LANG_CODE);
    esp_http_client_set_header(h, "Content-Type", "application/json");
}

// POST body; tra ve ma HTTP (<0 loi mang), than phan hoi vao resp (ket thuc 0).
static int http_post(xz_ctx_t *c, const char *url, const char *body, char *resp, int cap)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) {
        return -1;
    }
    set_common_headers(c, h);
    int status = -1;
    int blen = (int)strlen(body);
    resp[0] = 0;
    if (esp_http_client_open(h, blen) == ESP_OK) {
        if (esp_http_client_write(h, body, blen) == blen) {
            esp_http_client_fetch_headers(h);
            status = esp_http_client_get_status_code(h);
            int total = 0;
            while (total < cap - 1) {
                int n = esp_http_client_read(h, resp + total, cap - 1 - total);
                if (n <= 0) {
                    break;
                }
                total += n;
            }
            resp[total] = 0;
        }
        esp_http_client_close(h);
    }
    esp_http_client_cleanup(h);
    return status;
}

static char *system_info_json(xz_ctx_t *c)
{
    const esp_app_desc_t *app = esp_app_get_description();
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint32_t flash = 0;
    esp_flash_get_size(NULL, &flash);
    char tmp[80];

    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "version", 2);
    cJSON_AddStringToObject(r, "language", LANG_CODE);
    cJSON_AddNumberToObject(r, "flash_size", flash);
    snprintf(tmp, sizeof(tmp), "%u", (unsigned)esp_get_minimum_free_heap_size());
    cJSON_AddStringToObject(r, "minimum_free_heap_size", tmp);
    cJSON_AddStringToObject(r, "mac_address", c->mac);
    cJSON_AddStringToObject(r, "uuid", c->uuid);
    cJSON_AddStringToObject(r, "chip_model_name", "esp32s3");
    cJSON *ci = cJSON_AddObjectToObject(r, "chip_info");
    cJSON_AddNumberToObject(ci, "model", chip.model);
    cJSON_AddNumberToObject(ci, "cores", chip.cores);
    cJSON_AddNumberToObject(ci, "revision", chip.revision);
    cJSON_AddNumberToObject(ci, "features", chip.features);
    cJSON *a = cJSON_AddObjectToObject(r, "application");
    cJSON_AddStringToObject(a, "name", "tro-ly");
    cJSON_AddStringToObject(a, "version", app->version);
    snprintf(tmp, sizeof(tmp), "%sT%sZ", app->date, app->time);
    cJSON_AddStringToObject(a, "compile_time", tmp);
    cJSON_AddStringToObject(a, "idf_version", app->idf_ver);
    char sha[65];
    for (int i = 0; i < 32; i++) {
        snprintf(sha + i * 2, 3, "%02x", app->app_elf_sha256[i]);
    }
    cJSON_AddStringToObject(a, "elf_sha256", sha);
    cJSON_AddArrayToObject(r, "partition_table");
    cJSON *ota = cJSON_AddObjectToObject(r, "ota");
    cJSON_AddStringToObject(ota, "label", "factory");
    cJSON *d = cJSON_AddObjectToObject(r, "display");
    cJSON_AddBoolToObject(d, "monochrome", false);
    cJSON_AddNumberToObject(d, "width", 240);
    cJSON_AddNumberToObject(d, "height", 320);
    cJSON *b = cJSON_AddObjectToObject(r, "board");
    cJSON_AddStringToObject(b, "type", BOARD_TYPE);
    cJSON_AddStringToObject(b, "name", BOARD_TYPE);
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        snprintf(tmp, sizeof(tmp), "%.32s", (const char *)ap.ssid);
        cJSON_AddStringToObject(b, "ssid", tmp);
        cJSON_AddNumberToObject(b, "rssi", ap.rssi);
        cJSON_AddNumberToObject(b, "channel", ap.primary);
    }
    wifi_mgr_get_ip(tmp, sizeof(tmp));
    cJSON_AddStringToObject(b, "ip", tmp);
    cJSON_AddStringToObject(b, "mac", c->mac);
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    return s;
}

typedef struct {
    bool has_ws;
    bool has_code;
    bool has_challenge;
    char code[16];
    char msg[96];
    int timeout_ms;
} ota_res_t;

static bool ota_check(xz_ctx_t *c, ota_res_t *o, char *buf)
{
    memset(o, 0, sizeof(*o));
    char *body = system_info_json(c);
    if (!body) {
        return false;
    }
    int st = http_post(c, OTA_URL, body, buf, HTTP_CAP);
    cJSON_free(body);
    if (st != 200) {
        ESP_LOGW(TAG, "ota check: HTTP %d", st);
        return false;
    }
    cJSON *r = cJSON_Parse(buf);
    if (!r) {
        ESP_LOGW(TAG, "ota check: bad JSON");
        return false;
    }
    const cJSON *ws = cJSON_GetObjectItem(r, "websocket");
    const cJSON *url = cJSON_GetObjectItem(ws, "url");
    const cJSON *tok = cJSON_GetObjectItem(ws, "token");
    if (cJSON_IsString(url)) {
        snprintf(c->ws_url, sizeof(c->ws_url), "%s", url->valuestring);
        snprintf(c->ws_token, sizeof(c->ws_token), "%s", cJSON_IsString(tok) ? tok->valuestring : "");
        o->has_ws = true;
    }
    const cJSON *act = cJSON_GetObjectItem(r, "activation");
    if (cJSON_IsObject(act)) {
        const cJSON *code = cJSON_GetObjectItem(act, "code");
        const cJSON *msg = cJSON_GetObjectItem(act, "message");
        const cJSON *ch = cJSON_GetObjectItem(act, "challenge");
        const cJSON *to = cJSON_GetObjectItem(act, "timeout_ms");
        if (cJSON_IsString(code)) {
            snprintf(o->code, sizeof(o->code), "%s", code->valuestring);
            o->has_code = true;
        }
        if (cJSON_IsString(msg)) {
            snprintf(o->msg, sizeof(o->msg), "%s", msg->valuestring);
        }
        o->has_challenge = cJSON_IsString(ch);
        o->timeout_ms = cJSON_IsNumber(to) ? to->valueint : 0;
    }
    cJSON_Delete(r);
    ESP_LOGI(TAG, "ota check: ws=%d activation=%d", o->has_ws, o->has_code);
    return true;
}

// 200 = da kich hoat, 202 = dang cho nguoi dung nhap ma, khac = loi.
static int activate(xz_ctx_t *c, char *buf)
{
    char body[4] = "{}";
    return http_post(c, OTA_URL "activate", body, buf, HTTP_CAP);
}

// ---------------------------------------------------------------- WebSocket

typedef struct {
    esp_transport_handle_t base;
    esp_transport_handle_t ws;
} wsconn_t;

static void ws_close(wsconn_t *w)
{
    if (w->ws) {
        esp_transport_close(w->ws);
        esp_transport_destroy(w->ws);
    }
    if (w->base) {
        esp_transport_destroy(w->base);
    }
    w->ws = w->base = NULL;
}

static bool ws_open(xz_ctx_t *c, wsconn_t *w)
{
    memset(w, 0, sizeof(*w));
    const char *u = c->ws_url;
    bool secure;
    if (strncmp(u, "wss://", 6) == 0) {
        secure = true;
        u += 6;
    } else if (strncmp(u, "ws://", 5) == 0) {
        secure = false;
        u += 5;
    } else {
        ESP_LOGW(TAG, "bad ws url");
        return false;
    }
    char host[96];
    const char *slash = strchr(u, '/');
    const char *path = slash ? slash : "/";
    size_t hl = slash ? (size_t)(slash - u) : strlen(u);
    if (hl >= sizeof(host)) {
        return false;
    }
    memcpy(host, u, hl);
    host[hl] = 0;
    int port = secure ? 443 : 80;
    char *colon = strchr(host, ':');
    if (colon) {
        *colon = 0;
        port = atoi(colon + 1);
    }
    w->base = secure ? esp_transport_ssl_init() : esp_transport_tcp_init();
    if (!w->base) {
        return false;
    }
    if (secure) {
        esp_transport_ssl_crt_bundle_attach(w->base, esp_crt_bundle_attach);
    }
    w->ws = esp_transport_ws_init(w->base);
    if (!w->ws) {
        ws_close(w);
        return false;
    }
    esp_transport_ws_set_path(w->ws, path);
    char *tmp = ps_malloc(512);
    if (!tmp) {
        ws_close(w);
        return false;
    }
    if (c->ws_token[0]) {
        snprintf(tmp, 512, strchr(c->ws_token, ' ') ? "%s" : "Bearer %s", c->ws_token);
        esp_transport_ws_set_auth(w->ws, tmp);
    }
    snprintf(tmp, 512, "Protocol-Version: 1\r\nDevice-Id: %s\r\nClient-Id: %s\r\n", c->mac, c->uuid);
    esp_transport_ws_set_headers(w->ws, tmp);
    free(tmp);
    if (esp_transport_connect(w->ws, host, port, CONNECT_MS) < 0) {
        ESP_LOGW(TAG, "ws connect %s:%d failed (upgrade status %d)", host, port,
                 esp_transport_ws_get_upgrade_request_status(w->ws));
        ws_close(w);
        return false;
    }
    ESP_LOGI(TAG, "ws connected %s:%d", host, port);
    return true;
}

static bool ws_send(wsconn_t *w, int opcode, char *data, int len)
{
    if (!w->ws) {
        return false;
    }
    int n = esp_transport_ws_send_raw(w->ws, opcode | WS_TRANSPORT_OPCODES_FIN, data, len, 5000);
    return n == len;
}

// Gui JSON (chuoi co the sua: ws che mat na tai cho).
static bool ws_send_text(wsconn_t *w, const char *s)
{
    size_t n = strlen(s);
    char *b = ps_malloc(n + 1);
    if (!b) {
        return false;
    }
    memcpy(b, s, n + 1);
    bool ok = ws_send(w, WS_TRANSPORT_OPCODES_TEXT, b, (int)n);
    free(b);
    return ok;
}

static bool send_json_obj(xz_ctx_t *c, wsconn_t *w, cJSON *o)
{
    if (c->session[0]) {
        cJSON_AddStringToObject(o, "session_id", c->session);
    }
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!s) {
        return false;
    }
    bool ok = ws_send_text(w, s);
    cJSON_free(s);
    return ok;
}

static bool send_listen(xz_ctx_t *c, wsconn_t *w, const char *state)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "listen");
    cJSON_AddStringToObject(o, "state", state);
    if (strcmp(state, "start") == 0) {
        cJSON_AddStringToObject(o, "mode", "manual");
    }
    return send_json_obj(c, w, o);
}

static bool send_listen_auto(xz_ctx_t *c, wsconn_t *w)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "listen");
    cJSON_AddStringToObject(o, "state", "start");
    cJSON_AddStringToObject(o, "mode", "auto");
    return send_json_obj(c, w, o);
}

// Tu danh thuc: listen detect (text = tu) roi listen start auto. May chu coi "Jarvis" la mot luot
// (stt "Jarvis" + loi chao), sau loi chao thiet bi nghe tiep (relisten) de lay cau hoi.
static bool send_wake(xz_ctx_t *c, wsconn_t *w)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "listen");
    cJSON_AddStringToObject(o, "state", "detect");
    cJSON_AddStringToObject(o, "text", c->wake_word ? c->wake_word : "Jarvis");
    if (!send_json_obj(c, w, o)) {
        return false;
    }
    return send_listen_auto(c, w);
}

static bool send_abort(xz_ctx_t *c, wsconn_t *w)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "abort");
    return send_json_obj(c, w, o);
}

// Doc mot khung (cho toi `wait_ms`). Tra ve: >0 do dai (opcode vao *op), 0 khong co gi, <0 mat ket noi.
// Khung lon hon cap bi doc bo (tra ve 0).
static int ws_recv(wsconn_t *w, char *buf, int cap, int wait_ms, int *op)
{
    int pr = esp_transport_poll_read(w->ws, wait_ms);
    if (pr < 0) {
        return -1;
    }
    if (pr == 0) {
        return 0;
    }
    int n = esp_transport_read(w->ws, buf, cap, 5000);
    if (n < 0) {
        return -1;
    }
    int opcode = esp_transport_ws_get_read_opcode(w->ws);
    int total = esp_transport_ws_get_read_payload_len(w->ws);
    if (opcode == WS_TRANSPORT_OPCODES_CLOSE) {
        return -1;
    }
    if (n == 0 && total == 0) {
        return 0;   // khung dieu khien da xu ly (ping/pong)
    }
    bool too_big = total > cap;
    int got = n;
    while (got < total) {
        int m = too_big ? esp_transport_read(w->ws, buf, cap, 5000)
                        : esp_transport_read(w->ws, buf + got, total - got, 5000);
        if (m <= 0) {
            return -1;
        }
        got += m;
    }
    if (too_big) {
        ESP_LOGW(TAG, "dropped %d-byte frame", total);
        return 0;
    }
    *op = opcode & 0x0f;
    return total;
}

// ---------------------------------------------------------------- MCP

typedef struct {
    int h, m;
    bool ok;
} alarm_job_t;

static void job_alarm(void *p)
{
    alarm_job_t *j = p;
    j->ok = alarm_add((uint8_t)j->h, (uint8_t)j->m);
}

static void job_timer(void *p)
{
    timer_start(*(uint32_t *)p);
}

static void job_save_volume(void *p)
{
    settings_set_volume(*(uint8_t *)p);
}

static const char *TOOLS_JSON =
    "{\"tools\":["
    "{\"name\":\"self.get_device_status\",\"description\":\"Provides the real-time information of the device, "
    "including the current status of the audio speaker (volume) and network. Use this tool before answering "
    "questions about the device or before changing the volume.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
    "{\"name\":\"self.audio_speaker.set_volume\",\"description\":\"Set the volume of the audio speaker. "
    "If the current volume is unknown, call self.get_device_status first.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"volume\":{\"type\":\"integer\",\"minimum\":0,"
    "\"maximum\":100}},\"required\":[\"volume\"]}},"
    "{\"name\":\"self.alarm.add\",\"description\":\"Add a daily alarm on the phone (24-hour clock, local time). "
    "Use it when the user asks to wake them up or remind them at a time of day.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"hour\":{\"type\":\"integer\",\"minimum\":0,"
    "\"maximum\":23},\"minute\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":59}},"
    "\"required\":[\"hour\",\"minute\"]}},"
    "{\"name\":\"self.timer.start\",\"description\":\"Start a countdown timer on the phone that rings when it "
    "reaches zero.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"seconds\":{\"type\":\"integer\","
    "\"minimum\":1,\"maximum\":86400}},\"required\":[\"seconds\"]}}"
    "]}";

static int arg_int(const cJSON *args, const char *k, int lo, int hi, bool *ok)
{
    const cJSON *v = cJSON_GetObjectItem(args, k);
    if (!cJSON_IsNumber(v) || v->valuedouble < lo || v->valuedouble > hi) {
        *ok = false;
        return 0;
    }
    return (int)v->valuedouble;
}

// Thuc thi tool; tra ve chuoi ket qua (text) cap phat, *err = true khi loi.
static char *tool_call(const char *name, const cJSON *args, bool *err)
{
    char out[192];
    bool ok = true;
    *err = false;
    if (strcmp(name, "self.get_device_status") == 0) {
        wifi_ap_record_t ap;
        int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
        snprintf(out, sizeof(out), "{\"audio_speaker\":{\"volume\":%u},\"network\":{\"type\":\"wifi\",\"rssi\":%d}}",
                 audio_get_volume(), rssi);
    } else if (strcmp(name, "self.audio_speaker.set_volume") == 0) {
        int v = arg_int(args, "volume", 0, 100, &ok);
        if (ok) {
            uint8_t u = (uint8_t)v;
            audio_set_volume(u);          // codec ngay (ban dev/test van gioi han 10 % o codec)
            run_on_lvgl(job_save_volume, &u);
            snprintf(out, sizeof(out), "true");
        }
    } else if (strcmp(name, "self.alarm.add") == 0) {
        alarm_job_t j = {.h = arg_int(args, "hour", 0, 23, &ok), .m = arg_int(args, "minute", 0, 59, &ok)};
        if (ok) {
            if (!run_on_lvgl(job_alarm, &j) || !j.ok) {
                *err = true;
                snprintf(out, sizeof(out), "Alarm list is full (max %d)", ALARM_MAX);
            } else {
                snprintf(out, sizeof(out), "Alarm set for %02d:%02d", j.h, j.m);
            }
        }
    } else if (strcmp(name, "self.timer.start") == 0) {
        int s = arg_int(args, "seconds", 1, 86400, &ok);
        if (ok) {
            uint32_t ms = (uint32_t)s * 1000u;
            run_on_lvgl(job_timer, &ms);
            snprintf(out, sizeof(out), "Timer started for %d seconds", s);
        }
    } else {
        *err = true;
        snprintf(out, sizeof(out), "Unknown tool: %s", name);
        return strdup(out);
    }
    if (!ok) {
        *err = true;
        snprintf(out, sizeof(out), "Invalid arguments");
    }
    return strdup(out);
}

static void mcp_reply(xz_ctx_t *c, wsconn_t *w, const cJSON *id, cJSON *result, int ecode, const char *emsg)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "mcp");
    cJSON *p = cJSON_AddObjectToObject(o, "payload");
    cJSON_AddStringToObject(p, "jsonrpc", "2.0");
    cJSON_AddItemToObject(p, "id", cJSON_Duplicate(id, true));
    if (result) {
        cJSON_AddItemToObject(p, "result", result);
    } else {
        cJSON *e = cJSON_AddObjectToObject(p, "error");
        cJSON_AddNumberToObject(e, "code", ecode);
        cJSON_AddStringToObject(e, "message", emsg);
    }
    send_json_obj(c, w, o);
}

static void handle_mcp(xz_ctx_t *c, wsconn_t *w, const cJSON *payload)
{
    const cJSON *method = cJSON_GetObjectItem(payload, "method");
    const cJSON *id = cJSON_GetObjectItem(payload, "id");
    if (!cJSON_IsString(method) || !id) {
        return;   // thong bao (notification) hoac phan hoi: bo qua
    }
    const char *m = method->valuestring;
    const cJSON *params = cJSON_GetObjectItem(payload, "params");
    ESP_LOGI(TAG, "mcp %s", m);
    if (strcmp(m, "initialize") == 0) {
        cJSON *r = cJSON_Parse("{\"protocolVersion\":\"2024-11-05\",\"capabilities\":{\"tools\":{}},"
                               "\"serverInfo\":{\"name\":\"tro-ly\",\"version\":\"1.0.0\"}}");
        mcp_reply(c, w, id, r, 0, NULL);
    } else if (strcmp(m, "tools/list") == 0) {
        mcp_reply(c, w, id, cJSON_Parse(TOOLS_JSON), 0, NULL);
    } else if (strcmp(m, "tools/call") == 0) {
        const cJSON *name = cJSON_GetObjectItem(params, "name");
        const cJSON *args = cJSON_GetObjectItem(params, "arguments");
        if (!cJSON_IsString(name)) {
            mcp_reply(c, w, id, NULL, -32602, "Invalid params");
            return;
        }
        bool err;
        char *text = tool_call(name->valuestring, args, &err);
        ESP_LOGI(TAG, "tool %s -> %s%s", name->valuestring, err ? "error: " : "", text ? text : "?");
        cJSON *r = cJSON_CreateObject();
        cJSON *content = cJSON_AddArrayToObject(r, "content");
        cJSON *t = cJSON_CreateObject();
        cJSON_AddStringToObject(t, "type", "text");
        cJSON_AddStringToObject(t, "text", text ? text : "");
        cJSON_AddItemToArray(content, t);
        cJSON_AddBoolToObject(r, "isError", err);
        free(text);
        mcp_reply(c, w, id, r, 0, NULL);
    } else {
        mcp_reply(c, w, id, NULL, -32601, "Method not found");
    }
}

// ---------------------------------------------------------------- tin nhan tu may chu

static bool s_hello_ok;

static void handle_json(xz_ctx_t *c, wsconn_t *w, char *txt, int len)
{
    cJSON *r = cJSON_ParseWithLength(txt, (size_t)len);
    if (!r) {
        return;
    }
    const cJSON *type = cJSON_GetObjectItem(r, "type");
    const char *t = cJSON_IsString(type) ? type->valuestring : "";
    if (strcmp(t, "hello") == 0) {
        const cJSON *sid = cJSON_GetObjectItem(r, "session_id");
        if (cJSON_IsString(sid)) {
            snprintf(c->session, sizeof(c->session), "%s", sid->valuestring);
        }
        const cJSON *ap = cJSON_GetObjectItem(r, "audio_params");
        const cJSON *sr = cJSON_GetObjectItem(ap, "sample_rate");
        ESP_LOGI(TAG, "server hello, audio %d Hz", cJSON_IsNumber(sr) ? sr->valueint : 0);
        s_hello_ok = true;
    } else if (strcmp(t, "stt") == 0) {
        const cJSON *x = cJSON_GetObjectItem(r, "text");
        if (cJSON_IsString(x)) {
            ESP_LOGI(TAG, ">> %s", x->valuestring);
            if (!c->stop && c->cb.stt) {
                c->cb.stt(x->valuestring);
            }
        }
        if (c->auto_mode && c->amode == AM_RECORD) {
            c->amode = AM_IDLE;   // may chu da cat luot (VAD); khong gui listen stop
        }
        if (c->st == XZ_ST_LISTENING || c->st == XZ_ST_IDLE) {
            set_state(c, XZ_ST_THINKING);
        }
    } else if (strcmp(t, "llm") == 0) {
        const cJSON *e = cJSON_GetObjectItem(r, "emotion");
        if (cJSON_IsString(e) && !c->stop && c->cb.emotion) {
            c->cb.emotion(e->valuestring);
        }
    } else if (strcmp(t, "tts") == 0) {
        const cJSON *s = cJSON_GetObjectItem(r, "state");
        const char *st = cJSON_IsString(s) ? s->valuestring : "";
        if (strcmp(st, "start") == 0) {
            c->tts_stopped = false;
            c->self_name = false;
            if (c->auto_mode && c->amode == AM_RECORD) {
                c->amode = AM_IDLE;
            }
            if (c->st != XZ_ST_LISTENING || c->auto_mode) {
                set_state(c, XZ_ST_SPEAKING);
            }
        } else if (strcmp(st, "sentence_start") == 0) {
            const cJSON *x = cJSON_GetObjectItem(r, "text");
            if (cJSON_IsString(x)) {
                ESP_LOGI(TAG, "<< %s", x->valuestring);
                c->self_name = ww_mentions(x->valuestring);
                // "% self.xxx..." = may chu bao dang goi tool: khong hien
                if (!c->stop && c->cb.tts && x->valuestring[0] != '%') {
                    c->cb.tts(x->valuestring);
                }
            }
        } else if (strcmp(st, "stop") == 0) {
            c->tts_stopped = true;   // task am thanh ve IDLE khi phat het hang
            if (c->st != XZ_ST_SPEAKING && c->st != XZ_ST_LISTENING) {
                set_state(c, XZ_ST_IDLE);
            }
        }
    } else if (strcmp(t, "mcp") == 0) {
        handle_mcp(c, w, cJSON_GetObjectItem(r, "payload"));
    } else if (strcmp(t, "alert") == 0) {
        const cJSON *m = cJSON_GetObjectItem(r, "message");
        if (cJSON_IsString(m)) {
            status(c, m->valuestring);
        }
    } else {
        ESP_LOGI(TAG, "msg type '%s' ignored", t);
    }
    cJSON_Delete(r);
}

// ---------------------------------------------------------------- task mang

static bool wait_wifi(xz_ctx_t *c)
{
    bool told = false;
    while (!c->stop && wifi_mgr_get_state() != WIFI_MGR_CONNECTED) {
        if (!told) {
            set_state(c, XZ_ST_ERROR);
            status(c, "Chưa kết nối Wi-Fi");
            told = true;
        }
        nap(c, 500);
    }
    return !c->stop;
}

// OTA + kich hoat. true khi co cau hinh WebSocket va may da kich hoat.
static bool provision(xz_ctx_t *c, char *buf)
{
    ota_res_t o;
    int fails = 0;
    while (!c->stop) {
        if (!wait_wifi(c)) {
            return false;
        }
        set_state(c, XZ_ST_CONNECTING);
        status(c, "Đang kết nối máy chủ...");
        if (!ota_check(c, &o, buf)) {
            set_state(c, XZ_ST_ERROR);
            status(c, "Không kết nối được máy chủ, thử lại...");
            nap(c, fails++ < 3 ? 3000 : 10000);
            continue;
        }
        if (!o.has_code) {
            if (!o.has_ws) {
                set_state(c, XZ_ST_ERROR);
                status(c, "Máy chủ không có cấu hình WebSocket");
                nap(c, 10000);
                continue;
            }
            return true;
        }
        // Can kich hoat: hien ma, hoi /activate moi 3 s toi khi xong (ma het han -> kiem tra lai)
        ESP_LOGI(TAG, "activation code %s", o.code);
        set_state(c, XZ_ST_ACTIVATION);
        if (!c->stop && c->cb.activation) {
            c->cb.activation(o.code, "Vào xiaozhi.me nhập mã");
        }
        int64_t until = esp_timer_get_time() + (int64_t)(o.timeout_ms > 0 ? o.timeout_ms : 120000) * 1000;
        while (!c->stop && esp_timer_get_time() < until) {
            if (!o.has_challenge) {
                nap(c, 5000);
                break;   // kich hoat kieu cu: chi kiem tra lai OTA
            }
            int st = activate(c, buf);
            if (st == 200) {
                ESP_LOGI(TAG, "activated");
                status(c, "Đã kích hoạt");
                break;
            }
            if (st != 202) {
                ESP_LOGW(TAG, "activate: HTTP %d", st);
            }
            nap(c, 3000);
        }
    }
    return false;
}

// Ket noi lai that bai: bo cau dang ghi trong luc cho.
static void abort_pre_rec(xz_ctx_t *c)
{
    if (c->pre_rec) {
        c->pre_rec = false;
        c->amode = AM_IDLE;
        vTaskDelay(pdMS_TO_TICKS(100));   // task am thanh day PK_LISTEN_STOP
        q_drain(c->outq);
    }
}

// Mot phien WebSocket: hello, roi vong doc/ghi toi khi mat ket noi hoac stop.
static void run_session(xz_ctx_t *c, char *rx)
{
    wsconn_t w;
    set_state(c, XZ_ST_CONNECTING);
    status(c, "Đang kết nối...");
    if (!ws_open(c, &w)) {
        abort_pre_rec(c);
        set_state(c, XZ_ST_ERROR);
        status(c, "Không mở được kết nối, chạm quả cầu để thử lại");
        return;
    }
    c->session[0] = 0;
    s_hello_ok = false;
    bool ok = ws_send_text(&w, "{\"type\":\"hello\",\"version\":1,\"features\":{\"mcp\":true},"
                               "\"transport\":\"websocket\",\"audio_params\":{\"format\":\"opus\","
                               "\"sample_rate\":16000,\"channels\":1,\"frame_duration\":60}}");
    int64_t deadline = esp_timer_get_time() + HELLO_MS * 1000LL;
    while (ok && !s_hello_ok && !c->stop && esp_timer_get_time() < deadline) {
        int op = 0;
        int n = ws_recv(&w, rx, RX_CAP - 1, 100, &op);
        if (n < 0) {
            ok = false;
        } else if (n > 0 && op == WS_TRANSPORT_OPCODES_TEXT) {
            rx[n] = 0;
            handle_json(c, &w, rx, n);
        }
    }
    if (!ok || !s_hello_ok) {
        abort_pre_rec(c);
        ESP_LOGW(TAG, "no server hello");
        ws_close(&w);
        set_state(c, XZ_ST_ERROR);
        status(c, "Máy chủ không trả lời, chạm quả cầu để thử lại");
        return;
    }
    set_state(c, XZ_ST_IDLE);
    status(c, "Giữ để nói, hoặc gọi \"Alexa\"");
    // Lenh cu (bam trong luc ket noi) bo di; nut dang giu -> bat dau nghe ngay
    int stale;
    while (xQueueReceive(c->cmdq, &stale, 0) == pdTRUE) {
    }
    if (c->relisten) {   // tra loi xong ngay luc mat ket noi: khong nghe tiep
        c->relisten = false;
        if (!c->pre_rec) {
            c->auto_mode = false;
            set_state(c, XZ_ST_IDLE);
        }
    }
    bool listening = false;
    int64_t auto_until = 0;
    if (c->pre_rec && c->auto_mode) {
        // Tu danh thuc luc da ngat: ghi am tu luc nghe thay, gui detect + start auto roi cac goi dang cho
        c->pre_rec = false;
        if (send_wake(c, &w)) {
            listening = true;
            auto_until = esp_timer_get_time() + WAKE_REC_MS * 1000LL;
        }
    } else if (c->pre_rec) {
        // Da ghi am trong luc ket noi lai: listen start roi gui cac goi dang cho (ca PK_LISTEN_STOP neu da tha)
        c->pre_rec = false;
        if (send_listen(c, &w, "start")) {
            listening = c->ptt_held;
            if (!listening) {
                c->amode = AM_IDLE;
                set_state(c, XZ_ST_THINKING);
            }
        }
    } else if (c->ptt_held) {
        stale = CMD_PTT_DOWN;
        xQueueSend(c->cmdq, &stale, 0);
    }

    while (!c->stop) {
        // lenh tu UI
        int cmd;
        while (xQueueReceive(c->cmdq, &cmd, 0) == pdTRUE) {
            if (cmd == CMD_WAKE && !(listening && !c->auto_mode)) {
                c->relisten = false;
                // "Jarvis": dang noi -> abort; bip; detect + nghe tu dong (VAD may chu)
                if (c->st == XZ_ST_SPEAKING || !c->tts_stopped) {
                    send_abort(c, &w);
                }
                c->flush = true;
                c->tts_stopped = true;
                c->auto_mode = true;
                c->beep = true;
                q_drain(c->outq);
                if (send_wake(c, &w)) {
                    listening = true;
                    auto_until = esp_timer_get_time() + WAKE_REC_MS * 1000LL;
                    set_state(c, XZ_ST_LISTENING);
                    c->amode = AM_RECORD;
                }
            } else if (cmd == CMD_PTT_DOWN && !(listening && !c->auto_mode)) {
                c->relisten = false;
                if (c->st == XZ_ST_SPEAKING || !c->tts_stopped) {
                    send_abort(c, &w);
                }
                c->flush = true;
                c->tts_stopped = true;
                c->auto_mode = false;
                if (send_listen(c, &w, "start")) {
                    listening = true;
                    set_state(c, XZ_ST_LISTENING);
                    c->amode = AM_RECORD;
                }
            } else if (cmd == CMD_PTT_UP && listening && !c->auto_mode) {
                listening = false;
                c->amode = AM_IDLE;   // task am thanh day goi cuoi + PK_LISTEN_STOP
                set_state(c, XZ_ST_THINKING);
            }
        }
        // hoi thoai tu dong nhu upstream: tra loi xong -> nghe tiep (khong can goi lai ten)
        if (c->relisten) {
            c->relisten = false;
            if (c->auto_mode && !listening && send_listen_auto(c, &w)) {
                listening = true;
                auto_until = esp_timer_get_time() + RELISTEN_MS * 1000LL;
                c->amode = AM_RECORD;
            } else if (!listening) {
                c->auto_mode = false;
                set_state(c, XZ_ST_IDLE);
            }
        }
        // luot tu dong: may chu VAD cat (stt / tts start dat amode IDLE); qua lau -> tu gui listen stop
        if (listening && c->auto_mode) {
            if (c->amode != AM_RECORD) {
                listening = false;
            } else if (esp_timer_get_time() > auto_until) {
                ESP_LOGI(TAG, "auto listen timeout");
                c->auto_mode = false;   // task mic day PK_LISTEN_STOP
                c->amode = AM_IDLE;
                listening = false;
                set_state(c, XZ_ST_IDLE);   // im lang: nghi (neu may chu van tra loi -> SPEAKING)
            }
        }
        // gui hang di
        pkt_t *p;
        bool broken = false;
        while (!broken && xQueueReceive(c->outq, &p, 0) == pdTRUE) {
            if (p->kind == PK_OPUS) {
                broken = !ws_send(&w, WS_TRANSPORT_OPCODES_BINARY, (char *)p->data, p->len);
            } else if (p->kind == PK_LISTEN_STOP) {
                broken = !send_listen(c, &w, "stop");
            } else {
                broken = !ws_send(&w, WS_TRANSPORT_OPCODES_TEXT, (char *)p->data, p->len);
            }
            free(p);
        }
        if (broken) {
            break;
        }
        // nhan
        int op = 0;
        int n = ws_recv(&w, rx, RX_CAP - 1, 15, &op);
        if (n < 0) {
            break;
        }
        if (n > 0 && op == WS_TRANSPORT_OPCODES_TEXT) {
            rx[n] = 0;
            handle_json(c, &w, rx, n);
        } else if (n > 0 && op == WS_TRANSPORT_OPCODES_BINARY) {
            if (c->amode != AM_RECORD && !c->flush) {
                pkt_t *a = pkt_new(PK_OPUS, rx, (size_t)n);
                if (a && xQueueSend(c->inq, &a, 0) != pdTRUE) {
                    free(a);
                }
            }
        }
    }
    c->amode = AM_IDLE;
    c->relisten = false;
    c->auto_mode = false;
    s_hello_ok = false;
    ws_close(&w);
    if (!c->stop) {
        ESP_LOGI(TAG, "connection closed (idle or network)");
        set_state(c, XZ_ST_IDLE);
    }
}

static void net_task(void *arg)
{
    xz_ctx_t *c = arg;
    char *rx = ps_malloc(RX_CAP);
    char *buf = ps_malloc(HTTP_CAP);
    if (rx && buf && provision(c, buf)) {
        free(buf);
        buf = NULL;
        while (!c->stop) {
            run_session(c, rx);
            // May chu dong ket noi khi ranh (~60 s). Cho nguoi dung bam nut: bat dau ghi am NGAY
            // (goi Opus cho trong outq, ~3.8 s) trong luc ket noi lai, de khong mat dau cau.
            int cmd = 0;
            while (!c->stop) {
                if (c->relisten) {
                    c->relisten = false;
                    c->auto_mode = false;
                    set_state(c, XZ_ST_IDLE);
                }
                if (xQueueReceive(c->cmdq, &cmd, pdMS_TO_TICKS(100)) == pdTRUE &&
                    (cmd == CMD_PTT_DOWN || cmd == CMD_WAKE)) {
                    q_drain(c->outq);
                    c->flush = true;
                    c->pre_rec = true;
                    c->auto_mode = cmd == CMD_WAKE;
                    c->beep = cmd == CMD_WAKE;
                    c->amode = AM_RECORD;
                    set_state(c, XZ_ST_LISTENING);
                    break;
                }
            }
        }
    } else if (!c->stop && (!rx || !buf)) {
        status(c, "Hết bộ nhớ");
    }
    free(rx);
    free(buf);
    ESP_LOGI(TAG, "net task exit");
    ctx_unref(c);
    vTaskDeleteWithCaps(NULL);
}

// ---------------------------------------------------------------- task am thanh

static void preempt_cb(void *ctx)
{
    xz_ctx_t *c = ctx;
    c->audio_lost = true;
    // Task am thanh dong + nha loa; cho toi 500 ms (hop dong audio_acquire: dong bo)
    if (xSemaphoreTake(c->preempt_done, pdMS_TO_TICKS(500)) != pdTRUE) {
        audio_release(AUDIO_OWNER);
    }
}

// AGC mic don gian: mic tren bo nho (thu that: dinh 400-1000 khi noi ~ -30 dBFS) lam ASR nghe nham.
// Khuech dai so de dinh khung tien toi AGC_TARGET: giam ngay khi to (khong meo), tang tu tu khi la
// tieng noi (dinh > AGC_FLOOR), khong khuech dai nhieu nen. Gioi han AGC_MAX.
#define AGC_TARGET  16000.0f
#define AGC_FLOOR   120
#define AGC_MAX     12.0f
#define AGC_MIN     0.5f
#define AGC_START   4.0f

static void agc_apply(float *g, int16_t *pcm, int n, int fpeak)
{
    if (fpeak > AGC_FLOOR) {
        float want = AGC_TARGET / (float)fpeak;
        want = want > AGC_MAX ? AGC_MAX : (want < AGC_MIN ? AGC_MIN : want);
        *g = want < *g ? want : *g + (want - *g) * 0.15f;
    }
    float k = *g;
    for (int i = 0; i < n; i++) {
        float v = pcm[i] * k;
        pcm[i] = (int16_t)(v > 32767.0f ? 32767 : (v < -32768.0f ? -32768 : v));
    }
}

static bool audio_up(xz_ctx_t *c)
{
    c->audio_lost = false;
    xSemaphoreTake(c->preempt_done, 0);
    if (!audio_acquire(AUDIO_OWNER, preempt_cb, c)) {
        return false;
    }
    if (audio_duplex_open(AUDIO_OWNER, RATE) != ESP_OK) {
        audio_close(AUDIO_OWNER);
        audio_release(AUDIO_OWNER);
        return false;
    }
    return true;
}

// Bip xac nhan tu danh thuc (1 kHz, BEEP_MS, nho, len/xuong 10 ms de khong lop bop).
static void play_beep(int16_t *buf, int cap)
{
    int n = RATE * BEEP_MS / 1000, ramp = RATE / 100;
    n = n > cap ? cap : n;
    for (int i = 0; i < n; i++) {
        float env = i < ramp ? (float)i / ramp : (i > n - ramp ? (float)(n - i) / ramp : 1.0f);
        buf[i] = (int16_t)(sinf(2.0f * (float)M_PI * 1000.0f * i / RATE) * 6000.0f * env);
    }
    audio_write(AUDIO_OWNER, buf, (size_t)n * 2, 1000);
}

// Task phat: giu quyen loa/mic (duplex), giai ma Opus tu may chu ra loa, bip.
static void play_task(void *arg)
{
    xz_ctx_t *c = arg;
    void *dec = NULL;
    int16_t *pcm = ps_malloc(FRAME_SAMPLES * 2 * 2);     // 60 ms (them cho cho khung 120 ms)
    esp_opus_dec_cfg_t dc = ESP_OPUS_DEC_CONFIG_DEFAULT();
    dc.sample_rate = RATE;   // libopus giai ma moi luong ve 16 kHz (I2S duplex chay mot tan so)
    dc.channel = 1;
    dc.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_60_MS;   // may chu gui khung 60 ms
    if (pcm && esp_opus_dec_open(&dc, sizeof(dc), &dec) == ESP_AUDIO_ERR_OK) {
        c->have_audio = audio_up(c);
        if (!c->have_audio) {
            status(c, "Không mở được micro/loa");
        }
    } else {
        status(c, "Không khởi tạo được Opus");
    }
    ESP_LOGI(TAG, "play task ready (%d), internal free %u", c->have_audio,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    while (!c->stop && dec && pcm) {
        if (c->audio_lost && c->have_audio) {
            ESP_LOGW(TAG, "audio taken by another owner");
            c->have_audio = false;
            audio_close(AUDIO_OWNER);   // cho task mic doc xong (khoa doc trong audio.c)
            audio_release(AUDIO_OWNER);
            xSemaphoreGive(c->preempt_done);
            if (c->amode == AM_RECORD) {
                c->amode = AM_IDLE;
            }
        }
        if (!c->have_audio && c->want_audio) {
            c->want_audio = false;
            c->have_audio = audio_up(c);
        }
        if (c->flush) {
            q_drain(c->inq);
            c->flush = false;
        }
        if (c->beep) {
            c->beep = false;
            if (c->have_audio) {
                play_beep(pcm, FRAME_SAMPLES * 2);
            }
        }
        pkt_t *p;
        if (xQueueReceive(c->inq, &p, pdMS_TO_TICKS(20)) != pdTRUE) {
            if (c->st == XZ_ST_SPEAKING && c->tts_stopped) {
                if (c->auto_mode) {
                    set_state(c, XZ_ST_LISTENING);   // task mang gui listen start auto
                    c->relisten = true;
                } else {
                    set_state(c, XZ_ST_IDLE);   // tu danh thuc lai san sang
                }
            }
            continue;
        }
        if (c->st == XZ_ST_THINKING || c->st == XZ_ST_IDLE) {
            set_state(c, XZ_ST_SPEAKING);
        }
        if (!c->have_audio) {
            c->have_audio = audio_up(c);
        }
        esp_audio_dec_in_raw_t raw = {.buffer = p->data, .len = p->len};
        esp_audio_dec_out_frame_t of = {.buffer = (uint8_t *)pcm, .len = FRAME_SAMPLES * 2 * 2};
        esp_audio_dec_info_t info;
        if (esp_opus_dec_decode(dec, &raw, &of, &info) == ESP_AUDIO_ERR_OK && of.decoded_size && c->have_audio) {
            audio_write(AUDIO_OWNER, pcm, of.decoded_size, 1000);
        }
        free(p);
    }
    if (c->have_audio) {
        c->have_audio = false;
        audio_close(AUDIO_OWNER);   // ve lai duong chi TX (cho task mic doc xong)
        audio_release(AUDIO_OWNER);
    }
    xSemaphoreGive(c->preempt_done);
    if (dec) {
        esp_opus_dec_close(dec);
    }
    free(pcm);
    ESP_LOGI(TAG, "play task exit");
    ctx_unref(c);
    vTaskDeleteWithCaps(NULL);
}

// Task mic: doc lien tuc khi app mo -> AGC -> (a) WakeNet "Jarvis" khi khong ghi am, (b) Opus len may chu
// khi dang ghi (bam noi hoac sau tu danh thuc).
static void mic_task(void *arg)
{
    xz_ctx_t *c = arg;
    void *enc = NULL;
    ww_t *ww = ww_open();
    int chunk = ww ? ww_chunk(ww) : 480;
    int16_t *in = ps_malloc((size_t)chunk * 2);
    int16_t *acc = ps_malloc((size_t)(FRAME_SAMPLES + chunk) * 2);   // gom 60 ms cho Opus
    uint8_t *opus = ps_malloc(OPUS_MAX);
    esp_opus_enc_config_t ec = ESP_OPUS_ENC_CONFIG_DEFAULT();
    ec.sample_rate = RATE;
    ec.channel = 1;
    ec.bitrate = ESP_OPUS_BITRATE_AUTO;
    ec.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS;
    ec.application_mode = ESP_OPUS_ENC_APPLICATION_VOIP;
    ec.complexity = 0;
    bool ok = in && acc && opus && esp_opus_enc_open(&ec, sizeof(ec), &enc) == ESP_AUDIO_ERR_OK;
    if (!ww) {
        status(c, "Không nạp được từ đánh thức");
    }
    ESP_LOGI(TAG, "mic task ready (wake words: %s), internal free %u, psram free %u", ww ? ww_words(ww) : "off",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    bool recording = false, strict = false;
    int frames = 0, nacc = 0, peak = 0;
    int lv_n = 0, lv_raw = 0, lv_out = 0;
    float agc = AGC_START;   // giu qua cac lan noi
    while (!c->stop && ok) {
        bool from_clip = false;
        if (!from_clip) {
            if (!c->have_audio) {
                if (c->amode == AM_RECORD) {
                    c->want_audio = true;   // bi bao thuc lay loa: bam noi -> xin lai
                }
                vTaskDelay(pdMS_TO_TICKS(50));
                continue;
            }
            if (audio_duplex_read(AUDIO_OWNER, in, (size_t)chunk * 2) != ESP_OK) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
        }
        int fpeak = 0;
        for (int i = 0; i < chunk; i++) {
            int v = in[i] < 0 ? -in[i] : in[i];
            fpeak = v > fpeak ? v : fpeak;
        }
        agc_apply(&agc, in, chunk, fpeak);
        // chan doan muc vao WakeNet: ~4 s mot dong, chi khi co tieng (dinh tho > 400)
        {
            int op = 0;
            for (int i = 0; i < chunk; i++) {
                int v = in[i] < 0 ? -in[i] : in[i];
                op = v > op ? v : op;
            }
            lv_raw = fpeak > lv_raw ? fpeak : lv_raw;
            lv_out = op > lv_out ? op : lv_out;
            if (++lv_n >= 4000 / (chunk / 16)) {
                if (lv_raw > 400 && c->amode != AM_RECORD) {
                    ESP_LOGI(TAG, "mic level: raw peak %d -> %d (agc x%.1f), wakenet wants %+.1f dB", lv_raw, lv_out,
                             agc, ww ? ww_gain_db(ww) : 0.0f);
                }
                lv_n = lv_raw = lv_out = 0;
            }
        }

        if (c->amode == AM_RECORD) {
            if (!recording) {
                recording = true;
                frames = nacc = peak = 0;
                esp_opus_enc_reset(enc);
            }
            peak = fpeak > peak ? fpeak : peak;
            memcpy(acc + nacc, in, (size_t)chunk * 2);
            nacc += chunk;
            if (nacc >= FRAME_SAMPLES) {
                esp_audio_enc_in_frame_t fi = {.buffer = (uint8_t *)acc, .len = FRAME_SAMPLES * 2};
                esp_audio_enc_out_frame_t fo = {.buffer = opus, .len = OPUS_MAX};
                if (esp_opus_enc_process(enc, &fi, &fo) == ESP_AUDIO_ERR_OK && fo.encoded_bytes) {
                    pkt_t *p = pkt_new(PK_OPUS, opus, fo.encoded_bytes);
                    if (p && xQueueSend(c->outq, &p, 0) != pdTRUE) {
                        free(p);
                    }
                    frames++;
                }
                nacc -= FRAME_SAMPLES;
                memmove(acc, acc + FRAME_SAMPLES, (size_t)nacc * 2);
            }
            continue;
        }
        if (recording) {
            recording = false;
            ESP_LOGI(TAG, "recorded %d frames (%d ms), mic peak %d, agc x%.1f%s", frames, frames * FRAME_MS, peak, agc,
                     c->auto_mode ? ", auto" : "");
            if (!c->auto_mode) {   // luot tu dong: may chu VAD da ket thuc, khong gui stop
                pkt_t *p = pkt_new(PK_LISTEN_STOP, NULL, 0);
                if (p && xQueueSend(c->outq, &p, pdMS_TO_TICKS(200)) != pdTRUE) {
                    free(p);
                }
            }
            if (ww) {
                ww_reset(ww);
            }
        }
        // Tu danh thuc: khi dang tra loi (khong co AEC) nguong chat hon va bo qua cau co ten tro ly
        if (ww && c->st != XZ_ST_ACTIVATION && c->st != XZ_ST_CONNECTING) {
            bool sp = c->st == XZ_ST_SPEAKING;
            if (sp != strict) {
                strict = sp;
                ww_set_strict(ww, strict);
            }
            const char *word = ww_detect(ww, in);
            if (word && !(sp && c->self_name)) {
                ESP_LOGI(TAG, "wake word '%s' (state %d)", word, c->st);
                c->wake_word = word;
                ww_reset(ww);
                int cmd = CMD_WAKE;
                xQueueSend(c->cmdq, &cmd, 0);
            }
        }
    }
    if (enc) {
        esp_opus_enc_close(enc);
    }
    ww_close(ww);
    free(in);
    free(acc);
    free(opus);
    ESP_LOGI(TAG, "mic task exit");
    ctx_unref(c);
    vTaskDeleteWithCaps(NULL);
}

// ---------------------------------------------------------------- API (ngu canh LVGL)

static void load_uuid(char *out, size_t n)
{
    nvs_handle_t h;
    size_t len = n;
    out[0] = 0;
    if (nvs_open("xiaozhi", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    if (nvs_get_str(h, "uuid", out, &len) != ESP_OK || strlen(out) != 36) {
        uint8_t u[16];
        esp_fill_random(u, sizeof(u));
        u[6] = (u[6] & 0x0F) | 0x40;
        u[8] = (u[8] & 0x3F) | 0x80;
        snprintf(out, n, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", u[0], u[1],
                 u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
        nvs_set_str(h, "uuid", out);
        nvs_commit(h);
    }
    nvs_close(h);
}

esp_err_t xz_start(const xz_cbs_t *cbs)
{
    if (s_ctx) {
        return ESP_ERR_INVALID_STATE;
    }
    // Phien truoc con task dang thoat (vd. dang cho HTTP): doi toi 2 s cho loa/mic duoc tra
    for (int i = 0; i < 20 && s_alive > 0; i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    xz_ctx_t *c = heap_caps_calloc(1, sizeof(*c), PSRAM);
    if (!c) {
        return ESP_ERR_NO_MEM;
    }
    c->cb = *cbs;
    c->tts_stopped = true;
    c->st = XZ_ST_IDLE;
    load_uuid(c->uuid, sizeof(c->uuid));
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(c->mac, sizeof(c->mac), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4],
             mac[5]);
    c->outq = xQueueCreateWithCaps(OUTQ_LEN, sizeof(pkt_t *), PSRAM);
    c->inq = xQueueCreateWithCaps(INQ_LEN, sizeof(pkt_t *), PSRAM);
    c->cmdq = xQueueCreateWithCaps(8, sizeof(int), PSRAM);
    c->preempt_done = xSemaphoreCreateBinary();
    c->refs = 3;
    if (!c->outq || !c->inq || !c->cmdq || !c->preempt_done) {
        c->refs = 1;
        taskENTER_CRITICAL(&s_mux);
        s_alive++;
        taskEXIT_CRITICAL(&s_mux);
        ctx_unref(c);
        return ESP_ERR_NO_MEM;
    }
    taskENTER_CRITICAL(&s_mux);
    s_alive += 3;
    taskEXIT_CRITICAL(&s_mux);
    // Task nao khong tao duoc thi tu tru tham chieu cua no; task da tao tu thoat khi thay stop
    if (xTaskCreatePinnedToCoreWithCaps(play_task, "xz_play", PLAY_STACK, c, 5, NULL, 1, MALLOC_CAP_SPIRAM) !=
        pdPASS) {
        c->stop = true;
        ctx_unref(c);
        ctx_unref(c);
        ctx_unref(c);
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCoreWithCaps(mic_task, "xz_mic", MIC_STACK, c, 5, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        c->stop = true;
        ctx_unref(c);   // mic
        ctx_unref(c);   // net (chua tao)
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCoreWithCaps(net_task, "xz_net", NET_STACK, c, 4, NULL, 0, MALLOC_CAP_SPIRAM) !=
        pdPASS) {
        c->stop = true;
        ctx_unref(c);   // net
        return ESP_ERR_NO_MEM;
    }
    s_ctx = c;
    // May chu dong socket khi ranh ~60 s: transport_ws in "E Error read data" -> da xu ly, giu log o muc nay
    esp_log_level_set("transport_ws", ESP_LOG_NONE);
    ESP_LOGI(TAG, "started");
    return ESP_OK;
}

void xz_stop(void)
{
    xz_ctx_t *c = s_ctx;
    s_ctx = NULL;
    if (c) {
        c->stop = true;   // task tu thoat va giai phong (ctx_unref)
        ESP_LOGI(TAG, "stop requested");
    }
}

void xz_ptt(bool down)
{
    xz_ctx_t *c = s_ctx;
    if (!c) {
        return;
    }
    c->ptt_held = down;
    int cmd = down ? CMD_PTT_DOWN : CMD_PTT_UP;
    xQueueSend(c->cmdq, &cmd, 0);
}

bool xz_busy(void)
{
    return s_alive > 0;
}

xz_state_t xz_get_state(void)
{
    xz_ctx_t *c = s_ctx;
    return c ? c->st : XZ_ST_IDLE;
}

