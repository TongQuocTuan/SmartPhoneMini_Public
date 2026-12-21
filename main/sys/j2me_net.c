// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Xem sys/j2me_net.h.
#include "sys/j2me_net.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "sys/j2me_vm.h"
#include "sys/wifi_mgr.h"

static const char *TAG = "j2me_net";

#define HTTP_TIMEOUT_MS   10000             // moi pha (DNS, ket noi, header, moi lan doc)
#define HTTP_MAX_BODY     (128u * 1024u)    // tra loi lon hon: loi IOException (game J2ME khong can)
#define HTTP_MAX_LIVE     2                 // task HTTP song cung luc (ke ca task bi bo lai)
#define HTTP_TASK_STACK   6144              // PSRAM: task chi dung mang, khong ghi flash
#define SOCK_IO_MS        5000              // send/recv: khong tien trien qua lau -> loi
#define SOCK_CONNECT_MAX  10000             // connect: toi da 10 s
#define WAIT_SLICE_MS     100               // moi lan cho: kiem tra yeu cau dung
#define MAX_SOCKS         4

#define TX_CAP            (32u * 1024u)     // hang gui moi socket (PSRAM)
#define TX_TASK_STACK     4096              // PSRAM: task chi goi send(), khong ghi flash

// Gui bat dong bo: write() cua game chi chep vao hang gui (TX_CAP) roi tra ve; task j2me_tx (core 1)
// day hang qua send(). Truoc day VM goi send() truc tiep: khi cua so TCP / hang doan lwIP day (nhieu
// nguoi choi = nhieu goi nho, TCP_NODELAY) moi write() chan ca VM toi 100+ ms -> 1-4 fps roi treo.
typedef struct {
    int fd;
    uint8_t *tx;            // vong TX_CAP byte
    uint32_t tx_head;       // vi tri byte dau chua gui
    uint32_t tx_len;        // so byte cho gui
    bool tx_err;            // send() loi: write() sau do bao loi
} jsock_t;

static jsock_t *s_socks[MAX_SOCKS];
static SemaphoreHandle_t s_tx_mtx;   // giu s_socks[] (them/xoa) va hang gui
static TaskHandle_t s_tx_task;
static volatile bool s_tx_quit;      // j2me_net_stop: task gui tu thoat

// Wi-Fi modem sleep (mac dinh WIFI_PS_MIN_MODEM) lam cham ACK/goi den toi khoang chu ky DTIM: game
// mang (Avatar) gui nhieu goi nho, bo dem gui 5.7 KB day -> moi write() chan VM 10-20 ms. Tat
// power save khi co socket J2ME mo, tra lai khi dong het.

static bool s_ps_saved;
static wifi_ps_type_t s_ps_old;

static void ps_update(void)
{
    int open = 0;
    for (int i = 0; i < MAX_SOCKS; i++) {
        open += s_socks[i] != NULL;
    }
    if (open && !s_ps_saved) {
        if (esp_wifi_get_ps(&s_ps_old) == ESP_OK && esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK) {
            s_ps_saved = true;
            ESP_LOGI(TAG, "wifi power save off while a game socket is open");
        }
    } else if (!open && s_ps_saved) {
        esp_wifi_set_ps(s_ps_old);
        s_ps_saved = false;
    }
}
static volatile bool s_abort;               // j2me_net_abort(true): moi cho tra loi ngay

void j2me_net_abort(bool on)
{
    s_abort = on;
}

static bool online(char *err, nj_size cap)
{
    if (wifi_mgr_get_state() == WIFI_MGR_CONNECTED) {
        return true;
    }
    if (err && cap) {
        snprintf(err, cap, "No Wi-Fi connection");
    }
    return false;
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

// ---------------------------------------------------------------- HTTP
//
// esp_http_client chi co timeout cho moi pha, khong huy duoc tu task khac. Yeu cau chay trong
// task rieng (stack PSRAM, chi mang); task VM cho tung lat WAIT_SLICE_MS va bo cuoc ngay khi co
// yeu cau dung (j2me_net_abort). Task bi bo lai tu giai phong moi thu khi xong.

typedef struct {
    // vao (ban sao trong cung khoi)
    const char *url, *method, *headers;
    const nj_u1 *body;
    nj_u4 body_len;
    // ra
    char *rh;
    nj_size rh_cap, rh_len;
    int status;
    nj_u1 *buf;
    size_t len;
    bool ok;
    // dong bo (duoi s_http_mux)
    bool done, abandoned;
} http_job_t;

static portMUX_TYPE s_http_mux = portMUX_INITIALIZER_UNLOCKED;
static int s_http_live;

int j2me_net_http_live(void)
{
    return s_http_live;
}

// Job phai dung? s_abort (dang dung game) hoac job da bi bo lai. Game moi xoa s_abort, nen task
// bi bo lai cua game truoc phai nhin co rieng cua no, khong thi chay het timeout va giu cho.
static bool job_stop(const http_job_t *j)
{
    return s_abort || ((volatile const http_job_t *)j)->abandoned;
}

static void job_free(http_job_t *j)
{
    heap_caps_free(j->buf);
    heap_caps_free(j);
}

static esp_err_t http_evt(esp_http_client_event_t *e)
{
    http_job_t *j = (http_job_t *)e->user_data;
    if (e->event_id == HTTP_EVENT_ON_HEADER && j && j->rh && e->header_key && e->header_value) {
        size_t need = strlen(e->header_key) + strlen(e->header_value) + 3;   // "k: v\n"
        if (j->rh_len + need < j->rh_cap) {   // khong cat giua dong
            j->rh_len += (nj_size)snprintf(j->rh + j->rh_len, j->rh_cap - j->rh_len, "%s: %s\n", e->header_key,
                                           e->header_value);
        }
    }
    return ESP_OK;
}

// Con du PSRAM cho n byte ma van giu J2ME_RESERVE cho he thong?
static bool room_for(size_t n)
{
    size_t fr = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    return fr > n && fr - n >= J2ME_RESERVE;
}

static void http_run(http_job_t *j)
{
    esp_http_client_config_t cfg = {
        .url = j->url,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .event_handler = http_evt,
        .user_data = j,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .disable_auto_redirect = false,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        return;
    }
    esp_http_client_method_t m = HTTP_METHOD_GET;
    if (strcmp(j->method, "POST") == 0) {
        m = HTTP_METHOD_POST;
    } else if (strcmp(j->method, "HEAD") == 0) {
        m = HTTP_METHOD_HEAD;
    }
    esp_http_client_set_method(c, m);
    // Header cua MIDlet: "Name: value\n" moi dong
    const char *p = j->headers;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        char line[256];
        if (l && l < sizeof(line)) {
            memcpy(line, p, l);
            line[l] = 0;
            if (line[l - 1] == '\r') {
                line[--l] = 0;
            }
            char *colon = strchr(line, ':');
            if (colon) {
                *colon = 0;
                char *v = colon + 1;
                while (*v == ' ') {
                    v++;
                }
                esp_http_client_set_header(c, line, v);
            }
        }
        if (!e) {
            break;
        }
        p = e + 1;
    }
    if (esp_http_client_open(c, (int)j->body_len) != ESP_OK || job_stop(j)) {
        goto out;
    }
    if (j->body_len && esp_http_client_write(c, (const char *)j->body, (int)j->body_len) != (int)j->body_len) {
        goto out;
    }
    if (job_stop(j)) {
        goto out;
    }
    int64_t clen = esp_http_client_fetch_headers(c);
    j->status = esp_http_client_get_status_code(c);
    if (clen > (int64_t)HTTP_MAX_BODY) {
        ESP_LOGW(TAG, "response too big (%lld B)", (long long)clen);
        goto out;
    }
    // Doc than: theo Content-Length neu co, khong thi doc den het (toi da HTTP_MAX_BODY).
    // Moi lan cap/noi bo dem deu giu J2ME_RESERVE PSRAM cho he thong.
    size_t cap = clen > 0 ? (size_t)clen : 16384;
    if (!room_for(cap) || !(j->buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM))) {
        ESP_LOGW(TAG, "no memory for the response");
        goto out;
    }
    for (;;) {
        if (job_stop(j)) {
            goto out;
        }
        if (j->len == cap) {
            if (clen > 0) {
                break;   // du Content-Length
            }
            if (cap >= HTTP_MAX_BODY) {
                ESP_LOGW(TAG, "response too big (> %u B)", (unsigned)HTTP_MAX_BODY);
                goto out;
            }
            size_t nc = cap * 2 > HTTP_MAX_BODY ? HTTP_MAX_BODY : cap * 2;
            nj_u1 *nb = room_for(nc) ? heap_caps_realloc(j->buf, nc, MALLOC_CAP_SPIRAM) : NULL;
            if (!nb) {
                ESP_LOGW(TAG, "no memory for the response");
                goto out;
            }
            j->buf = nb;
            cap = nc;
        }
        // Doc tung phan <= 1 KB: esp_http_client_read chi tra ve khi day bo dem, nen doc lon
        // tren mang cham se khong kiem tra job_stop trong rat lau.
        size_t want = cap - j->len < 1024 ? cap - j->len : 1024;
        int r = esp_http_client_read(c, (char *)j->buf + j->len, (int)want);
        if (r < 0) {
            goto out;
        }
        if (r == 0) {
            break;
        }
        j->len += (size_t)r;
    }
    j->ok = true;
out:
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
}

static void http_task(void *arg)
{
    http_job_t *j = (http_job_t *)arg;
    http_run(j);
    bool drop;
    portENTER_CRITICAL(&s_http_mux);
    j->done = true;
    drop = j->abandoned;
    s_http_live--;
    portEXIT_CRITICAL(&s_http_mux);
    if (drop) {
        job_free(j);   // task VM da bo cuoc: tu don
    }
    vTaskDeleteWithCaps(NULL);
}

nj_status j2me_net_http(void *ud, const char *url, const char *method, const char *headers,
                        const nj_u1 *body, nj_u4 body_len, int *status, char *rheaders, nj_size rheaders_cap,
                        nj_u1 **out_body, nj_u4 *out_len, void *(*alloc)(void *aud, nj_u4 n), void *aud)
{
    (void)ud;
    bool loop = url && (strncmp(url, "http://127.0.0.1", 16) == 0 || strncmp(url, "http://localhost", 16) == 0);
    if (!url || s_abort || (!loop && !online(NULL, 0))) {
        return NJ_ERR;
    }
    if (!method) {
        method = "GET";
    }
    if (!headers) {
        headers = "";
    }
    if (rheaders && rheaders_cap) {
        rheaders[0] = 0;
    }
    // Mot khoi PSRAM: job + ban sao url/method/headers/body + bo dem header tra ve
    size_t ul = strlen(url) + 1, ml = strlen(method) + 1, hl = strlen(headers) + 1;
    size_t rc_cap = rheaders ? rheaders_cap : 0;
    size_t total = sizeof(http_job_t) + ul + ml + hl + body_len + rc_cap;
    if (!room_for(total)) {
        return NJ_ERR;
    }
    http_job_t *j = heap_caps_calloc(1, total, MALLOC_CAP_SPIRAM);
    if (!j) {
        return NJ_ERR;
    }
    char *p = (char *)(j + 1);
    memcpy(p, url, ul);
    j->url = p;
    p += ul;
    memcpy(p, method, ml);
    j->method = p;
    p += ml;
    memcpy(p, headers, hl);
    j->headers = p;
    p += hl;
    if (body_len) {
        memcpy(p, body, body_len);
        j->body = (const nj_u1 *)p;
        j->body_len = body_len;
        p += body_len;
    }
    j->rh = rc_cap ? p : NULL;
    j->rh_cap = (nj_size)rc_cap;

    // Cho co cho (toi da HTTP_TIMEOUT_MS): game co the gui yeu cau tu nhieu luong cung luc
    int64_t slot_end = now_ms() + HTTP_TIMEOUT_MS;
    bool full;
    for (;;) {
        portENTER_CRITICAL(&s_http_mux);
        full = s_http_live >= HTTP_MAX_LIVE;
        if (!full) {
            s_http_live++;
        }
        portEXIT_CRITICAL(&s_http_mux);
        if (!full || s_abort || now_ms() >= slot_end) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(WAIT_SLICE_MS));
    }
    if (full) {
        ESP_LOGW(TAG, "too many HTTP requests in flight");
        job_free(j);
        return NJ_ERR;
    }
    if (xTaskCreatePinnedToCoreWithCaps(http_task, "j2me_http", HTTP_TASK_STACK, j, 2, NULL, 0,
                                        MALLOC_CAP_SPIRAM) != pdPASS) {
        portENTER_CRITICAL(&s_http_mux);
        s_http_live--;
        portEXIT_CRITICAL(&s_http_mux);
        job_free(j);
        return NJ_ERR;
    }
    // Cho xong; yeu cau dung -> bo cuoc ngay (task tu don)
    for (;;) {
        bool done, gave_up = false;
        portENTER_CRITICAL(&s_http_mux);
        done = j->done;
        if (!done && s_abort) {
            j->abandoned = gave_up = true;
        }
        portEXIT_CRITICAL(&s_http_mux);
        if (gave_up) {
            ESP_LOGI(TAG, "HTTP request abandoned (game stopping)");
            return NJ_ERR;
        }
        if (done) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    nj_status rc = NJ_ERR;
    if (j->ok && !s_abort) {
        nj_u1 *ob = alloc(aud, (nj_u4)(j->len ? j->len : 1));   // bo nho VM (dem trong heap Java)
        if (ob) {
            memcpy(ob, j->buf, j->len);
            *out_body = ob;
            *out_len = (nj_u4)j->len;
            *status = j->status;
            if (j->rh && rheaders) {
                memcpy(rheaders, j->rh, j->rh_len + 1 <= rheaders_cap ? j->rh_len + 1 : rheaders_cap);
                rheaders[rheaders_cap - 1] = 0;
            }
            rc = NJ_OK;
        }
    }
    // Chi log host: URL co the mang token phien
    const char *h = strstr(url, "://");
    h = h ? h + 3 : url;
    int hn = (int)strcspn(h, "/?:");
    if (rc == NJ_OK) {
        ESP_LOGI(TAG, "%s %.*s -> %d, %u B", method, hn, h, j->status, (unsigned)j->len);
    } else {
        ESP_LOGW(TAG, "%s %.*s failed", method, hn, h);
    }
    job_free(j);
    return rc;
}

// ---------------------------------------------------------------- TCP

bool j2me_net_parse_socket_url(const char *url, char *host, size_t host_cap, int *port)
{
    if (!url || !host || !host_cap || !port) {
        return false;
    }
    if (strncmp(url, "socket://", 9) == 0) {
        url += 9;
    }
    const char *colon = strrchr(url, ':');
    if (!colon || colon == url) {
        return false;
    }
    size_t hl = (size_t)(colon - url);
    if (hl >= host_cap) {
        return false;
    }
    char *end = NULL;
    long p = strtol(colon + 1, &end, 10);
    if (end == colon + 1 || p <= 0 || p > 65535 || (*end && *end != ';' && *end != '/')) {
        return false;
    }
    memcpy(host, url, hl);
    host[hl] = 0;
    *port = (int)p;
    return true;
}

// Handle VM dua lai co dung la socket dang mo? (handle nam trong truong doi tuong Java)
static int sock_slot(const void *handle)
{
    for (int i = 0; handle && i < MAX_SOCKS; i++) {
        if (s_socks[i] == handle) {
            return i;
        }
    }
    return -1;
}

// Cho fd doc/ghi duoc toi da ms (tung lat WAIT_SLICE_MS, kiem tra yeu cau dung).
// 1: san sang, 0: het gio, -1: loi hoac dang dung.
static int wait_fd(int fd, bool wr, uint32_t ms)
{
    int64_t end = now_ms() + ms;
    for (;;) {
        if (s_abort) {
            return -1;
        }
        int64_t left = end - now_ms();
        if (left <= 0) {
            return 0;
        }
        if (left > WAIT_SLICE_MS) {
            left = WAIT_SLICE_MS;
        }
        fd_set fs;
        FD_ZERO(&fs);
        FD_SET(fd, &fs);
        struct timeval tv = {.tv_sec = 0, .tv_usec = (long)left * 1000};
        int r = select(fd + 1, wr ? NULL : &fs, wr ? &fs : NULL, NULL, &tv);
        if (r < 0) {
            return errno == EINTR ? 0 : -1;
        }
        if (r > 0) {
            return 1;
        }
    }
}

// Task gui: lap qua cac socket co hang gui, send(MSG_DONTWAIT) doan lien tuc dai nhat duoc (gop cac
// write nho thanh it doan TCP). Giu s_tx_mtx khi send() (khong chan) nen close() khong the dong fd
// giua chung. Cua so TCP day: thu lai sau 5 ms.
static void tx_task(void *arg)
{
    (void)arg;
    while (!s_tx_quit) {
        bool pending = false;
        bool blocked = false;
        xSemaphoreTake(s_tx_mtx, portMAX_DELAY);
        for (int i = 0; i < MAX_SOCKS; i++) {
            jsock_t *s = s_socks[i];
            while (s && s->fd >= 0 && s->tx_len && !s->tx_err) {
                uint32_t n = s->tx_len;
                if (n > TX_CAP - s->tx_head) {
                    n = TX_CAP - s->tx_head;
                }
                int r = send(s->fd, s->tx + s->tx_head, n, MSG_DONTWAIT);
                if (r > 0) {
                    s->tx_head = (s->tx_head + (uint32_t)r) % TX_CAP;
                    s->tx_len -= (uint32_t)r;
                    continue;
                }
                if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                    blocked = true;
                } else {
                    ESP_LOGW(TAG, "send failed (fd %d, errno %d)", s->fd, errno);
                    s->tx_err = true;
                }
                break;
            }
            if (s && s->tx_len && !s->tx_err) {
                pending = true;
            }
        }
        xSemaphoreGive(s_tx_mtx);
        if (!pending) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        } else if (blocked) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
        }
    }
    s_tx_task = NULL;
    __sync_synchronize();
    vTaskDeleteWithCaps(NULL);
}

static bool tx_start(void)
{
    if (!s_tx_mtx) {
        s_tx_mtx = xSemaphoreCreateMutex();
        if (!s_tx_mtx) {
            return false;
        }
    }
    s_tx_quit = false;
    if (!s_tx_task &&
        xTaskCreatePinnedToCoreWithCaps(tx_task, "j2me_tx", TX_TASK_STACK, NULL, 3, &s_tx_task, 1,
                                        MALLOC_CAP_SPIRAM) != pdPASS) {
        s_tx_task = NULL;
        return false;
    }
    return true;
}

void *j2me_net_connect(void *ud, const char *url, nj_u4 timeout_ms, nj_socket_info *info, char *err, nj_size err_cap)
{
    (void)ud;
    char host[64];
    int port;
    if (!j2me_net_parse_socket_url(url, host, sizeof(host), &port)) {
        snprintf(err, err_cap, "Bad socket address: %s", url ? url : "");
        return NULL;
    }
    if (s_abort) {
        snprintf(err, err_cap, "Stopped");
        return NULL;
    }
    bool loop = strcmp(host, "127.0.0.1") == 0 || strcmp(host, "localhost") == 0;   // khong can Wi-Fi
    if (!loop && !online(err, err_cap)) {
        return NULL;
    }
    int slot = -1;
    for (int i = 0; i < MAX_SOCKS && slot < 0; i++) {
        if (!s_socks[i]) {
            slot = i;
        }
    }
    if (slot < 0) {
        snprintf(err, err_cap, "Too many open connections");
        return NULL;
    }
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    struct addrinfo *res = NULL;
    char ps[8];
    snprintf(ps, sizeof(ps), "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) != 0 || !res) {
        snprintf(err, err_cap, "Cannot resolve %s", host);
        return NULL;
    }
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        snprintf(err, err_cap, "No free socket");
        return NULL;
    }
    // Socket khong chan suot doi song: moi cho deu qua select tung lat (dung duoc giua chung)
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    struct timeval to = {.tv_sec = SOCK_IO_MS / 1000, .tv_usec = 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof(to));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
    int r = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (r < 0 && errno != EINPROGRESS) {
        close(fd);
        snprintf(err, err_cap, "Cannot connect to %s:%d", host, port);
        return NULL;
    }
    if (r < 0) {
        uint32_t ms = timeout_ms && timeout_ms < SOCK_CONNECT_MAX ? timeout_ms : SOCK_CONNECT_MAX;
        int so = 0;
        socklen_t sl = sizeof(so);
        int w = wait_fd(fd, true, ms);
        if (w <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &so, &sl) != 0 || so) {
            close(fd);
            if (w < 0 && s_abort) {
                snprintf(err, err_cap, "Stopped");
            } else {
                snprintf(err, err_cap, "Cannot connect to %s:%d", host, port);
            }
            return NULL;
        }
    }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    jsock_t *s = calloc(1, sizeof(*s));
    if (s) {
        s->tx = heap_caps_malloc(TX_CAP, MALLOC_CAP_SPIRAM);
    }
    if (!s || !s->tx || !tx_start()) {
        if (s) {
            free(s->tx);
            free(s);
        }
        close(fd);
        snprintf(err, err_cap, "Out of memory");
        return NULL;
    }
    s->fd = fd;
    xSemaphoreTake(s_tx_mtx, portMAX_DELAY);
    s_socks[slot] = s;
    xSemaphoreGive(s_tx_mtx);
    if (info) {
        memset(info, 0, sizeof(*info));
        snprintf(info->address, sizeof(info->address), "%s", host);
        info->port = port;
        struct sockaddr_in la;
        socklen_t ll = sizeof(la);
        if (getsockname(fd, (struct sockaddr *)&la, &ll) == 0) {
            inet_ntoa_r(la.sin_addr, info->local_address, sizeof(info->local_address));
            info->local_port = ntohs(la.sin_port);
        }
    }
    ESP_LOGI(TAG, "connected %s:%d (fd %d)", host, port, fd);
    ps_update();
    return s;
}

int j2me_net_read(void *ud, void *handle, nj_u1 *buf, int len, nj_u4 timeout_ms)
{
    (void)ud;
    jsock_t *s = (jsock_t *)handle;
    if (sock_slot(s) < 0 || s->fd < 0 || len <= 0 || s_abort) {
        return -1;
    }
    // timeout 0 (VM hien tai): chi hoi, khong cho; VM cho luong Java ngu roi hoi lai.
    // timeout > 0: cho toi da 250 ms de yeu cau dung co tac dung ngay.
    if (timeout_ms) {
        int w = wait_fd(s->fd, false, timeout_ms < 250 ? timeout_ms : 250);
        if (w <= 0) {
            return w;   // 0: chua co gi, -1: loi / dang dung
        }
    }
    int n = recv(s->fd, buf, (size_t)len, MSG_DONTWAIT);
    if (n == 0) {
        return -1;   // phia kia dong
    }
    if (n < 0) {
        return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
    }
    return n;
}

static int net_write_(void *ud, void *handle, const nj_u1 *buf, int len);
int j2me_net_write(void *ud, void *handle, const nj_u1 *buf, int len)
{
    return net_write_(ud, handle, buf, len);
}

static int net_write_(void *ud, void *handle, const nj_u1 *buf, int len)
{
    (void)ud;
    jsock_t *s = (jsock_t *)handle;
    if (sock_slot(s) < 0 || s->fd < 0) {
        return -1;
    }
    int done = 0;
    int64_t last = now_ms();   // lan cuoi chep duoc vao hang
    while (done < len) {
        if (s_abort) {
            return -1;
        }
        xSemaphoreTake(s_tx_mtx, portMAX_DELAY);
        bool bad = s->tx_err;
        uint32_t room = TX_CAP - s->tx_len;
        uint32_t n = (uint32_t)(len - done) < room ? (uint32_t)(len - done) : room;
        if (!bad && n) {
            uint32_t at = (s->tx_head + s->tx_len) % TX_CAP;
            uint32_t a = n < TX_CAP - at ? n : TX_CAP - at;
            memcpy(s->tx + at, buf + done, a);
            memcpy(s->tx, buf + done + a, n - a);
            s->tx_len += n;
        }
        xSemaphoreGive(s_tx_mtx);
        if (bad) {
            return -1;
        }
        if (n) {
            done += (int)n;
            last = now_ms();
            xTaskNotifyGive(s_tx_task);
            continue;
        }
        // Hang day (mang khong theo kip): VM cho nhu truoc, qua SOCK_IO_MS khong tien -> loi
        if (now_ms() - last >= SOCK_IO_MS) {
            ESP_LOGW(TAG, "send stalled (fd %d)", s->fd);
            return -1;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return done;
}

// Byte dem duoc doc ngay. lwIP o day khong co FIONREAD (CONFIG_LWIP_SO_RCVBUF tat) nen dem bang
// recv(MSG_PEEK): chi thay doan TCP dau tien -> co the it hon thuc te (available() cho phep vay).
// -2 = phia kia da dong va khong con gi: VM dung chan doc DataInputStream o muc Java khi chua co byte
// nao, nen can biet khi nao se khong bao gio co them.
int j2me_net_available(void *ud, void *handle)
{
    (void)ud;
    static EXT_RAM_BSS_ATTR uint8_t peek[512];   // chi task VM goi
    jsock_t *s = (jsock_t *)handle;
    if (sock_slot(s) < 0 || s->fd < 0) {
        return -1;
    }
    int n = 0;
    if (ioctl(s->fd, FIONREAD, &n) == 0 && n > 0) {
        return n;
    }
    int r = recv(s->fd, peek, sizeof(peek), MSG_PEEK | MSG_DONTWAIT);
    if (r > 0) {
        return r;
    }
    if (r == 0) {
        return -2;
    }
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
}

void j2me_net_close(void *ud, void *handle)
{
    (void)ud;
    int i = sock_slot(handle);
    if (i < 0) {
        return;   // khong phai socket dang mo (da dong): khong free hai lan
    }
    jsock_t *s = s_socks[i];
    // Gui not hang (toi da 1 s) truoc khi dong: game thuong ghi roi close() ngay
    for (int t = 0; t < 200 && !s_abort; t++) {
        xSemaphoreTake(s_tx_mtx, portMAX_DELAY);
        bool idle = !s->tx_len || s->tx_err;
        xSemaphoreGive(s_tx_mtx);
        if (idle) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    xSemaphoreTake(s_tx_mtx, portMAX_DELAY);
    s_socks[i] = NULL;   // task gui khong con thay socket nay
    xSemaphoreGive(s_tx_mtx);
    if (s->fd >= 0) {
        shutdown(s->fd, SHUT_RDWR);
        close(s->fd);
    }
    free(s->tx);
    free(s);
    ps_update();
}

void j2me_net_close_all(void)
{
    for (int i = 0; i < MAX_SOCKS; i++) {
        if (s_socks[i]) {
            j2me_net_close(NULL, s_socks[i]);
        }
    }
}

void j2me_net_stop(void)
{
    j2me_net_close_all();
    if (s_tx_task) {
        s_tx_quit = true;
        __sync_synchronize();
        xTaskNotifyGive(s_tx_task);
        for (int i = 0; i < 100 && s_tx_task; i++) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        if (s_tx_task) {
            ESP_LOGW(TAG, "j2me_tx did not exit");
            return;   // giu mutex: task van co the dung no
        }
    }
    if (s_tx_mtx) {
        vSemaphoreDelete(s_tx_mtx);   // task gui da ra khoi vong lap, moi socket da dong
        s_tx_mtx = NULL;
    }
}
