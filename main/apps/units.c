// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Mỗi đơn vị = hệ số về đơn vị gốc của loại (m, kg, km/h, m2); nhiệt độ dùng công thức riêng.
#include "apps/units.h"

typedef struct {
    const char *name;
    double to_base;
} unit_t;

static const unit_t k_len[] = {
    {"m", 1}, {"km", 1000}, {"cm", 0.01}, {"mm", 0.001},
    {"mi", 1609.344}, {"yd", 0.9144}, {"ft", 0.3048}, {"in", 0.0254},
};
static const unit_t k_wt[] = {
    {"kg", 1}, {"g", 0.001}, {"mg", 1e-6}, {"t", 1000}, {"lb", 0.45359237}, {"oz", 0.028349523125},
};
static const unit_t k_temp[] = {{"\xC2\xB0" "C", 0}, {"\xC2\xB0" "F", 0}, {"K", 0}};
static const unit_t k_spd[] = {{"km/h", 1}, {"m/s", 3.6}, {"mph", 1.609344}, {"kn", 1.852}};
static const unit_t k_area[] = {
    {"m2", 1}, {"km2", 1e6}, {"ha", 1e4}, {"acre", 4046.8564224}, {"ft2", 0.09290304},
};

typedef struct {
    const char *name;
    const unit_t *u;
    int n;
} cat_t;

#define CAT(nm, arr) {nm, arr, (int)(sizeof(arr) / sizeof(arr[0]))}
static const cat_t k_cats[UC_COUNT] = {
    CAT("Length", k_len), CAT("Weight", k_wt), CAT("Temp", k_temp), CAT("Speed", k_spd), CAT("Area", k_area),
};

const char *units_cat_name(unit_cat_t c)
{
    return c < UC_COUNT ? k_cats[c].name : "";
}

int units_count(unit_cat_t c)
{
    return c < UC_COUNT ? k_cats[c].n : 0;
}

const char *units_name(unit_cat_t c, int i)
{
    return (c < UC_COUNT && i >= 0 && i < k_cats[c].n) ? k_cats[c].u[i].name : "";
}

static double temp_to_c(int u, double v)
{
    return u == 1 ? (v - 32.0) * 5.0 / 9.0 : u == 2 ? v - 273.15 : v;
}

static double temp_from_c(int u, double c)
{
    return u == 1 ? c * 9.0 / 5.0 + 32.0 : u == 2 ? c + 273.15 : c;
}

double units_convert(unit_cat_t c, int from, int to, double v)
{
    if (c >= UC_COUNT || from < 0 || to < 0 || from >= k_cats[c].n || to >= k_cats[c].n) {
        return 0;
    }
    if (from == to) {
        return v;
    }
    if (c == UC_TEMP) {
        return temp_from_c(to, temp_to_c(from, v));
    }
    return v * k_cats[c].u[from].to_base / k_cats[c].u[to].to_base;
}
