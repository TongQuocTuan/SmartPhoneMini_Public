// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Control Center phong cách Dot-Matrix (kéo từ mép trên).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void ctrlcenter_init(void);
bool ctrlcenter_is_open(void);
void ctrlcenter_open(bool animate);
void ctrlcenter_close(bool animate);
void ctrlcenter_pull(int phase, int32_t y, int32_t vy);
void ctrlcenter_push(int phase, int32_t dy, int32_t vy);
bool ctrlcenter_push_allowed(int32_t x, int32_t y);

#ifdef __cplusplus
}
#endif
