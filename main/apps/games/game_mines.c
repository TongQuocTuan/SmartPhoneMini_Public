// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Mines (dọc): bàn 9x9 ô 25 px vẽ trong MỘT object. Chạm = mở, giữ = cắm/gỡ cờ.
// Kỷ lục = thời gian thắng nhanh nhất (giây, NVS "bmines"). Nút làm mới trên thanh tiêu đề.
#include "apps/game_host.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdio.h>
#include "apps/games/mines.h"
#include "esp_random.h"
#include "ui/app_mgr.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define CELL   25
#define BOARD  (CELL * MINES_W)   // 225
#define TOP    28

static mines_t s_m;
static struct {
    lv_obj_t *board, *info, *msg;
    lv_timer_t *timer;
    uint32_t t0, secs;
    bool running;
} s;

static const uint32_t k_num[9] = {0, 0x64D2FF, 0x30D158, 0xFF453A, 0xBF5AF2, 0xFF9F0A, 0x5AC8FA, 0xFFFFFF, 0x8E8E93};

static void info(void)
{
    lv_label_set_text_fmt(s.info, LV_SYMBOL_WARNING " %d      " LV_SYMBOL_BELL " %u s",
                          MINES_COUNT - s_m.flags, (unsigned)s.secs);
}

static void draw_text(lv_layer_t *layer, const lv_area_t *a, const char *txt, lv_color_t c)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = c;
    d.font = &font_vi_14;
    d.align = LV_TEXT_ALIGN_CENTER;
    d.text = txt;
    lv_area_t t = *a;
    t.y1 += (CELL - 16) / 2;
    lv_draw_label(layer, &d, &t);
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t b;
    lv_obj_get_coords(s.board, &b);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = 4;
    rd.bg_opa = LV_OPA_COVER;
    for (int y = 0; y < MINES_H; y++) {
        for (int x = 0; x < MINES_W; x++) {
            lv_area_t a = {b.x1 + x * CELL + 1, b.y1 + y * CELL + 1, b.x1 + x * CELL + CELL - 2,
                           b.y1 + y * CELL + CELL - 2};
            uint8_t st = s_m.state[y][x];
            bool show_mine = s_m.over && s_m.mine[y][x];
            rd.bg_color = st == MINES_OPEN ? lv_color_hex(s_m.mine[y][x] ? 0x8B1A1A : 0x1C1C26)
                                           : lv_color_hex(0x5A6378);
            lv_draw_rect(layer, &rd, &a);
            if (show_mine && st != MINES_FLAG) {
                draw_text(layer, &a, LV_SYMBOL_CLOSE, lv_color_hex(0xFF453A));
            } else if (st == MINES_FLAG) {
                draw_text(layer, &a, LV_SYMBOL_WARNING, lv_color_hex(0xFFD60A));
            } else if (st == MINES_OPEN && s_m.adj[y][x]) {
                char t[2] = {(char)('0' + s_m.adj[y][x]), 0};
                draw_text(layer, &a, t, lv_color_hex(k_num[s_m.adj[y][x]]));
            }
        }
    }
}

static void finish(bool won)
{
    s.running = false;
    if (won) {
        bool rec = game_best_submit("bmines", BEST_LOW, s.secs ? s.secs : 1);
        lv_label_set_text_fmt(s.msg, "You win! %u s%s", (unsigned)s.secs, rec ? TR("  NEW BEST") : "");
        lv_obj_set_style_text_color(s.msg, THEME_GREEN, 0);
    } else {
        lv_label_set_text(s.msg, "Boom! Tap " LV_SYMBOL_REFRESH " to retry");
        lv_obj_set_style_text_color(s.msg, THEME_RED, 0);
    }
}

static bool cell_at(int *cx, int *cy)
{
    lv_indev_t *in = lv_indev_active();
    if (!in) {
        return false;
    }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    lv_area_t b;
    lv_obj_get_coords(s.board, &b);
    *cx = (p.x - b.x1) / CELL;
    *cy = (p.y - b.y1) / CELL;
    return *cx >= 0 && *cy >= 0 && *cx < MINES_W && *cy < MINES_H;
}

static void click_cb(lv_event_t *e)
{
    (void)e;
    int x, y;
    if (s_m.over || !cell_at(&x, &y)) {
        return;
    }
    if (!s.running && !s_m.placed) {
        s.running = true;
        s.t0 = lv_tick_get();
    }
    int r = mines_reveal(&s_m, x, y);
    if (r != MINES_OK) {
        finish(r == MINES_WIN);
    }
    lv_obj_invalidate(s.board);
    info();
}

static void long_cb(lv_event_t *e)
{
    (void)e;
    int x, y;
    if (s_m.over || !cell_at(&x, &y)) {
        return;
    }
    mines_toggle_flag(&s_m, x, y);
    lv_obj_invalidate(s.board);
    info();
    lv_indev_wait_release(lv_indev_active());   // không mở ô khi nhả tay
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s.running) {
        uint32_t v = lv_tick_elaps(s.t0) / 1000;
        if (v != s.secs) {
            s.secs = v;
            info();
        }
    }
}

static void new_game(void)
{
    mines_new(&s_m, esp_random());
    s.running = false;
    s.secs = 0;
    lv_label_set_text(s.msg, "Tap to open \xE2\x80\xA2 hold to flag");
    lv_obj_set_style_text_color(s.msg, lv_color_white(), 0);
    lv_obj_invalidate(s.board);
    info();
}

static void new_cb(lv_event_t *e)
{
    (void)e;
    new_game();
}

static void create(lv_obj_t *root)
{
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    kit_title_button(root, LV_SYMBOL_REFRESH, lv_color_white(), new_cb, NULL);

    s.info = lv_label_create(root);
    lv_obj_align(s.info, LV_ALIGN_TOP_LEFT, (240 - BOARD) / 2, 0);

    s.msg = lv_label_create(root);
    lv_obj_set_style_text_font(s.msg, &font_vi_12, 0);
    lv_obj_align(s.msg, LV_ALIGN_TOP_RIGHT, -(240 - BOARD) / 2, 2);

    s.board = lv_obj_create(root);
    lv_obj_remove_style_all(s.board);
    lv_obj_set_size(s.board, BOARD, BOARD);
    lv_obj_set_pos(s.board, (240 - BOARD) / 2, TOP);
    lv_obj_remove_flag(s.board, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s.board, LV_OBJ_FLAG_CLICKABLE | APP_MGR_NO_BACK_GESTURE);
    lv_obj_add_event_cb(s.board, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s.board, click_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(s.board, long_cb, LV_EVENT_LONG_PRESSED, NULL);

    s.timer = lv_timer_create(tick_cb, 250, NULL);
    new_game();
}

static void destroy(void)
{
    if (s.timer) {
        lv_timer_delete(s.timer);
    }
    s.timer = NULL;
    s.board = s.info = s.msg = NULL;
}

const game_desc_t game_mines = {
    .name = "Mines",
    .icon = LV_SYMBOL_WARNING,
    .color = LV_COLOR_MAKE(0x8E, 0x8E, 0x93),
    .create = create,
    .destroy = destroy,
    .best_key = "bmines",
    .best_kind = BEST_LOW,
    .best_fmt = "Best %u s",
};
