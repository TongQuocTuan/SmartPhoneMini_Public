// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Dich vu am thanh: ES8311 (I2C, bus chung board_i2c_bus()) + I2S std TX + ampli loa (IO1, muc thap = bat).
// Mot nguon phat mot luc: dung audio_acquire/audio_release de nhuong quyen giua Music/Video/bao thuc.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Khong thay codec -> log W, tra loi; cac ham con lai tra ESP_ERR_INVALID_STATE.
esp_err_t audio_init(void);
bool      audio_ready(void);

// open/write/close chi co tac dung khi `owner` la chu hien tai (da audio_acquire); neu khong: INVALID_STATE / bo qua.
// Mo duong phat (16 bit, rate Hz, 1 hoac 2 kenh), bat ampli. Cung tham so: chi bat ampli; doi tham so: tat ampli, mo lai.
esp_err_t audio_open(const char *owner, uint32_t rate, uint8_t channels);
// Ghi PCM 16 bit xen ke; chan toi khi I2S nhan het. timeout_ms bi BO QUA (esp_codec_dev dat co dinh 1 s moi lan ghi).
esp_err_t audio_write(const char *owner, const int16_t *pcm, size_t bytes, uint32_t timeout_ms);
// Ghi lang de xa DMA, tat ampli, dong codec. Chu da bi nhuong quyen goi se khong lam gi.
void      audio_close(const char *owner);

// Che do song cong (mic + loa, app Tro ly): dung lai I2S0 TX+RX (DIN) + ES8311 DAC+ADC o `rate` Hz, mono,
// bat ampli. audio_write van dung. audio_close / bi nhuong quyen -> tu tra ve duong chi TX nhu luc boot.
esp_err_t audio_duplex_open(const char *owner, uint32_t rate);
// Doc PCM mono 16 bit tu mic (chan toi khi du `bytes`).
esp_err_t audio_duplex_read(const char *owner, int16_t *pcm, size_t bytes);

// 0..100 (0 = tat tieng); ap vao codec khi dang mo va moi lan mo. Khong tu luu (settings_set_volume lam viec do).
void      audio_set_volume(uint8_t pct);
uint8_t   audio_get_volume(void);

typedef void (*audio_preempt_cb_t)(void *ctx);
// Nhan quyen phat (tuan tu hoa; cb KHONG duoc goi audio_acquire hay audio_tone - ca hai giu cung khoa). Neu chu khac dang giu: goi cb cua chu cu roi cap cho chu moi; sau do audio_acquire tu dong dong luong (tat ampli) neu chu cu chua dong.
// HOP DONG cb: dong bo - phai dung writer cua minh, goi audio_release(chu cu) va chi tra ve khi se khong goi audio_* nua.
bool      audio_acquire(const char *owner, audio_preempt_cb_t cb, void *ctx);
void      audio_release(const char *owner);

// Song sin (mono 16 kHz) phat dong bo, dung cho am bao. vol_pct: am luong tam thoi trong luc phat.
void      audio_tone(uint32_t freq_hz, uint32_t ms, uint8_t vol_pct);
// "Voi" PCM cho visualizer: khi bat, moi audio_write chep ban mono (L+R)/2 vao vong PSRAM.
// Tat thi audio_write khong ton them gi. Doc tu task bat ky (khong khoa; xe mau khong quan trong voi hinh ve).
void      audio_tap_enable(bool on);
// Chep `n` (<= AUDIO_TAP_LEN) mau mono moi nhat vao out. Tra tong so mau da ghi tu khi bat (de biet co
// mau moi khong); *rate = tan so hien tai. Chua bat / khong cap duoc bo dem: tra 0, out = 0.
#define AUDIO_TAP_LEN 2048
uint32_t  audio_tap_read(int16_t *out, int n, uint32_t *rate);

#ifdef __cplusplus
}
#endif
