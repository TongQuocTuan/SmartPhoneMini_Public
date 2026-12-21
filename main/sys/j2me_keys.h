// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Hang doi phim J2ME (nhan/nha + ma phim J2ME chuan). Nguon phim: ban phim ao (app_j2me),
// sau nay ban phim cung - cung goi j2me_key_press/j2me_key_release. Port nano_j2me chi doc
// hang doi qua j2me_keys_pop(). An toan giua cac task (spinlock), khong goi LVGL.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Ma phim J2ME (Canvas.KEY_NUM0..9 = '0'..'9', KEY_STAR = '*', KEY_POUND = '#';
// phim dieu huong/phim mem theo quy uoc Nokia: am).
enum {
    J2ME_KEY_NUM0  = '0',
    J2ME_KEY_NUM9  = '9',
    J2ME_KEY_STAR  = '*',
    J2ME_KEY_POUND = '#',
    J2ME_KEY_UP    = -1,
    J2ME_KEY_DOWN  = -2,
    J2ME_KEY_LEFT  = -3,
    J2ME_KEY_RIGHT = -4,
    J2ME_KEY_FIRE  = -5,
    J2ME_KEY_LSK   = -6,
    J2ME_KEY_RSK   = -7,
};

#define J2ME_KEYQ_LEN 32   // so su kien toi da cho trong hang doi

typedef enum {
    J2ME_EV_KEY = 0,      // code + pressed
    J2ME_EV_PTR_DOWN,     // x, y: toa do man hinh game
    J2ME_EV_PTR_MOVE,
    J2ME_EV_PTR_UP,
} j2me_ev_kind_t;

typedef struct {
    int16_t code;   // J2ME_KEY_* (J2ME_EV_KEY)
    bool pressed;   // true = nhan, false = nha (J2ME_EV_KEY)
    uint8_t kind;   // j2me_ev_kind_t
    int16_t x, y;   // con tro (J2ME_EV_PTR_*)
} j2me_key_event_t;

bool j2me_key_valid(int code);
// Xoa hang doi va trang thai giu phim (goi khi mo game).
void j2me_keys_reset(void);
// Nhan: bo qua (tra true, khong them su kien) neu phim dang giu; hang doi day -> false, phim
// khong duoc coi la dang giu. Ma khong hop le -> false.
bool j2me_key_press(int code);
// Nha: bo qua neu phim khong dang giu. Hang doi day -> van tra true: su kien nha duoc giu
// rieng va j2me_keys_pop() tra ve sau khi het hang doi (khong de phim bi ket).
bool j2me_key_release(int code);
// Nha moi phim dang giu va nha con tro (vd. roi trang game).
void j2me_keys_release_all(void);

// Con tro (cham vao vung game), toa do man hinh game. Cung hang doi voi phim (giu thu tu).
// down khi dang giu -> coi nhu move. move khi khong giu -> bo qua; move lien tiep gop lai
// (chi giu toa do moi nhat). up khi hang doi day van khong mat (tra ve sau cung).
// down khi day -> false (khong coi la dang giu).
bool j2me_ptr_down(int x, int y);
void j2me_ptr_move(int x, int y);
void j2me_ptr_up(int x, int y);
bool j2me_ptr_is_down(void);
bool j2me_key_is_down(int code);
// Lay su kien cu nhat; false khi khong con gi.
bool j2me_keys_pop(j2me_key_event_t *ev);
int j2me_keys_pending(void);   // so su kien con cho (gom ca nha bi tran)

#ifdef __cplusplus
}
#endif
