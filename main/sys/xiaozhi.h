// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Client tro ly giong noi xiaozhi (may chu cong cong api.tenclass.net): OTA/kich hoat, WebSocket,
// Opus len/xuong, MCP. Khong dung LVGL; callback duoc goi tu task cua engine (khong phai task LVGL).
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    XZ_ST_IDLE,
    XZ_ST_CONNECTING,
    XZ_ST_ACTIVATION,
    XZ_ST_LISTENING,
    XZ_ST_THINKING,
    XZ_ST_SPEAKING,
    XZ_ST_ERROR,
} xz_state_t;

typedef struct {
    void (*state)(xz_state_t s);
    void (*activation)(const char *code, const char *msg);
    void (*stt)(const char *text);        // nguoi dung vua noi
    void (*tts)(const char *text);        // cau tra loi (tts sentence_start)
    void (*emotion)(const char *emotion); // llm emotion
    void (*status)(const char *text);     // dong trang thai / loi
} xz_cbs_t;

// Goi trong ngu canh LVGL (doc/ghi NVS lay Client-Id). Bat dau phien: task mang + task am thanh.
esp_err_t xz_start(const xz_cbs_t *cbs);
// Khong chan: dat co dung; cac task tu giai phong (am thanh nha trong ~100 ms, mang trong <= ~10 s).
void xz_stop(void);
// Nut noi: down = bat dau nghe (dang noi -> abort truoc), up = gui listen stop.
void xz_ptt(bool down);
// Con task nao cua phien truoc chua thoat (dev: do RAM sau khi thoat).
bool xz_busy(void);

// Trang thai hien tai (XZ_ST_IDLE khi khong co phien).
xz_state_t xz_get_state(void);


#ifdef __cplusplus
}
#endif
