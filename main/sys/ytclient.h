// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Client cho YouTubeServer tren may tinh (YouTubeServer/server.py): tim may tinh qua UDP,
// goi HTTP JSON / anh thu nho, mo luong phat, giai ma JPEG nhanh (esp_new_jpeg).
// Moi ham CHAN (mang): goi tu task rieng, KHONG goi tu task LVGL.
// Task goi duoc co stack PSRAM (khong dung flash/NVS).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YT_HTTP_PORT 8765
#define YT_UDP_PORT  8766

typedef struct {
    char id[16];
    char title[160];     // UTF-8, chi ky tu font_vi ve duoc (server da loc)
    char channel[64];
    uint32_t dur_s;
} yt_item_t;

// Tim may tinh (broadcast "YTSRV?" toi UDP 8766, cho "YTSRV <port>"). Nho ket qua: lan sau tra ngay
// (yt_forget_server() de tim lai sau loi). host: "192.168.1.100". true neu thay.
bool yt_discover(char *host, size_t n, uint32_t timeout_ms);
void yt_forget_server(void);
// IP may tinh nhap tay (khi dien thoai va may tinh khac mang con, broadcast khong toi): yt_discover thu
// broadcast truoc, roi hoi thang IP nay (UDP unicast). "" = bo. Khong chan, khong luu (app tu luu the nho).
void yt_set_manual_host(const char *host);
const char *yt_manual_host(void);

// GET http://<server>/<path> (path bat dau bang '/', da URL-encode). *buf PSRAM, ket thuc them '\0'
// (khong tinh trong *len), nguoi goi free(). 0 = OK (HTTP 200); <0 = loi (khong co may tinh, mang...).
int yt_get(const char *path, uint8_t **buf, size_t *len);

// Danh sach: tab "home" | "music" | "news", hoac tim kiem (query UTF-8 chua encode).
// Ghi toi da max muc vao out, tra so muc (>= 0) hoac <0 neu loi.
int yt_feed(const char *tab, yt_item_t *out, int max);
int yt_search(const char *query, yt_item_t *out, int max);


// Anh thu nho 128x72 -> RGB565 (dst 128*72*2 byte). true neu OK.
#define YT_THUMB_W 128
#define YT_THUMB_H 72
bool yt_thumb(const char *id, uint16_t *dst);

// ---- Luong phat: "YTS1" + header, roi ban ghi (type 'V' JPEG | 'A' PCM s16le | 'E' het) + u32 len + data
typedef struct {
    uint16_t w, h, fps;
    uint32_t rate;
    uint8_t ch;
    uint32_t dur_ms, start_ms;
} yt_hdr_t;

#define YT_HDR_LEN 23
#define YT_REC_LEN 5
int yt_parse_hdr(const uint8_t *b, size_t n, yt_hdr_t *h);                  // 23, hoac -1 (sai/thieu)
int yt_parse_rec(const uint8_t *b, size_t n, uint8_t *type, uint32_t *len);  // 5, 0 = can them byte, -1 = sai loai

// Mo socket GET /play/<id>?t=<start_s>, doc qua HTTP header va YTS1 header. Tra fd (>= 0) hoac <0.
// Sau do doc ban ghi bang yt_read_full(). Dong bang close(fd).
// stop != NULL: connect (timeout 3 s) va moi lan doc header deu xem *stop moi ~100 ms -> tra -12.
int yt_play_open(const char *id, uint32_t start_s, yt_hdr_t *hdr, volatile bool *stop);
// Nhu yt_play_open voi duong dan bat ky ("/play/<id>", "/tt/play/<id>"); them "?t=<start_s>".
int yt_stream_open(const char *path, uint32_t start_s, yt_hdr_t *hdr, volatile bool *stop);
// Doc dung n byte (cho toi timeout_ms moi lan recv). 0 = OK, <0 = loi/het/timeout. *stop != 0 -> dung som.
int yt_read_full(int fd, void *buf, size_t n, uint32_t timeout_ms, volatile bool *stop);

// Giai ma JPEG (baseline, yuv420) sang RGB565 little endian cho canvas LVGL. dst w*h*2 byte.
// An toan goi tu 1 task tai mot thoi diem cho moi `slot` (0 = player, 1 = anh thu nho).
bool yt_jpeg_decode(int slot, const uint8_t *jpg, size_t len, uint16_t *dst, int w, int h);
// Moi noi giai ma (task anh thu nho, phien phat) hold() khi bat dau, drop() khi thoat. drop() cuoi cung
// dong bo giai ma (~8.7 KB RAM noi) va bo dem trung gian: thoat app YouTube tra RAM ve muc nghi.
void yt_jpeg_hold(void);
void yt_jpeg_drop(void);

#ifdef __cplusplus
}
#endif
