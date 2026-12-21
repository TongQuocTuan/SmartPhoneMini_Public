// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Memory (dọc): 16 thẻ 4x4, lật hai thẻ tìm cặp; trượt → úp lại sau 700 ms.
// Kỷ lục = ít lượt nhất (NVS "bmemory").
#include "apps/game_host.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <string.h>
#include "apps/games/memory.h"
#include "esp_random.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define CARD 50
#define GAP  6
#define GRID (4 * CARD + 3 * GAP)   // 218
#define TOP  26

static memory_t s_m;
static bool s_inited;
static struct {
    lv_obj_t *cards[MEM_CARDS], *labels[MEM_CARDS], *info;
    lv_timer_t *hide;
} s;

static const char *const k_sym[8] = {LV_SYMBOL_HOME, LV_SYMBOL_AUDIO, LV_SYMBOL_BELL, LV_SYMBOL_GPS,
                                     LV_SYMBOL_IMAGE, LV_SYMBOL_TINT, LV_SYMBOL_CHARGE, LV_SYMBOL_ENVELOPE};
static const uint32_t k_col[8] = {0xFF453A, 0xFF9F0A, 0xFFD60A, 0x30D158, 0x64D2FF, 0x0A84FF, 0xBF5AF2, 0xFF375F};

static void render(void)
{
    for (int i = 0; i < MEM_CARDS; i++) {
        bool up = s_m.up[i];
        int f = s_m.face[i];
        lv_obj_set_style_bg_color(s.cards[i], up ? lv_color_hex(k_col[f]) : lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s.cards[i], up ? (s_m.done[i] ? 150 : LV_OPA_COVER) : 50, 0);
        lv_label_set_text(s.labels[i], up ? k_sym[f] : "?");
        lv_obj_set_style_text_opa(s.labels[i], up ? LV_OPA_COVER : 90, 0);
    }
    if (memory_won(&s_m)) {
        bool rec = game_best_submit("bmemory", BEST_LOW, (uint32_t)s_m.moves);
        lv_label_set_text_fmt(s.info, "Done in %d moves%s", s_m.moves, rec ? TR("  NEW BEST") : "");
    } else {
        lv_label_set_text_fmt(s.info, "Moves %d   Pairs %d/8", s_m.moves, s_m.pairs);
    }
}

static void hide_cb(lv_timer_t *t)
{
    (void)t;
    s.hide = NULL;
    memory_hide_miss(&s_m);
    render();
}

static void card_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    int r = memory_flip(&s_m, i);
    if (r == MEM_MISS) {
        s.hide = lv_timer_create(hide_cb, 700, NULL);
        lv_timer_set_repeat_count(s.hide, 1);
    }
    if (r != MEM_NONE) {
        render();
    }
}

static void new_cb(lv_event_t *e)
{
    (void)e;
    if (s.hide) {
        lv_timer_delete(s.hide);
        s.hide = NULL;
    }
    memory_new(&s_m, esp_random());
    render();
}

static void create(lv_obj_t *root)
{
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    kit_title_button(root, LV_SYMBOL_REFRESH, lv_color_white(), new_cb, NULL);
    s.info = lv_label_create(root);
    lv_obj_align(s.info, LV_ALIGN_TOP_MID, 0, 2);
    const int32_t x0 = (240 - GRID) / 2;
    for (int i = 0; i < MEM_CARDS; i++) {
        lv_obj_t *c = lv_obj_create(root);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, CARD, CARD);
        lv_obj_set_pos(c, x0 + (i % 4) * (CARD + GAP), TOP + (i / 4) * (CARD + GAP));
        lv_obj_set_style_radius(c, 12, 0);
        lv_obj_set_style_border_color(c, lv_color_white(), 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_border_opa(c, 70, 0);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = lv_label_create(c);
        lv_obj_set_style_text_font(l, &font_vi_28, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_center(l);
        s.cards[i] = c;
        s.labels[i] = l;
    }
    if (!s_inited) {
        memory_new(&s_m, esp_random());
        s_inited = true;
    }
    memory_hide_miss(&s_m);   // đóng game lúc 2 thẻ trượt đang ngửa
    if (memory_won(&s_m)) {
        memory_new(&s_m, esp_random());
    }
    render();
}

static void destroy(void)
{
    if (s.hide) {
        lv_timer_delete(s.hide);
    }
    memset(&s, 0, sizeof(s));
}

const game_desc_t game_memory = {
    .name = "Memory",
    .icon = LV_SYMBOL_IMAGE,
    .color = LV_COLOR_MAKE(0xBF, 0x5A, 0xF2),
    .create = create,
    .destroy = destroy,
    .best_key = "bmemory",
    .best_kind = BEST_LOW,
    .best_fmt = "Best %u moves",
};
