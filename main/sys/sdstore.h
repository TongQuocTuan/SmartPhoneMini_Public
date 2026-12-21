// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Noi luu noi dung nguoi dung tao ra (ghi chu, ban ve, game J2ME da cai): uu tien the SD
// (/sdcard/PhoneData/...), khong co the / the khong ghi duoc thi luu noi bo (NVS, /data) nhu cu.
// Muc noi bo "cho" duoc tu dong chuyen len the (luc boot va moi lan cam the) bang mot task nen
// stack RAM NOI: chep -> doc lai so sanh -> moi xoa ban noi bo. Luc nao cung con it nhat 1 ban day du.
//
// Bo cuc tren the:
//   /sdcard/PhoneData/notes/n<slot>.txt        ghi chu (UTF-8, <= 511 byte), slot 0..9
//   /sdcard/PhoneData/sketch/sk<id>.bin         ban ve RGB565 240x208, id 0..7
//   /sdcard/PhoneData/j2me/installed.json       danh sach game da cai (tren the)
//   /sdcard/PhoneData/j2me/<id8>.ico            icon 56x56 RGB565
//   /sdcard/PhoneData/j2me/<ten>.jar            jar chuyen tu /data len
//   /sdcard/PhoneData/j2me/<id8>.lay            bo cuc nguoi dung tu chon (Cleaner khong xoa)
// Ghi file tren the: <f>.tmp -> doc lai so sanh -> (f -> f.bak) -> (tmp -> f) -> xoa bak.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "sys/sdcard.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SDSTORE_ROOT SDCARD_ROOT "/PhoneData"

typedef enum { SDS_NOTES, SDS_SKETCH, SDS_J2ME } sdstore_kind_t;

// Thu muc tren the cua loai k.
const char *sdstore_dir(sdstore_kind_t k);

// sdcard_io_begin + tao thu muc PhoneData (moi lan mount). false = khong co the / khong ghi duoc
// (khi do KHONG giu khoa). true -> phai goi sdstore_end().
bool sdstore_begin(void);
void sdstore_end(void);

// --- Cac ham duoi day: duong dan tren the -> goi trong sdstore_begin..end ---

// Ghi nguyen tu (tmp + doc lai so sanh + doi ten). ESP_OK chi khi file dich dung noi dung.
esp_err_t sdstore_write(const char *path, const void *data, size_t len);
// Chep src (the hoac /data) -> dst tren the, nguyen tu, so sanh tung byte voi src truoc khi doi ten.
esp_err_t sdstore_copy(const char *src, const char *dst);
// Phuc hoi sau mat dien (tmp/bak sot lai). true neu file path ton tai sau do.
bool sdstore_recover(const char *path);
// Xoa file + tmp/bak sot lai cua no.
void sdstore_remove(const char *path);
// Hai file giong het nhau (kich thuoc + noi dung)?
bool sdstore_same(const char *a, const char *b);
// Kich thuoc file, -1 neu khong co.
long sdstore_size(const char *path);
// Liet ke dir 1 lan: bit i = co "<pre><i><ext>" (tmp/bak sot lai duoc phuc hoi truoc). i < max <= 32.
uint32_t sdstore_scan(const char *dir, const char *pre, const char *ext, int max);

// Khoa (de quy) cho moi thao tac luu/xoa/chuyen ghi chu va ban ve: tranh chuyen ghi de ban vua sua.
void sdstore_lock(void);
void sdstore_unlock(void);

// Ham goi trong ngu canh LVGL sau moi lan chuyen va khi cam/rut the (app lam moi danh sach). Toi da 4.
void sdstore_add_watcher(void (*cb)(void));
void sdstore_remove_watcher(void (*cb)(void));

// --- Chuyen du lieu noi bo len the ---

typedef struct {
    int notes, sketches, games, lays;           // da chuyen lan nay
    int notes_left, sketches_left, games_left;  // con o noi bo sau lan nay
    int notes_found, sketches_found, games_found;   // muc noi bo luc bat dau (game: chi dem khi co the)
    int notes_listed, sketches_listed, games_listed; // tong muc app thay sau lan nay (the + noi bo)
    bool card;                                  // co the luc chay
} sdstore_stats_t;

// Goi 1 lan sau sdcard_init + j2me_reg_load: dang ky listener the, chay chuyen luc boot.
void sdstore_init(void);
// Yeu cau chay chuyen (nen, task RAM noi). Dang chay thi chay lai 1 lan khi xong.
void sdstore_kick(void);
// Nhu sdstore_kick (yeu cau tu app).
void sdstore_request(void);
bool sdstore_busy(void);
void sdstore_last_stats(sdstore_stats_t *out);

#ifdef __cplusplus
}
#endif
