// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Tic-Tac-Toe: người (X) đi trước, máy (O, minimax — không bao giờ thua) đi sau 300 ms.
// Lưới 3x3 ô 60 px; dòng trạng thái; bộ đếm Win/Draw/Loss (RAM, giữ giữa các lần mở); "Restart".
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <string.h>
#include "apps/tictactoe.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define CELL     60
#define GAP      6
#define GRID     (3 * CELL + 2 * GAP)   // 192
#define GRID_Y   26
#define AI_DELAY 300

static int8_t s_b[9];
static bool s_ai_turn;
static uint16_t s_win, s_draw, s_loss;

static struct {
    lv_obj_t *content;
    lv_obj_t *cells[9];
    lv_obj_t *marks[9];
    lv_obj_t *status;
    lv_obj_t *tally;
    lv_timer_t *ai;
} s_ui;

static void render(void)
{
    if (!s_ui.content) {
        return;
    }
    for (int i = 0; i < 9; i++) {
        lv_label_set_text(s_ui.marks[i], s_b[i] == 1 ? "X" : s_b[i] == 2 ? "O" : "");
        lv_obj_set_style_text_color(s_ui.marks[i], s_b[i] == 1 ? THEME_ACCENT : THEME_ORANGE, 0);
    }
    int w = ttt_winner(s_b);
    const char *st = w == 1 ? "You win!" : w == 2 ? "You lose" : w == 3 ? "Draw" :
                     s_ai_turn ? "Thinking..." : "Your turn (X)";
    lv_label_set_text(s_ui.status, st);
    lv_label_set_text_fmt(s_ui.tally, "W %u   D %u   L %u",
                          (unsigned)s_win, (unsigned)s_draw, (unsigned)s_loss);
}

static void count_result(void)
{
    int w = ttt_winner(s_b);
    if (w == 1) s_win++;
    else if (w == 2) s_loss++;
    else if (w == 3) s_draw++;
}

static void ai_cb(lv_timer_t *t)
{
    (void)t;
    s_ui.ai = NULL;   // one-shot: LVGL tự xoá sau lần chạy này
    s_ai_turn = false;
    if (!ttt_winner(s_b)) {
        int m = ttt_best_move(s_b, 2);
        if (m >= 0) {
            s_b[m] = 2;
            count_result();
        }
    }
    render();
}

static void cell_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_ai_turn || s_b[i] || ttt_winner(s_b)) {
        return;
    }
    s_b[i] = 1;
    if (ttt_winner(s_b)) {
        count_result();
    } else {
        s_ai_turn = true;
        s_ui.ai = lv_timer_create(ai_cb, AI_DELAY, NULL);
        lv_timer_set_repeat_count(s_ui.ai, 1);
    }
    render();
}

static void restart_cb(lv_event_t *e)
{
    (void)e;
    if (s_ui.ai) {
        lv_timer_delete(s_ui.ai);
        s_ui.ai = NULL;
    }
    memset(s_b, 0, sizeof(s_b));
    s_ai_turn = false;
    render();
}

static void ttt_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    if (s_ai_turn) {   // đóng app lúc máy đang "nghĩ" → cho máy đi ngay
        s_ai_turn = false;
        if (!ttt_winner(s_b)) {
            int m = ttt_best_move(s_b, 2);
            if (m >= 0) {
                s_b[m] = 2;
                count_result();
            }
        }
    }

    s_ui.status = lv_label_create(content);
    lv_obj_set_style_text_font(s_ui.status, &font_vi_20, 0);
    lv_obj_align(s_ui.status, LV_ALIGN_TOP_MID, 0, 0);

    const int32_t x0 = (THEME_SCREEN_W - GRID) / 2;
    for (int i = 0; i < 9; i++) {
        lv_obj_t *c = lv_obj_create(content);
        lv_obj_remove_style_all(c);
        theme_apply_glass_button(c);
        lv_obj_set_style_radius(c, 14, 0);
        lv_obj_set_size(c, CELL, CELL);
        lv_obj_set_pos(c, x0 + (i % 3) * (CELL + GAP), GRID_Y + (i / 3) * (CELL + GAP));
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, cell_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *m = lv_label_create(c);
        lv_obj_set_style_text_font(m, &lv_font_montserrat_48, 0);
        lv_obj_center(m);
        s_ui.cells[i] = c;
        s_ui.marks[i] = m;
    }

    s_ui.tally = lv_label_create(content);
    lv_obj_set_style_text_font(s_ui.tally, &font_vi_12, 0);
    lv_obj_set_style_text_opa(s_ui.tally, LV_OPA_70, 0);
    lv_obj_align(s_ui.tally, LV_ALIGN_TOP_LEFT, x0, GRID_Y + GRID + 14);
    lv_obj_t *rb = kit_button(content, "Restart", THEME_ACCENT);
    lv_obj_set_height(rb, 32);
    lv_obj_align(rb, LV_ALIGN_TOP_RIGHT, -x0, GRID_Y + GRID + 6);
    lv_obj_add_event_cb(rb, restart_cb, LV_EVENT_CLICKED, NULL);

    render();
}

static void ttt_destroy(void)
{
    if (s_ui.ai) {
        lv_timer_delete(s_ui.ai);
    }
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_tictactoe = {
    .name = "Tic-Tac-Toe",
    .icon = "XO",
    .color = LV_COLOR_MAKE(0x0A, 0x84, 0xFF),
    .create = ttt_create,
    .destroy = ttt_destroy,
};
