// DOT OS - Procedural Circular Dot-Matrix Graphics Primitives (Icons, Dividers, Dot Bars, Matrices)
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DOT_ICON_CLOCK = 0,
    DOT_ICON_WEATHER,
    DOT_ICON_AI,
    DOT_ICON_SETTINGS,
    DOT_ICON_TORCH,
    DOT_ICON_SUN,
    DOT_ICON_PARTLY,
    DOT_ICON_CLOUD,
    DOT_ICON_RAIN,
    DOT_ICON_STORM,
    DOT_ICON_FOG,
    DOT_ICON_SNOW,
    DOT_ICON_WIFI,
    DOT_ICON_ALARM,
    DOT_ICON_MIC,
    DOT_ICON_COUNT,
} dot_icon_id_t;

// Chuyển mã WMO Open-Meteo sang biểu tượng thời tiết Dot-Matrix
dot_icon_id_t dot_icon_for_wmo(int wmo_code);

// Tạo widget biểu tượng chấm tròn (tự động đổi màu theo palette hiện tại).
lv_obj_t *dot_icon_create(lv_obj_t *parent, dot_icon_id_t id, int32_t size_px);
void dot_icon_set_id(lv_obj_t *icon, dot_icon_id_t id);
void dot_icon_set_inverted(lv_obj_t *icon, bool on_accent);

// Đường kẻ ngang bằng chấm nhỏ (Nothing / TE divider)
lv_obj_t *dot_divider_create(lv_obj_t *parent, int32_t w);

// Thanh tiến độ / chỉ số dạng hàng chấm tròn rời nhau (0..100%)
lv_obj_t *dot_bar_create(lv_obj_t *parent, uint8_t segments, int32_t w, int32_t h, bool use_accent);
void dot_bar_set(lv_obj_t *bar, uint8_t pct);

// Tiện ích vẽ 1 lưới ma trận chấm tròn trực tiếp vào LVGL layer (cho XiaoZhi stage & widget AI)
// intensities[row * cols + col]: 0 = tắt, 1..255 = cường độ (accent_mask bit: vẽ màu accent)
void dot_matrix_draw(lv_layer_t *layer, const lv_area_t *area,
                     int cols, int rows,
                     const uint8_t *intensities,
                     const uint8_t *accent_flags);

#ifdef __cplusplus
}
#endif
