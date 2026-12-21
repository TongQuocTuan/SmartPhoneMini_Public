// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Kho ghi chu: tren the /sdcard/PhoneData/notes/n<slot>.txt, du phong NVS "notes"/n<slot> (cu).
// Xem sys/sdstore.h. Moi ham dung khoa sdstore_lock; NVS chi ghi tu task stack RAM noi (LVGL / main / sdstore).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NOTES_MAX  10
#define NOTE_BYTES 512             // gom '\0' -> toi da 511 byte

// Bit slot co ghi chu: the (neu co the) + noi bo; trung slot chi tinh 1 lan.
uint16_t notes_store_list(void);
// Uu tien ban tren the. false neu khong co (buf = "").
bool notes_store_load(int slot, char *buf, size_t cap);
// Co the -> ghi the (nguyen tu) roi xoa ban NVS; khong -> NVS. *on_card (co the NULL) = noi da luu.
bool notes_store_save(int slot, const char *text, bool *on_card);
bool notes_store_delete(int slot);
// Slot trong nho nhat (tinh ca slot tren the da biet khi the vang mat), -1 neu het. busy = slot dang dung o RAM.
int notes_store_free_slot(uint16_t busy);
// Chuyen ghi chu noi bo len the (task sdstore). Tra so da chuyen; *left = con o noi bo, *found = co luc dau.
int notes_store_migrate(int *left, int *found);

#ifdef __cplusplus
}
#endif
