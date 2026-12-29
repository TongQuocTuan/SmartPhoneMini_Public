// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Bảng app lõi của DOT OS.
#pragma once

#include <stdbool.h>
#include "ui/app_mgr.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const app_desc_t app_clock;
extern const app_desc_t app_weather;
extern const app_desc_t app_assistant;
extern const app_desc_t app_settings;
extern const app_desc_t app_flashlight;

// 4 app lõi trên Dock & App Grid
extern const app_desc_t *const app_core[4];

// Đèn pin dùng chung (Control Center + Trang 2 Home): LED WS2812 + màn hình sáng.
bool torch_is_on(void);
void torch_set(bool on);

#ifdef __cplusplus
}
#endif
