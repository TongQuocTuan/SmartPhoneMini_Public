// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Giao dien app "Tro ly" (tro ly giong noi xiaozhi): qua cau sang (kiem nut giu de noi), khung chat,
// ma kich hoat, dong trang thai.
// - aui_create / aui_destroy: goi trong ngu canh LVGL (task LVGL hoac dang giu lvgl_port_lock).
// - Moi ham aui_set_* / aui_add_*: goi duoc tu bat ky task FreeRTOS nao (tu lay lvgl_port_lock,
//   khoa de quy nen goi tu task LVGL cung duoc); khong lam gi neu UI chua tao / da huy.
// - Callback (aui_cb_t) chay tren task LVGL.
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { AUI_IDLE, AUI_CONNECTING, AUI_ACTIVATION, AUI_LISTENING, AUI_THINKING, AUI_SPEAKING, AUI_ERROR } aui_state_t;
typedef struct { void (*on_ptt_down)(void); void (*on_ptt_up)(void); void (*on_close)(void); } aui_cb_t;

// parent: vung noi dung cua app (app_mgr, 240x256, da co thanh tieu de -> them nut X goc phai)
// hoac mot vung toan man (cao >= 300 px -> tu ve thanh tieu de "Tro ly" + nut X).
lv_obj_t *aui_create(lv_obj_t *parent, const aui_cb_t *cb);
void aui_destroy(void);
void aui_set_state(aui_state_t s);
// Ma 6 so + huong dan co dinh (msg cua server thuong la tieng Trung, font khong co -> khong hien).
void aui_set_activation_code(const char *code, const char *msg);
void aui_set_user_text(const char *t);     // bong chat nguoi dung (thay bong cuoi neu cung luot noi)
void aui_add_bot_text(const char *t);      // them bong chat cua tro ly
void aui_set_emotion(const char *emotion); // ten cam xuc xiaozhi ("happy", "sad", ...)
void aui_set_status(const char *t);

#ifdef __cplusplus
}
#endif
