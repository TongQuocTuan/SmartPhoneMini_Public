// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Tu danh thuc "Hi ESP" / "Alexa" / "Jarvis" (ESP-SR WakeNet9, 3 model nhung trong anh app, moi model mot
// bo nhan dang, cung nhan mot khoi mau). Chi dung khi app Tro ly mo.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ww ww_t;

// Nap model + tao cac bo nhan dang (PSRAM). NULL neu khong tao duoc bo nao.
ww_t *ww_open(void);
// So mau 16 kHz mono moi lan ww_detect.
int ww_chunk(const ww_t *w);
// Ten cac tu dang bat, vd "Hi ESP, Alexa, Jarvis" (de hien/ghi log).
const char *ww_words(const ww_t *w);
// Ten tu vua nghe thay (gui len may chu trong listen detect), NULL neu khong co.
const char *ww_detect(ww_t *w, int16_t *samples);
// Nguong chat hon (dang phat tieng tra loi, khong co AEC) / binh thuong.
void ww_set_strict(ww_t *w, bool strict);
// "Xoa" trang thai: bo qua ket qua ~1.5 s (mau van chay qua mang). Khong dung clean() cua wn9 (crash).
void ww_reset(ww_t *w);
// Giai phong bo nhan dang + danh sach model.
void ww_close(ww_t *w);
// (chan doan) do loi WakeNet tinh can de dua tieng gan day len -10 dBFS.
float ww_gain_db(ww_t *w);
// Cau tra loi co chua mot trong cac tu danh thuc (de bo qua phat hien khi loa noi ten do).
bool ww_mentions(const char *text);

#ifdef __cplusplus
}
#endif
