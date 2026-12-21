// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Thanh trạng thái dùng chung cho mọi màn: 1 đối tượng trên lv_layer_top(), cao 20 px, nền trong suốt.
// Trái: giờ HH:MM (hoặc --:-- khi chưa đồng bộ). Phải: vạch sóng + icon WiFi + % pin + biểu tượng pin.
// Cập nhật bằng lv_timer 1000 ms trong task LVGL (poll getter của wifi_mgr — an toàn luồng),
// chỉ đổi text/style khi giá trị thực sự đổi.
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void statusbar_init(void);                     // lv_timer 1000 ms; chỉ set text/icon khi đổi
void statusbar_set_visible(bool v);
void statusbar_refresh(void);                  // cập nhật ngay (vd. khi khoá/mở khoá: ẩn giờ nhỏ trên màn khoá)

// Icon nhac o giua thanh: state 0 = an, 1 = dang phat, 2 = tam dung (blink_dim: mo di o nhip nhap nhay).
void statusbar_set_music(int state, bool blink_dim);
bool statusbar_music_visible(void);
// Icon Wi-Fi Transfer (dau nhom ben phai): on = may chu dang chay; busy = dang truyen (mau xanh).
void statusbar_set_xfer(bool on, bool busy);
bool statusbar_xfer_visible(void);
// Vung cham >= 32x24 quanh icon, tao tren lv_layer_top SAU dai Control Center (de nam tren dai 20 px).
// Chi nhan chuot khi icon hien. Goi mot lan (miniplayer_init, sau ctrlcenter_init).
void statusbar_music_touch_init(lv_event_cb_t cb);

#ifdef __cplusplus
}
#endif
