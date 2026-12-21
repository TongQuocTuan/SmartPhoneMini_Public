// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Đồng bộ giờ qua SNTP (esp_netif_sntp), múi giờ ICT-7.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void timesync_init(void);                      // setenv("TZ","ICT-7"), tzset, SNTP "pool.ntp.org" (esp_netif_sntp), khởi động sau khi có IP
bool timesync_is_valid(void);                  // năm >= 2024

// Nội bộ: wifi_mgr gọi khi có IP_EVENT_STA_GOT_IP (trên task event loop).
// Lần đầu khởi tạo SNTP, các lần sau khởi động lại để đồng bộ lại ngay.
void timesync_on_connected(void);

#ifdef __cplusplus
}
#endif
