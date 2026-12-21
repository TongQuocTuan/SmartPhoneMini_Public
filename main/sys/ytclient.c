// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Client YouTubeServer: tim may tinh (UDP), HTTP GET toi gian qua socket, luong phat, JPEG nhanh.
#include "sys/ytclient.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"

static const char *TAG = "ytclient";

#define HTTP_TIMEOUT_MS  20000   // tim kiem tren may tinh co the mat vai giay (yt-dlp)
#define HDR_MAX          1024
#define BODY_MAX         (512 * 1024)

static char s_host[32];
static char s_manual[32];
static SemaphoreHandle_t s_host_mtx;

static void host_lock(void)
{
    if (!s_host_mtx) {
        static StaticSemaphore_t buf;
        s_host_mtx = xSemaphoreCreateMutexStatic(&buf);   // lan dau: chua co task nao khac dung
    }
    xSemaphoreTake(s_host_mtx, portMAX_DELAY);
}

void yt_forget_server(void)
{
    host_lock();
    s_host[0] = 0;
    xSemaphoreGive(s_host_mtx);
}

void yt_set_manual_host(const char *host)
{
    host_lock();
    snprintf(s_manual, sizeof(s_manual), "%s", host ? host : "");
    s_host[0] = 0;
    xSemaphoreGive(s_host_mtx);
}

const char *yt_manual_host(void)
{
    return s_manual;
}

static bool discover(char *host, size_t n, uint32_t timeout_ms, volatile bool *stop);

bool yt_discover(char *host, size_t n, uint32_t timeout_ms)
{
    return discover(host, n, timeout_ms, NULL);
}

// stop != NULL: thoat som (<= ~0.4 s) khi *stop (nguoi xem da bam lui / tua)
static bool discover(char *host, size_t n, uint32_t timeout_ms, volatile bool *stop)
{
    host_lock();
    if (s_host[0]) {
        snprintf(host, n, "%s", s_host);
        xSemaphoreGive(s_host_mtx);
        return true;
    }
    xSemaphoreGive(s_host_mtx);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return false;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    struct timeval tv = {.tv_sec = 0, .tv_usec = 400000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(YT_UDP_PORT),
                             .sin_addr.s_addr = htonl(INADDR_BROADCAST)};
    struct sockaddr_in man = to;
    host_lock();
    bool has_man = s_manual[0] && inet_aton(s_manual, &man.sin_addr);
    xSemaphoreGive(s_host_mtx);
    bool ok = false;
    int64_t end = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (!ok && esp_timer_get_time() < end && !(stop && *stop)) {
        sendto(fd, "YTSRV?", 6, 0, (struct sockaddr *)&to, sizeof(to));
        if (has_man) {
            sendto(fd, "YTSRV?", 6, 0, (struct sockaddr *)&man, sizeof(man));   // khac mang con
        }
        char buf[32];
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int r = recvfrom(fd, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &fl);
        if (r >= 5 && memcmp(buf, "YTSRV", 5) == 0) {
            char ip[20];
            inet_ntoa_r(from.sin_addr, ip, sizeof(ip));
            host_lock();
            snprintf(s_host, sizeof(s_host), "%s", ip);
            xSemaphoreGive(s_host_mtx);
            snprintf(host, n, "%s", ip);
            ESP_LOGI(TAG, "server %s", ip);
            ok = true;
        }
    }
    close(fd);
    return ok;
}

// Ket noi + gui GET, doc qua header HTTP. Tra fd, *clen = Content-Length (-1 neu khong co). <0 loi.
// stop != NULL: connect va header deu doi tung lat POLL_MS, *stop -> tra -12 trong <= POLL_MS
// (phien phat bi huy khi may tinh con dang chay yt-dlp / ffmpeg: nha PSRAM + task ngay).
#define CONNECT_MS 3000   // may tinh cung mang LAN: tra loi SYN rat nhanh
#define POLL_MS    100

static bool stopped(volatile bool *stop)
{
    return stop && *stop;
}

static int http_open_m(const char *method, const char *path, uint32_t timeout_ms, int *clen,
                       volatile bool *stop)
{
    char host[32];
    if (!discover(host, sizeof(host), 3000, stop)) {
        return stopped(stop) ? -12 : -1;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -2;
    }
    // recv chan toi da POLL_MS khi co stop (vong lap ben duoi tu dem timeout_ms)
    uint32_t slice = stop ? POLL_MS : timeout_ms;
    struct timeval tv = {.tv_sec = slice / 1000, .tv_usec = (slice % 1000) * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct timeval stv = {.tv_sec = timeout_ms / 1000, .tv_usec = (timeout_ms % 1000) * 1000};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof(stv));
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(YT_HTTP_PORT)};
    inet_aton(host, &a.sin_addr);
    // connect khong chan + select tung lat: co timeout, dung som duoc
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int cr = connect(fd, (struct sockaddr *)&a, sizeof(a));
    int cerr = cr == 0 ? 0 : errno;
    if (cr != 0 && cerr == EINPROGRESS) {
        int64_t end = esp_timer_get_time() + (int64_t)CONNECT_MS * 1000;
        cerr = ETIMEDOUT;
        while (!stopped(stop) && esp_timer_get_time() < end) {
            fd_set ws;
            FD_ZERO(&ws);
            FD_SET(fd, &ws);
            struct timeval ptv = {.tv_sec = 0, .tv_usec = POLL_MS * 1000};
            int sr = select(fd + 1, NULL, &ws, NULL, &ptv);
            if (sr > 0) {
                int so = 0;
                socklen_t sl = sizeof(so);
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &so, &sl);
                cerr = so;
                break;
            }
            if (sr < 0 && errno != EINTR) {
                cerr = errno;
                break;
            }
        }
    }
    if (stopped(stop)) {
        close(fd);
        return -12;
    }
    if (cerr != 0) {
        ESP_LOGW(TAG, "connect %s failed (%d)", host, cerr);
        close(fd);
        yt_forget_server();   // may tinh doi IP / tat: lan sau tim lai
        return -3;
    }
    fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
    char req[400];
    int n = snprintf(req, sizeof(req), "%s %s HTTP/1.0\r\nHost: %s\r\nContent-Length: 0\r\n\r\n", method, path,
                     host);
    if (n >= (int)sizeof(req) || send(fd, req, n, 0) != n) {
        close(fd);
        return -4;
    }
    // doc tung byte toi "\r\n\r\n" (header ngan, it lan)
    char hdr[HDR_MAX];
    int hl = 0;
    int64_t last = esp_timer_get_time();
    while (hl < HDR_MAX - 1) {
        if (stopped(stop)) {
            close(fd);
            return -12;
        }
        int r = recv(fd, hdr + hl, 1, 0);
        if (r < 0 && stop && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) &&
            esp_timer_get_time() - last <= (int64_t)timeout_ms * 1000) {
            continue;   // het lat POLL_MS: xem lai stop
        }
        if (r <= 0) {
            close(fd);
            return -5;
        }
        last = esp_timer_get_time();
        hl++;
        if (hl >= 4 && memcmp(hdr + hl - 4, "\r\n\r\n", 4) == 0) {
            break;
        }
    }
    hdr[hl] = 0;
    int code = 0;
    if (sscanf(hdr, "HTTP/%*d.%*d %d", &code) != 1 || code != 200) {
        ESP_LOGW(TAG, "%s -> HTTP %d", path, code);
        close(fd);
        return -6;
    }
    *clen = -1;
    const char *cl = strcasestr(hdr, "Content-Length:");
    if (cl) {
        *clen = atoi(cl + 15);
    }
    return fd;
}

static int http_open(const char *path, uint32_t timeout_ms, int *clen, volatile bool *stop)
{
    return http_open_m("GET", path, timeout_ms, clen, stop);
}

int yt_read_full(int fd, void *buf, size_t n, uint32_t timeout_ms, volatile bool *stop)
{
    uint8_t *p = (uint8_t *)buf;
    int64_t last = esp_timer_get_time();
    while (n) {
        if (stop && *stop) {
            return -2;
        }
        int r = recv(fd, p, n, 0);
        if (r > 0) {
            p += r;
            n -= (size_t)r;
            last = esp_timer_get_time();
            continue;
        }
        if (r == 0) {
            return -1;   // may tinh dong
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            return -1;
        }
        if (esp_timer_get_time() - last > (int64_t)timeout_ms * 1000) {
            return -3;
        }
    }
    return 0;
}

static int http_body(const char *method, const char *path, uint8_t **buf, size_t *len)
{
    int clen;
    int fd = http_open_m(method, path, HTTP_TIMEOUT_MS, &clen, NULL);
    if (fd < 0) {
        return fd;
    }
    size_t cap = clen > 0 ? (size_t)clen : 16384, n = 0;
    if (cap > BODY_MAX) {
        close(fd);
        return -7;
    }
    uint8_t *b = heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int ret = b ? 0 : -8;
    while (b) {
        if (clen > 0 && n >= (size_t)clen) {
            break;
        }
        if (n == cap) {
            if (cap >= BODY_MAX) {
                ret = -7;
                break;
            }
            uint8_t *nb = heap_caps_realloc(b, cap * 2 + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!nb) {
                ret = -8;
                break;
            }
            b = nb;
            cap *= 2;
        }
        int r = recv(fd, b + n, cap - n, 0);
        if (r <= 0) {
            if (clen > 0) {
                ret = -9;   // dut giua chung
            }
            break;
        }
        n += (size_t)r;
    }
    close(fd);
    if (ret) {
        free(b);
        return ret;
    }
    b[n] = 0;
    *buf = b;
    *len = n;
    return 0;
}

int yt_get(const char *path, uint8_t **buf, size_t *len)
{
    return http_body("GET", path, buf, len);
}

static int parse_list(const char *json, yt_item_t *out, int max)
{
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return -10;
    }
    int n = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, root) {
        if (n >= max) {
            break;
        }
        const cJSON *id = cJSON_GetObjectItem(e, "id"), *t = cJSON_GetObjectItem(e, "title");
        const cJSON *c = cJSON_GetObjectItem(e, "channel"), *d = cJSON_GetObjectItem(e, "dur");
        if (!cJSON_IsString(id)) {
            continue;
        }
        yt_item_t *it = &out[n++];
        memset(it, 0, sizeof(*it));
        snprintf(it->id, sizeof(it->id), "%s", id->valuestring);
        snprintf(it->title, sizeof(it->title), "%s", cJSON_IsString(t) ? t->valuestring : "");
        snprintf(it->channel, sizeof(it->channel), "%s", cJSON_IsString(c) ? c->valuestring : "");
        it->dur_s = cJSON_IsNumber(d) ? (uint32_t)d->valuedouble : 0;
    }
    cJSON_Delete(root);
    return n;
}

static int get_list(const char *path, yt_item_t *out, int max)
{
    uint8_t *b;
    size_t n;
    int r = yt_get(path, &b, &n);
    if (r) {
        return r;
    }
    r = parse_list((const char *)b, out, max);
    free(b);
    return r;
}

int yt_feed(const char *tab, yt_item_t *out, int max)
{
    char path[64];
    snprintf(path, sizeof(path), "/api/feed?tab=%s", tab);
    return get_list(path, out, max);
}

int yt_search(const char *query, yt_item_t *out, int max)
{
    char path[360] = "/api/search?q=";
    size_t o = strlen(path);
    for (const uint8_t *p = (const uint8_t *)query; *p && o + 4 < sizeof(path); p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
            *p == '_' || *p == '.') {
            path[o++] = (char)*p;
        } else if (*p == ' ') {
            path[o++] = '+';
        } else {
            o += (size_t)snprintf(path + o, sizeof(path) - o, "%%%02X", *p);
        }
    }
    path[o] = 0;
    return get_list(path, out, max);
}


bool yt_thumb(const char *id, uint16_t *dst)
{
    char path[48];
    snprintf(path, sizeof(path), "/thumb/%s.jpg", id);
    uint8_t *b;
    size_t n;
    if (yt_get(path, &b, &n)) {
        return false;
    }
    bool ok = yt_jpeg_decode(1, b, n, dst, YT_THUMB_W, YT_THUMB_H);
    free(b);
    return ok;
}

// ---------------------------------------------------------------- luong phat

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;
    for (int i = n - 1; i >= 0; i--) {
        v = (v << 8) | p[i];
    }
    return v;
}

int yt_parse_hdr(const uint8_t *b, size_t n, yt_hdr_t *h)
{
    if (n < YT_HDR_LEN || memcmp(b, "YTS1", 4) != 0) {
        return -1;
    }
    h->w = (uint16_t)le(b + 4, 2);
    h->h = (uint16_t)le(b + 6, 2);
    h->fps = (uint16_t)le(b + 8, 2);
    h->rate = le(b + 10, 4);
    h->ch = b[14];
    h->dur_ms = le(b + 15, 4);
    h->start_ms = le(b + 19, 4);
    if (!h->w || !h->h || h->w > 320 || h->h > 320 || !h->fps || h->fps > 60 || h->ch < 1 || h->ch > 2) {
        return -1;
    }
    return YT_HDR_LEN;
}

int yt_parse_rec(const uint8_t *b, size_t n, uint8_t *type, uint32_t *len)
{
    if (n < 1) {
        return 0;
    }
    if (b[0] != 'V' && b[0] != 'A' && b[0] != 'E') {
        return -1;
    }
    if (n < YT_REC_LEN) {
        return 0;
    }
    *type = b[0];
    *len = le(b + 1, 4);
    return YT_REC_LEN;
}

int yt_play_open(const char *id, uint32_t start_s, yt_hdr_t *hdr, volatile bool *stop)
{
    char path[40];
    snprintf(path, sizeof(path), "/play/%s", id);
    return yt_stream_open(path, start_s, hdr, stop);
}

int yt_stream_open(const char *spath, uint32_t start_s, yt_hdr_t *hdr, volatile bool *stop)
{
    char path[128];
    snprintf(path, sizeof(path), "%s%ct=%u", spath, strchr(spath, '?') ? '&' : '?', (unsigned)start_s);
    const char *id = spath;
    int clen;
    int fd = http_open(path, HTTP_TIMEOUT_MS, &clen, stop);   // may tinh can vai giay lay link + mo ffmpeg
    if (fd < 0) {
        return fd;
    }
    uint8_t b[YT_HDR_LEN];
    int rr = yt_read_full(fd, b, sizeof(b), HTTP_TIMEOUT_MS, stop);
    if (rr || yt_parse_hdr(b, sizeof(b), hdr) < 0) {
        close(fd);
        return rr == -2 ? -12 : -11;
    }
    struct timeval tv = {.tv_sec = 0, .tv_usec = 200000};   // doc tung lat de dung som duoc
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    int rcv = 32 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof(rcv));
    ESP_LOGI(TAG, "play %s from %us: %ux%u %u fps, %u Hz %u ch, %u s", id, (unsigned)start_s, hdr->w, hdr->h,
             hdr->fps, (unsigned)hdr->rate, hdr->ch, (unsigned)(hdr->dur_ms / 1000));
    return fd;
}

// ---------------------------------------------------------------- JPEG

// Mot bo giai ma dung chung (moi bo ~8.7 KB RAM noi, khong chuyen duoc sang PSRAM), khoa mutex;
// moi slot co bo dem trung gian rieng (PSRAM) khi dst khong canh 16 byte. Tat ca (ke ca memcpy ra
// dst) lam duoi s_jmtx, nen yt_jpeg_drop() giai phong duoc bat cu luc nao.
static jpeg_dec_handle_t s_jdec;
static SemaphoreHandle_t s_jmtx;
static uint8_t *s_scratch[2];
static size_t s_scratch_sz[2];
static int s_jusers;   // yt_jpeg_hold - yt_jpeg_drop (duoi s_jmtx)

static void jlock(void)
{
    if (!s_jmtx) {
        static StaticSemaphore_t buf;
        static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
        portENTER_CRITICAL(&mux);
        if (!s_jmtx) {
            s_jmtx = xSemaphoreCreateMutexStatic(&buf);
        }
        portEXIT_CRITICAL(&mux);
    }
    xSemaphoreTake(s_jmtx, portMAX_DELAY);
}

void yt_jpeg_hold(void)
{
    jlock();
    s_jusers++;
    xSemaphoreGive(s_jmtx);
}

void yt_jpeg_drop(void)
{
    jlock();
    if (s_jusers > 0 && --s_jusers == 0) {
        if (s_jdec) {
            jpeg_dec_close(s_jdec);
            s_jdec = NULL;
        }
        for (int i = 0; i < 2; i++) {
            jpeg_free_align(s_scratch[i]);
            s_scratch[i] = NULL;
            s_scratch_sz[i] = 0;
        }
        ESP_LOGI(TAG, "jpeg decoder released");
    }
    xSemaphoreGive(s_jmtx);
}

bool yt_jpeg_decode(int slot, const uint8_t *jpg, size_t len, uint16_t *dst, int w, int h)
{
    if (slot < 0 || slot > 1 || !jpg || len < 4) {
        return false;
    }
    size_t need = (size_t)w * (size_t)h * 2;
    bool aligned = ((uintptr_t)dst & 15) == 0;
    jlock();
    bool ok = false;
    if (!aligned && s_scratch_sz[slot] < need) {
        jpeg_free_align(s_scratch[slot]);
        s_scratch[slot] = jpeg_calloc_align(need, 16);
        s_scratch_sz[slot] = s_scratch[slot] ? need : 0;
        if (!s_scratch[slot]) {
            xSemaphoreGive(s_jmtx);
            return false;
        }
    }
    if (!s_jdec) {
        jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
        cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
        size_t f0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        if (jpeg_dec_open(&cfg, &s_jdec) != JPEG_ERR_OK) {
            s_jdec = NULL;
        } else {
            ESP_LOGI(TAG, "jpeg decoder open: internal %d B", (int)(f0 - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
        }
    }
    if (s_jdec) {
        jpeg_dec_io_t io = {.inbuf = (uint8_t *)jpg, .inbuf_len = (int)len};
        jpeg_dec_header_info_t info;
        if (jpeg_dec_parse_header(s_jdec, &io, &info) == JPEG_ERR_OK && info.width == w && info.height == h) {
            io.outbuf = aligned ? (uint8_t *)dst : s_scratch[slot];
            if (jpeg_dec_process(s_jdec, &io) == JPEG_ERR_OK) {
                ok = true;
            } else {
                jpeg_dec_close(s_jdec);   // trang thai loi: mo lai lan sau
                s_jdec = NULL;
            }
        }
    }
    if (ok && !aligned) {
        memcpy(dst, s_scratch[slot], need);   // van giu khoa: task khac cung slot (worker mo coi) khong ghi de
    }
    xSemaphoreGive(s_jmtx);
    return ok;
}
