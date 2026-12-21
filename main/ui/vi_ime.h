// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Bo go tieng Viet kieu Telex cho lv_keyboard: nut "VI"/"EN" o hang duoi ban phim chuyen che do.
//   s f r x j = sac huyen hoi nga nang, z = xoa dau, aa ee oo = a e o mu, aw ow uw (w) = a o u moc,
//   dd = d gach. Go lai phim dau/phim mu lan nua = bo dau va giu chu (vd "ass" -> "as").
// O mat khau (password mode) va o chi nhan mot so ky tu (accepted chars) thi khong bo dau.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// Thay ban phim chu cua `kb` bang ban co nut VI/EN va gan bo go. Goi sau lv_keyboard_create.
void vi_ime_attach(lv_obj_t *kb);
bool vi_ime_enabled(void);
void vi_ime_set_enabled(bool on);

// Loi Telex (khong dung LVGL, de test): `word` (UTF-8, mot tu) + phim `key` -> out.
// Tra ve false neu phim khong bien doi tu (khi do go binh thuong: word + key).
bool vi_telex(const char *word, char key, char *out, size_t n);

#ifdef __cplusplus
}
#endif
