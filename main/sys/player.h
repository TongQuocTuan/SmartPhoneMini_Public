// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Dich vu phat nhac nen (WAV, MP3): task rieng core 0, giu quyen audio "music".
// Moi ham doc trang thai an toan tu moi task (ban sao duoi mutex).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { PLAYER_STOPPED, PLAYER_PLAYING, PLAYER_PAUSED } player_state_t;

// Tao task "player" va dang ky listener the nho. Goi sau sdcard_init.
void player_init(void);

// Chep danh sach (PSRAM), nhan quyen audio "music", phat bai `start`. Khong chan: viec chinh lam trong task.
// Tra ESP_OK khi da nhan lenh (trang thai PLAYING ngay); loi phat hien sau trong player_last_error().
esp_err_t player_play_list(const char *const *paths, int n, int start);

void player_toggle(void);
void player_pause(void);    // Tam dung: tat ampli nhung van giu quyen audio (audio_tone se khong phat)
void player_resume(void);
void player_stop(void);     // Dung han: nha quyen audio
void player_next(void);
void player_prev(void);     // Da phat > 3 s: ve dau bai, nguoc lai bai truoc
void player_seek(uint32_t ms);
void player_set_shuffle(bool on);
void player_set_repeat(uint8_t mode);   // 0 off, 1 all, 2 one

player_state_t player_state(void);
uint32_t player_pos_ms(void);
uint32_t player_dur_ms(void);
void player_title(char *buf, size_t n);    // ID3 TIT2 neu co, khong thi ten file bo duoi
void player_artist(char *buf, size_t n);
bool player_shuffle(void);
uint8_t player_repeat(void);
// "Unsupported file", "SD card removed", ... ; chuoi rong neu khong loi. Xoa khi bat dau phat moi.
const char *player_last_error(void);

// Goi trong task LVGL (lv_async_call) khi doi bai/trang thai/loi. Toi da 4 listener.
typedef void (*player_listener_t)(void);
void player_add_listener(player_listener_t cb);
void player_remove_listener(player_listener_t cb);

// Co thay doi chua giao cho UI (listener async co the bi bo khi khoa LVGL ban): UI timer goi de bu. Xoa co.
bool player_take_dirty(void);

#ifdef __cplusplus
}
#endif
