// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Four in a Row (dọc): bạn (đỏ) đi trước, máy (vàng, minimax độ sâu 5) đáp sau 250 ms.
// Bàn 7x6 ô 30 px vẽ trong MỘT object; chạm cột để thả quân. Kỷ lục = tổng số ván thắng.
#include "apps/game_host.h"
#include "ui/font_vi.h"

#include <string.h>
#include "apps/games/connect4.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define CELL   30
#define BW     (C4_COLS * CELL)   // 210
#define BH     (C4_ROWS * CELL)   // 180
#define TOP    30
#define DEPTH  5

static c4_t s_g;
static int s_w, s_d, s_l;
static bool s_ai_turn;
static struct {
    lv_obj_t *board, *status, *tally;
    lv_timer_t *ai;
} s;

static void render(void)
{
    int w = c4_winner(&s_g);
    lv_label_set_text(s.status, w == 1 ? "You win!" : w == 2 ? "You lose" : w == 3 ? "Draw" :
                                s_ai_turn ? "Thinking..." : "Your turn");
    lv_obj_set_style_text_color(s.status, w == 1 ? THEME_GREEN : w == 2 ? THEME_RED : lv_color_white(), 0);
    lv_label_set_text_fmt(s.tally, "W %d   D %d   L %d", s_w, s_d, s_l);
    lv_obj_invalidate(s.board);
}

static void count(void)
{
    int w = c4_winner(&s_g);
    if (w == 1) {
        s_w++;
        game_best_submit("bc4", BEST_HIGH, game_best_get("bc4") + 1);
    } else if (w == 2) {
        s_l++;
    } else if (w == 3) {
        s_d++;
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t b;
    lv_obj_get_coords(s.board, &b);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_COVER;
    d.bg_color = lv_color_hex(0x1F4FB8);
    d.radius = 12;
    lv_draw_rect(layer, &d, &b);
    d.radius = LV_RADIUS_CIRCLE;
    for (int r = 0; r < C4_ROWS; r++) {
        for (int c = 0; c < C4_COLS; c++) {
            int8_t v = s_g.b[r][c];
            d.bg_color = v == 1 ? lv_color_hex(0xFF453A) : v == 2 ? lv_color_hex(0xFFD60A) : lv_color_hex(0x0E1A33);
            int y = (C4_ROWS - 1 - r) * CELL;   // hàng 0 ở đáy
            lv_area_t a = {b.x1 + c * CELL + 3, b.y1 + y + 3, b.x1 + c * CELL + CELL - 4, b.y1 + y + CELL - 4};
            lv_draw_rect(layer, &d, &a);
        }
    }
}

static void ai_cb(lv_timer_t *t)
{
    (void)t;
    s.ai = NULL;
    s_ai_turn = false;
    if (!c4_winner(&s_g)) {
        int m = c4_best_move(&s_g, 2, DEPTH);
        if (m >= 0) {
            c4_drop(&s_g, m, 2);
            count();
        }
    }
    render();
}

static void click_cb(lv_event_t *e)
{
    (void)e;
    if (s_ai_turn || c4_winner(&s_g)) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t b;
    lv_obj_get_coords(s.board, &b);
    int col = (p.x - b.x1) / CELL;
    if (c4_drop(&s_g, col, 1) < 0) {
        return;
    }
    if (c4_winner(&s_g)) {
        count();
    } else {
        s_ai_turn = true;
        s.ai = lv_timer_create(ai_cb, 250, NULL);
        lv_timer_set_repeat_count(s.ai, 1);
    }
    render();
}

static void restart_cb(lv_event_t *e)
{
    (void)e;
    if (s.ai) {
        lv_timer_delete(s.ai);
        s.ai = NULL;
    }
    memset(&s_g, 0, sizeof(s_g));
    s_ai_turn = false;
    render();
}

static void create(lv_obj_t *root)
{
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    kit_title_button(root, LV_SYMBOL_REFRESH, lv_color_white(), restart_cb, NULL);
    if (s_ai_turn) {   // đóng lúc máy đang nghĩ → máy đi ngay
        s_ai_turn = false;
        int m = c4_best_move(&s_g, 2, DEPTH);
        if (m >= 0 && !c4_winner(&s_g)) {
            c4_drop(&s_g, m, 2);
            count();
        }
    }
    s.status = lv_label_create(root);
    lv_obj_set_style_text_font(s.status, &font_vi_20, 0);
    lv_obj_align(s.status, LV_ALIGN_TOP_MID, 0, 2);

    s.board = lv_obj_create(root);
    lv_obj_remove_style_all(s.board);
    lv_obj_set_size(s.board, BW, BH);
    lv_obj_set_pos(s.board, (240 - BW) / 2, TOP);
    lv_obj_remove_flag(s.board, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s.board, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s.board, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s.board, click_cb, LV_EVENT_CLICKED, NULL);

    s.tally = lv_label_create(root);
    lv_obj_set_style_text_opa(s.tally, LV_OPA_70, 0);
    lv_obj_align(s.tally, LV_ALIGN_TOP_MID, 0, TOP + BH + 10);
    render();
}

static void destroy(void)
{
    if (s.ai) {
        lv_timer_delete(s.ai);
    }
    memset(&s, 0, sizeof(s));
}

const game_desc_t game_c4 = {
    .name = "Four in a Row",
    .icon = LV_SYMBOL_DOWNLOAD,
    .color = LV_COLOR_MAKE(0x1F, 0x4F, 0xB8),
    .create = create,
    .destroy = destroy,
    .best_key = "bc4",
    .best_kind = BEST_HIGH,
    .best_fmt = "%u wins",
};
