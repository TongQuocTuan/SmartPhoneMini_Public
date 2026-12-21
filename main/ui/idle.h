// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Tự khoá + đèn nền + nút BOOT (như nút nguồn). Gọi idle_init() trong ngữ cảnh LVGL,
// sau lockscreen_init() và settings_init().
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { IDLE_AWAKE, IDLE_DIM, IDLE_OFF } idle_state_t;

void idle_wake(void);  // bật sáng theo settings + đặt lại bộ đếm rảnh (vd. báo thức reo)
void idle_power_button(void);           // như bấm BOOT
idle_state_t idle_screen_state(void);
void idle_init(void);  // lv_display_get_inactive_time(); autolock → lockscreen_show + giảm đèn nền 10%; chạm → sáng lại theo settings; nút BOOT (poll 50 ms) bật/tắt khoá

#ifdef __cplusplus
}
#endif
