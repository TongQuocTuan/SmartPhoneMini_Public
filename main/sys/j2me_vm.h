// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// May ao J2ME (nano_j2me) chay trong task FreeRTOS rieng (core 0, uu tien thap hon LVGL),
// stack + heap Java + framebuffer trong PSRAM. Port nj_port nam trong j2me_vm.c.
// - start/stop/busy/done/end_info/frame/detach: goi trong ngu canh LVGL (stop: bat ky task).
// - Khung hinh: VM thu/phong game vao bo dem dich (giu ti le) va doi bo dem truoc/sau;
//   UI lay khung moi bang j2me_vm_frame() trong lv_timer.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// PSRAM luon chua lai cho he thong (LVGL, Wi-Fi/lwIP...) khi game J2ME chay: heap Java, cap phat
// cua VM va bo dem HTTP cua game deu khong duoc an vao phan nay.
#define J2ME_RESERVE (256u * 1024u)

typedef enum {
    J2ME_END_NONE = 0,   // chua ket thuc
    J2ME_END_USER,       // dung theo yeu cau (Exit, BOOT, bao thuc, rut the)
    J2ME_END_EXIT,       // MIDlet tu ket thuc (notifyDestroyed)
    J2ME_END_ERROR,      // loi: khong doc duoc jar, het bo nho, ngoai le Java...
} j2me_end_t;

// Mo game: doc jar tu the theo yeu cau (chi thu muc zip trong RAM), chay MIDlet.
// area_w x area_h: vung hien thi cho game khi co ban phim (game duoc thu/phong vua vung nay);
// game cam ung thi VM dung ca man 240x320 (hoac 320x240 neu game man ngang), xem j2me_vm_layout.
// ESP_ERR_INVALID_STATE: VM truoc van dang chay/giai phong; ESP_ERR_NO_MEM: khong tao duoc task.
esp_err_t j2me_vm_start(const char *jar_path, uint32_t game_id, int area_w, int area_h);
void j2me_vm_stop(void);          // yeu cau dung (khong cho); an toan goi nhieu lan
bool j2me_vm_busy(void);          // task VM con song (dang chay hoac dang giai phong)
bool j2me_vm_done(void);          // nj_run da tra ve: ket qua co san qua j2me_vm_end_info
j2me_end_t j2me_vm_end_info(char *msg, size_t cap);
// Khung moi tu lan goi truoc? px tro vao bo dem PSRAM hop le toi lan goi frame/detach ke tiep.
bool j2me_vm_frame(const uint16_t **px, int *w, int *h);
// Bo cuc VM chon (co sau khi doc jar, truoc khung dau): full = game cam ung -> toan man, an ban
// phim, chi con nut X; land = them man ngang (xoay man hinh 90 do). false neu chua biet.
bool j2me_vm_layout(bool *full, bool *land);
// Diem cham (dx, dy) trong khung dang hien (goc trai tren khung = 0,0) -> toa do man hinh game.
// false neu ngoai khung hoac chua co khung.
bool j2me_vm_map_point(int dx, int dy, int *gx, int *gy);
// Doi bo cuc khi dang choi (nut ban phim): full = toan man, an ban phim (land: man ngang ->
// xoay); false = vung game tren ban phim. Nho lua chon cho game nay (PhoneData/j2me/<id>.lay,
// Cleaner khong xoa). Goi trong LVGL. Sang toan man co the cap lai bo dem khung (khung dang hien
// khong con hop le: UI an canvas toi khung ke tiep). false neu khong doi duoc (chua chay / het
// bo nho); da o bo cuc do thi true.
bool j2me_vm_set_full(bool full, bool *land);
// UI khong dung bo dem khung nua (trang game bi xoa); bo dem duoc giai phong khi ca VM da xong.
void j2me_vm_detach(void);

// ---- Ham thuan ----
// Thu/phong giu ti le (src_w x src_h) vao o (box_w x box_h), lam tron xuong, toi thieu 1.
void j2me_fit(int src_w, int src_h, int box_w, int box_h, int *out_w, int *out_h);
// "176,208" / "176x208" / " 240 X 320" -> true neu 64..480 moi chieu.
bool j2me_parse_size(const char *s, int *w, int *h);
// Diem (dx, dy) tren khung dich dst_w x dst_h -> diem cua vung nguon (vx, vy, vw, vh) theo cung
// phep thu/phong nearest cua display_present (tam diem anh). false neu ngoai khung dich.
bool j2me_map_point(int dx, int dy, int dst_w, int dst_h, int vx, int vy, int vw, int vh,
                    int *gx, int *gy);
// Tu do kich thuoc: hop bao (x0,y0)-(x1,y1) (x1,y1 khong tinh) cua moi diem anh game da ve tren
// man cw x ch. true + (vw, vh) khi hop bam goc tren-trai va khop mot man hinh dien thoai chuan
// nho hon (bang cua nano_j2me, sai so 1/16) -> chi hien vung (0, 0, vw, vh).
bool j2me_detect_crop(int x0, int y0, int x1, int y1, int cw, int ch, int *vw, int *vh);
// Ma phim J2ME (j2me_keys.h) -> nj_key cua nano_j2me; 0 (NJ_KEY_NONE) neu khong co.
int j2me_key_to_nj(int code);
// Kich thuoc heap Java tu PSRAM trong (byte): chua reserve + jar + du phong cho VM;
// tran 4 MB, boi so 16; 0 neu duoi 768 KB (khong du chay).
size_t j2me_heap_budget(size_t psram_free, size_t largest_block, size_t jar_size);
// File .class: do dai bytecode cua pointerPressed(II)V ma lop nay dinh nghia; 0 neu abstract/native,
// -1 neu lop khong dinh nghia (hoac file hong). Than <= J2ME_PTR_STUB_MAX byte = stub (rong, goi super).
#define J2ME_PTR_STUB_MAX 7
int j2me_class_pointer_body(const uint8_t *cls, size_t n);

// ---- Nhap chu goc (TextBox / TextField cua game) -> ban phim ao LVGL
#define J2ME_IME_TEXT 256
typedef struct {
    bool active;           // game dang co o nhap duoc focus
    bool multiline;        // TextBox (nhieu dong) / TextField (mot dong)
    uint32_t constraints;  // co MIDP: & 0xFFFF = ANY 0, EMAIL 1, NUMERIC 2, PHONE 3, URL 4, DECIMAL 5;
                           // 0x10000 = PASSWORD
    uint32_t session;      // doi khi doi o nhap
    uint32_t sequence;     // lan sua cuoi VM da nhan
    int max_len;           // ky tu UTF-16
    char text[J2ME_IME_TEXT * 3];   // UTF-8
} j2me_ime_t;
// Ban sao trang thai o nhap; tra ve so the he (tang moi lan doi). An toan moi task.
uint32_t j2me_vm_ime_get(j2me_ime_t *out);
// Thay toan bo noi dung o nhap (UTF-8) trong phien `session`; tra ve sequence da dung.
uint32_t j2me_vm_ime_submit(uint32_t session, const char *utf8);
// Ham thuan (test): UTF-8 <-> UTF-16, cat theo cap. Tra ve so don vi / byte.
int j2me_utf8_to_utf16(const char *s, uint16_t *out, int cap);
int j2me_utf16_to_utf8(const uint16_t *s, int n, char *out, int cap);

#ifdef __cplusplus
}
#endif
