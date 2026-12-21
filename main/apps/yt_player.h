// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Trinh phat YouTube toan man ngang (luong tu YouTubeServer). Goi trong task LVGL.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "sys/ytclient.h"

#ifdef __cplusplus
extern "C" {
#endif

// Mo trang phat (app_mgr_push_fullscreen), xoay ngang, phat list[idx]. Chep list (toi da 50 muc).
// Truoc/sau = muc ke ben trong list. Nut back goc tren trai / back gesture: ve trang truoc, xoay doc.
void yt_player_open(const yt_item_t *list, int n, int idx);

// Goi khi bat dau phat mot muc (de app ghi lich su "Da xem"). Goi trong task LVGL. NULL = bo.
typedef void (*yt_played_cb_t)(const yt_item_t *it);
void yt_player_set_played_cb(yt_played_cb_t cb);

#ifdef __cplusplus
}
#endif
