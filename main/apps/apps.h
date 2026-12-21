// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Bảng app. Thêm app = thêm file trong apps/ + 1 dòng vào apps.c.
#pragma once

#include "ui/app_mgr.h"
#include "sys/j2me_reg.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const app_desc_t app_settings, app_calc, app_clock;
extern const app_desc_t app_weather, app_notes, app_calendar, app_flashlight, app_system;
extern const app_desc_t app_reminders, app_sketch, app_converter, app_currency;
extern const app_desc_t app_2048, app_snake, app_tictactoe, app_games, app_files, app_music;
extern const app_desc_t app_photos;
extern const app_desc_t app_youtube;
extern const app_desc_t app_assistant;
extern const app_desc_t app_cleaner;
extern const app_desc_t *const app_dock[3];    // {&app_settings, &app_clock, &app_calc}
extern const app_desc_t *const app_grid[];     // định nghĩa trong apps/apps.c
extern const int app_grid_count;

// app_desc_t động cho game J2ME đã cài (trang thông tin tạm; Đợt C thay create bằng bộ chạy game).
const app_desc_t *j2me_app_for(const j2me_game_t *g);

// Mo app Music va phat `path` (.wav/.mp3) cung cac file nhac cung thu muc (theo ten). Goi trong ngu canh LVGL.
void music_open_file(const char *path);

// Mo app Photos va xem thang anh `path` (.jpg/.jpeg/.png/.bmp). Goi trong ngu canh LVGL.
void photos_open_file(const char *path);

// Files: tra bo dem giu lai giua cac lan mo (trang, icon cai dat) khi app dang dong. Goi trong LVGL.
void files_trim(void);

// Đèn pin dùng chung (app Flashlight + Control Center): LED theo màu chọn + đèn nền 100 %.
bool torch_is_on(void);
void torch_set(bool on);

#ifdef __cplusplus
}
#endif
