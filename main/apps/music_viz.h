// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Visualizer toan man cho Music: qua cau phat sang dap theo bass, 64 tia pho xoay quanh, song xung kich
// va hat bay ra moi nhip, song am o day. Lay mau qua audio_tap (sys/audio). Goi trong task LVGL.
//
// Cham = Play/Pause, vuot trai = bai sau, vuot phai (khong tu mep) = bai truoc, vuot mep trai / BOOT = thoat.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Day trang toan man len app dang mo (Music). Khong du PSRAM -> bao loi, khong mo.
void music_viz_open(void);
bool music_viz_is_open(void);

// --- Phan thuan ---
#define MUSIC_VIZ_FFT_N  1024
// FFT phuc tai cho, N luy thua 2 <= MUSIC_VIZ_FFT_N. cs = bang cos/sin N/2 diem (music_viz_twiddle).
void music_viz_fft(float *re, float *im, int n, const float *cosv, const float *sinv);
void music_viz_twiddle(float *cosv, float *sinv, int n);

#ifdef __cplusplus
}
#endif
