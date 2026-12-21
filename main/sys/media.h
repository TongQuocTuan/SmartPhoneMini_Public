// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Dinh dang media thuan (khong I/O, khong LVGL): WAV, ID3v2, playlist.
// Moi do dai doc tu du lieu (file khong tin cay) deu bi chan theo kich thuoc buffer.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MEDIA_UNKNOWN, MEDIA_WAV, MEDIA_MP3, MEDIA_AVI } media_kind_t;

// Theo duoi file, khong phan biet hoa thuong: .wav .mp3 .avi
media_kind_t media_kind_of(const char *name);

typedef struct {
    uint32_t rate;
    uint8_t channels;
    uint8_t bits;
    uint32_t data_off;   // vi tri byte du lieu dau tien (tinh tu dau buffer/file)
    uint32_t data_len;   // do dai khai bao trong header (co the lon hon buffer)
} wav_info_t;

// buf chi can chua toi het header chunk `data` (8 byte), khong can chua du lieu.
// RIFF/WAVE, fmt PCM (1) 16 bit 1-2 kenh 8000..48000 Hz; bo qua chunk la toi `data`.
// ESP_ERR_NOT_SUPPORTED: dinh dang khac; ESP_ERR_INVALID_RESPONSE: hong/cat cut.
esp_err_t wav_parse(const uint8_t *buf, size_t len, wav_info_t *out);

typedef struct {
    char title[64];
    char artist[48];
    uint32_t tag_len;   // kich thuoc tag v2 (ca header 10 byte) de bo qua khi giai ma; 0 neu khong co
} id3_info_t;

// ID3v2.3/2.4: TIT2/TPE1. Ma hoa 0 (Latin-1; byte >= 0x80 thanh '?'), 3 (UTF-8),
// 1/2 (UTF-16, chi giu ky tu ASCII). Khong co/hong -> chuoi rong.
void id3_parse(const uint8_t *buf, size_t len, id3_info_t *out);

typedef struct {
    int n;
    int cur;             // chi so bai hien tai (0..n-1), -1 neu n == 0
    bool shuffle;
    uint8_t repeat;      // 0 off, 1 all, 2 one
    uint16_t *order;     // thu tu phat (vi tri -> chi so bai), PSRAM
    uint32_t seed;       // xorshift cho tron; dat truoc pl_set_shuffle neu muon khac
} playlist_t;

void pl_init(playlist_t *p, int n, int start);
// Tra chi so bai ke tiep (cap nhat p->cur), -1 khi het va repeat off (cur giu nguyen).
// repeat one + user=false giu bai; user=true luon sang bai ke (quay vong neu repeat != off).
int pl_next(playlist_t *p, bool user);
// Bai truoc; o dau danh sach: repeat all -> bai cuoi, nguoc lai giu bai dau.
int pl_prev(playlist_t *p);
// Bat: tron toan bo, bai hien tai dua ve vi tri 0 (phan con lai phat tiep). Tat: thu tu 0..n-1.
void pl_set_shuffle(playlist_t *p, bool on);
void pl_free(playlist_t *p);

// ---- AVI (MJPEG + PCM/MP3), chi doc cau truc ----
typedef struct {
    uint16_t w, h;
    uint32_t us_per_frame;
    uint32_t frames;
    uint16_t a_fmt;        // 0 khong co, 1 PCM, 0x55 MP3
    uint32_t a_rate;
    uint8_t a_ch;
    uint8_t a_bits;
    uint32_t movi_off;     // vi tri chunk dau tien trong LIST movi (sau tag 'movi')
    uint32_t movi_len;     // do dai khai bao cua noi dung movi (co the vuot buffer)
    uint32_t idx_off;      // vi tri du lieu idx1, 0 neu header idx1 khong nam trong buf
    uint32_t idx_len;      // do dai khai bao cua idx1 (nguoi goi tu chan theo kich thuoc file)
} avi_info_t;

// Kich thuoc buffer header toi thieu nen doc: hdrl cua ffmpeg (co indx) ~10-12 KB. Goi voi
// min(kich thuoc file, AVI_HDR_BUF_MIN) hoac hon.
#define AVI_HDR_BUF_MIN (32 * 1024)

// buf chi can chua toi het header LIST movi. frames/movi_len/idx_len la gia tri khai bao: nguoi goi
// tu chan theo kich thuoc file. a_fmt == 0: khong co audio hoac codec khong ho tro (vd AAC) -> chi video.
// ESP_ERR_NOT_SUPPORTED: khong phai AVI MJPEG <= 320x240 (hoac audio PCM/MP3 sai thong so);
// ESP_ERR_INVALID_SIZE: hop le toi het buf nhung chua toi movi - doc them byte roi goi lai;
// ESP_ERR_INVALID_RESPONSE: hong/do dai vo ly.
esp_err_t avi_parse_header(const uint8_t *buf, size_t len, avi_info_t *out);

typedef struct {
    uint8_t kind;          // 'v' hoac 'a'
    uint32_t off;          // vi tri du lieu chunk (tinh tu dau buf)
    uint32_t len;
} avi_chunk_t;

// *pos bat dau = avi_info_t.movi_off, duoc cap nhat sau moi chunk. Bo qua JUNK, chunk la, LIST rec ,
// byte dem; di vao LIST movi / RIFF AVIX (OpenDML > 1 GB), bo qua idx1 giua chung. Tra 1 co chunk
// (co the len == 0: nguoi goi bo qua), 0 het buf, -1 hong hoac chunk vuot cua so buf.
int avi_next_chunk(const uint8_t *buf, size_t len, size_t *pos, avi_chunk_t *out);

#ifdef __cplusplus
}
#endif
