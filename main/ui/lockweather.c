// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Widget thời tiết Dot-Matrix trên màn khóa (icon chấm tròn + nhiệt độ Ndot + trạng thái).
#include "ui/lockweather.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/theme.h"
#include "apps/weather.h"

#include <stdio.h>
#include <string.h>

#define REFRESH_AGE_MS (30u * 60u * 1000u)

static lv_obj_t *s_pill;
static lv_obj_t *s_icon;
static lv_obj_t *s_temp;
static lv_obj_t *s_desc;
static uint32_t s_ver;

void lockweather_attach(lv_obj_t *content, int32_t y)
{
    s_pill = lv_obj_create(content);
    lv_obj_remove_style_all(s_pill);
    theme_apply_card(s_pill);
    lv_obj_set_style_radius(s_pill, 16, 0);
    lv_obj_set_style_pad_hor(s_pill, 12, 0);
    lv_obj_set_style_pad_ver(s_pill, 6, 0);
    lv_obj_set_size(s_pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_pill, 8, 0);
    lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_pill, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_add_flag(s_pill, LV_OBJ_FLAG_HIDDEN);

    s_icon = dot_icon_create(s_pill, DOT_ICON_PARTLY, 22);

    s_temp = lv_label_create(s_pill);
    lv_obj_set_style_text_font(s_temp, &font_dot_16, 0);
    theme_apply_ink(s_temp);
    lv_label_set_text(s_temp, "--°");

    s_desc = lv_label_create(s_pill);
    lv_obj_set_style_text_font(s_desc, &font_vi_12, 0);
    theme_apply_muted(s_desc);
    lv_label_set_text(s_desc, "");

    s_ver = 0;
}

void lockweather_sync(void)
{
    if (!s_pill) return;
    weather_refresh(REFRESH_AGE_MS);

    weather_now_t w;
    if (!weather_get_now(&w, NULL)) {
        lv_obj_add_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    uint32_t v = weather_version();
    if (v != s_ver || lv_obj_has_flag(s_pill, LV_OBJ_FLAG_HIDDEN)) {
        s_ver = v;
        dot_icon_set_id(s_icon, dot_icon_for_wmo(w.code));
        char tb[12];
        snprintf(tb, sizeof(tb), "%d°", w.temp);
        lv_label_set_text(s_temp, tb);
        lv_label_set_text(s_desc, TR(weather_text(w.code)));
        lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
    }
}
