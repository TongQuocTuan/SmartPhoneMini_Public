// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Engine hieu ung nhac dung chung: phan tich PCM dang phat (audio_tap + FFT 1024) thanh 32 dai pho, bass,
// nhip, mau chu dao; goi cac listener moi khung (30 ms) va dieu khien LED RGB nhay theo nhip (Settings).
// Visualizer toan man (apps/music_viz), visualizer man khoa (ui/lockviz) va LED cung mot nhip, cung mau.
// Moi ham goi trong task LVGL.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSICFX_NB     32
#define MUSICFX_PCM_N  1024

typedef struct {
    float band[MUSICFX_NB];   // 0..1, len nhanh xuong cham
    float peak[MUSICFX_NB];   // dinh roi cham
    float bass;               // 0..1 (lam muot)
    float pulse;              // = 1 khi co nhip, giam dan
    float hue;                // chi so mau 0..255 (quay dan, nhay +22 moi nhip)
    float top_db;             // muc tham chieu tu canh
    bool beat;                // co nhip o khung nay
    bool live;                // dang co mau moi (dang phat)
    uint32_t beats;           // tong so nhip tu khi khoi dong
    const int16_t *pcm;       // MUSICFX_PCM_N mau mono moi nhat (0 khi khong phat)
} musicfx_t;

typedef void (*musicfx_cb_t)(const musicfx_t *fx);

// Tao lv_timer (500 ms khi rang, 30 ms khi can). Goi sau settings_init / player_init.
void musicfx_init(void);
// Dang ky / huy listener (toi da 4). Co listener: engine chay ca khi tam dung (de pho tat dan).
bool musicfx_add(musicfx_cb_t cb);
void musicfx_remove(musicfx_cb_t cb);
// Mau bao hoa (S 0.85, V 1) theo chi so 0..255 -> 0xRRGGBB
uint32_t musicfx_hue_rgb(float hue);

#ifdef __cplusplus
}
#endif
