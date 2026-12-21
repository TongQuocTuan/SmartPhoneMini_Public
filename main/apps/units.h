// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Bảng đơn vị cho Converter.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { UC_LENGTH, UC_WEIGHT, UC_TEMP, UC_SPEED, UC_AREA, UC_COUNT } unit_cat_t;

const char *units_cat_name(unit_cat_t c);
int units_count(unit_cat_t c);
const char *units_name(unit_cat_t c, int i);
double units_convert(unit_cat_t c, int from, int to, double v);

#ifdef __cplusplus
}
#endif
