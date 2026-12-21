// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Bộ nhớ file: SPIFFS trên phân vùng "storage" (~9,9 MB), mount tại STORAGE_ROOT.
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STORAGE_ROOT "/data"

// Mount (format nếu lần đầu — có thể mất vài chục giây, nên gọi SAU khi UI đã hiện).
esp_err_t storage_init(void);
bool storage_ready(void);
// Garbage-collect SPIFFS so about `bytes` can be written again. Call after a
// write fails with ENOSPC although usage is low, then retry once. Blocks the
// file system for up to a few seconds; writes flash (internal-RAM stack only).
esp_err_t storage_reclaim(size_t bytes);

#ifdef __cplusplus
}
#endif
