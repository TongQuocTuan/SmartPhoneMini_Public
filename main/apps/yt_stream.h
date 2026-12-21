// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Loi phat luong YTS1 (sys/ytclient) dung chung: phien (ys_t) = task doc mang + giai ma JPEG + tieng.
// Goi cac ham ys_* tu task LVGL (tru ys_ref/ys_unref, an toan o moi task).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "sys/ytclient.h"

#ifdef __cplusplus
extern "C" {
#endif

#define YS_NSLOT 4

typedef struct ys {
    char id[64];                  // duong dan luong: "/play/<id>" | "/tt/play/<id>"
    uint16_t fb_w, fb_h;          // kich thuoc bo dem khung toi da
    uint32_t req_s;
    uint32_t refs;                // atomic: LVGL + moi task
    SemaphoreHandle_t mtx;        // fd, slot/ready/front/turn
    int fd;

    volatile bool hdr_ok;
    uint16_t w, h;
    uint32_t upf, rate, dur_ms, start_ms;
    uint8_t ch;

    uint16_t *fb[YS_NSLOT];
    volatile uint8_t slot_busy[YS_NSLOT];
    volatile int ready;           // slot cho LVGL lay (-1: khong)
    volatile int front;           // slot canvas dang dung (-1: chua)
    volatile uint32_t turn;       // so khung da xu ly (hien / bo)
    volatile uint32_t eof_seq;    // so khung khi het luong (UINT32_MAX: chua)
    volatile uint32_t queued;     // so khung da xep hang
    volatile int64_t last_q_t;    // thoi diem (us) cua khung xep hang sau cung

    RingbufHandle_t vq;
    StaticRingbuffer_t *vq_ctl;
    uint8_t *vq_mem;
    size_t vq_sz;
    StreamBufferHandle_t sb;
    StaticStreamBuffer_t *sb_ctl;   // tu cap phat: vStreamBufferDeleteWithCaps cua IDF 5.4 giai phong 2 lan
    uint8_t *sb_mem;

    volatile bool stop, a_stop, a_on;
    volatile bool paused, buffering, ended, rd_eof, err, pos_valid;
    volatile bool bad_video;      // may tinh tra loi nhung khong phat duoc video nay (khong phai mat mang)
    volatile uint32_t pos_ms;

    portMUX_TYPE clk_mux;
    int64_t clk_base, clk_pause, buf_t0;
    volatile int64_t a_base_us, a_frames;

    volatile uint32_t shown, dropped, starve, rebuf;
    int64_t t_dec;
    uint32_t n_dec;
} ys_t;

// Mot lan khi mo trang phat: mutex + nhan quyen loa cho chu `owner` (vd. "youtube"). Chuoi phai song lau.
bool ys_init(const char *owner);
// Khi dong trang phat: tra loa.
void ys_deinit(void);
// Cap phat phien (chua chay): path GET (khong ?t=), bo dem khung max_w x max_h. NULL neu het bo nho.
ys_t *ys_new(const char *path, uint32_t start_s, uint16_t max_w, uint16_t max_h);
// Tao task; phien nay nhan tieng. false: loi (van phai ys_detach).
bool ys_start(ys_t *v);
// Dung phien khong cho; task tu thoat, bo nho giai phong khi tham chieu cuoi nha ra.
void ys_detach(ys_t *v);
void ys_ref(ys_t *v);
void ys_unref(ys_t *v);
void ys_set_paused(ys_t *v, bool on);
// So phien chua giai phong.
uint32_t ys_live(void);
// LVGL: lay khung moi -> slot (v->fb[slot], v->w x v->h RGB565) hoac -1. same: canvas dang hien khung cua v
// (tra slot cu cho bo giai ma).
int ys_flip(ys_t *v, bool same);

#ifdef __cplusplus
}
#endif
