// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Games: danh sách game (thẻ kính: icon, tên, kỷ lục, nhãn "Landscape"). Chạm → game_host_launch.
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdio.h>
#include <string.h>
#include "apps/game_host.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define ROW_H 52

static lv_obj_t *s_best[24];

static void refresh(void)
{
    for (int i = 0; i < game_list_count && i < 24; i++) {
        const game_desc_t *g = game_list[i];
        if (!s_best[i]) {
            continue;
        }
        uint32_t v = g->best_key ? game_best_get(g->best_key) : 0;
        char buf[64];
        if (v && g->best_fmt) {
            snprintf(buf, sizeof(buf), TR(g->best_fmt), (unsigned)v);
        } else {
            snprintf(buf, sizeof(buf), "%s", g->landscape ? TR("Landscape") : "");
        }
        if (v && g->landscape) {
            size_t n = strlen(buf);
            snprintf(buf + n, sizeof(buf) - n, "  \xE2\x80\xA2  %s", TR("Landscape"));
        }
        lv_label_set_text(s_best[i], buf);
    }
}

static void row_cb(lv_event_t *e)
{
    const game_desc_t *g = (const game_desc_t *)lv_event_get_user_data(e);
    game_host_launch(g);
}

static void games_create(lv_obj_t *content)
{
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(content, 6, 0);
    lv_obj_set_style_pad_ver(content, 4, 0);
    for (int i = 0; i < game_list_count && i < 24; i++) {
        const game_desc_t *g = game_list[i];
        lv_obj_t *row = lv_obj_create(content);
        lv_obj_remove_style_all(row);
        theme_apply_glass_button(row);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_size(row, 224, ROW_H);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)g);

        lv_obj_t *ic = lv_obj_create(row);
        lv_obj_remove_style_all(ic);
        lv_obj_set_size(ic, 38, 38);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 7, 0);
        lv_obj_set_style_radius(ic, 10, 0);
        lv_obj_set_style_bg_color(ic, g->color, 0);
        lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
        lv_obj_remove_flag(ic, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *il = lv_label_create(ic);
        lv_label_set_text(il, g->icon);
        lv_obj_set_style_text_font(il, strlen(g->icon) > 2 ? &font_vi_12 : &font_vi_20, 0);
        lv_obj_set_style_text_color(il, lv_color_white(), 0);
        lv_obj_center(il);

        lv_obj_t *name = lv_label_create(row);
        lv_label_set_text(name, g->name);
        lv_obj_set_style_text_font(name, &font_vi_20, 0);
        lv_obj_set_style_text_color(name, lv_color_white(), 0);
        lv_obj_align(name, LV_ALIGN_TOP_LEFT, 54, 5);

        s_best[i] = lv_label_create(row);
        lv_obj_set_style_text_font(s_best[i], &font_vi_12, 0);
        lv_obj_set_style_text_color(s_best[i], lv_color_white(), 0);
        lv_obj_set_style_text_opa(s_best[i], LV_OPA_70, 0);
        lv_obj_align(s_best[i], LV_ALIGN_BOTTOM_LEFT, 54, -6);
    }
    refresh();
    game_host_set_exit_cb(refresh);
}

static void games_destroy(void)
{
    game_host_set_exit_cb(NULL);
    for (int i = 0; i < 24; i++) {
        s_best[i] = NULL;
    }
}

const app_desc_t app_games = {
    .name = "Games",
    .icon = LV_SYMBOL_PLAY,
    .color = LV_COLOR_MAKE(0xFF, 0x37, 0x5F),
    .create = games_create,
    .destroy = games_destroy,
};
