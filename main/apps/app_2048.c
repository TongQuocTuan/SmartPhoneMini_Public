// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// 2048: bảng 4x4 ô 48 px trong thẻ kính, vuốt để dồn (LV_EVENT_GESTURE trên content).
// Trạng thái ván nằm trong biến tĩnh (mở lại app chơi tiếp); kỷ lục lưu NVS "games"/"b2048".
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <stdio.h>
#include <string.h>
#include "apps/game2048.h"
#include "esp_random.h"
#include "nvs.h"
#include "ui/kit.h"
#include "ui/theme.h"

#define CELL    48
#define GAP     4
#define BOARD   (4 * CELL + 5 * GAP)   // 212
#define BOARD_Y 40

static g2048_t s_g;
static bool s_started;
static uint32_t s_best;

static struct {
    lv_obj_t *content;
    lv_obj_t *tiles[4][4];
    lv_obj_t *labels[4][4];
    lv_obj_t *score;
    lv_obj_t *best;
    lv_obj_t *over;
} s_ui;

static uint32_t best_load(void)
{
    uint32_t v = 0;
    nvs_handle_t h;
    if (nvs_open("games", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, "b2048", &v);
        nvs_close(h);
    }
    return v;
}

static void best_save(uint32_t v)
{
    nvs_handle_t h;
    if (nvs_open("games", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, "b2048", v);
        nvs_commit(h);
        nvs_close(h);
    }
}

static lv_color_t tile_bg(uint16_t v)
{
    switch (v) {
    case 0:    return lv_color_white();
    case 2:    return lv_color_hex(0xEEE4DA);
    case 4:    return lv_color_hex(0xEDE0C8);
    case 8:    return lv_color_hex(0xF2B179);
    case 16:   return lv_color_hex(0xF59563);
    case 32:   return lv_color_hex(0xF67C5F);
    case 64:   return lv_color_hex(0xF65E3B);
    case 128:  return lv_color_hex(0xEDCF72);
    case 256:  return lv_color_hex(0xEDCC61);
    case 512:  return lv_color_hex(0xEDC850);
    case 1024: return lv_color_hex(0xEDC53F);
    case 2048: return lv_color_hex(0xEDC22E);
    default:   return lv_color_hex(0x3C3A32);
    }
}

static void render(void)
{
    if (!s_ui.content) {
        return;
    }
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            uint16_t v = s_g.c[r][c];
            lv_obj_t *t = s_ui.tiles[r][c];
            lv_obj_t *l = s_ui.labels[r][c];
            lv_obj_set_style_bg_color(t, tile_bg(v), 0);
            lv_obj_set_style_bg_opa(t, v ? LV_OPA_COVER : 40, 0);
            if (v) {
                lv_label_set_text_fmt(l, "%u", (unsigned)v);
                lv_obj_set_style_text_color(l, v <= 4 ? lv_color_hex(0x776E65) : lv_color_white(), 0);
                lv_obj_set_style_text_font(l, v < 1000 ? &font_vi_20 : &font_vi_14, 0);
            } else {
                lv_label_set_text(l, "");
            }
        }
    }
    lv_label_set_text_fmt(s_ui.score, "SCORE\n%u", (unsigned)s_g.score);
    lv_label_set_text_fmt(s_ui.best, "BEST\n%u", (unsigned)s_best);
    if (g2048_can_move(&s_g)) {
        lv_obj_add_flag(s_ui.over, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_ui.over, LV_OBJ_FLAG_HIDDEN);
    }
}

static void new_game(void)
{
    g2048_new(&s_g, esp_random());
    s_started = true;
    render();
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev || !g2048_can_move(&s_g)) {
        return;
    }
    int dir;
    switch (lv_indev_get_gesture_dir(indev)) {
    case LV_DIR_TOP:    dir = 0; break;
    case LV_DIR_RIGHT:  dir = 1; break;
    case LV_DIR_BOTTOM: dir = 2; break;
    case LV_DIR_LEFT:   dir = 3; break;
    default: return;
    }
    if (g2048_move(&s_g, dir)) {
        g2048_spawn(&s_g, esp_random());
        if (s_g.score > s_best) {
            s_best = s_g.score;
            best_save(s_best);
        }
        render();
    }
    lv_indev_wait_release(indev);
}

static void new_cb(lv_event_t *e)
{
    (void)e;
    new_game();
}

static lv_obj_t *score_box(lv_obj_t *parent, int32_t x)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    theme_apply_glass(b);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_size(b, 64, 34);
    lv_obj_set_pos(b, x, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &font_vi_12, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    return l;
}

static void g2048_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    s_best = best_load();
    // LVGL gửi GESTURE tới cha đầu tiên KHÔNG có GESTURE_BUBBLE → phải tắt ở content, nếu không
    // vuốt bị đẩy lên màn hình và game không nhận được.
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(content, gesture_cb, LV_EVENT_GESTURE, NULL);

    const int32_t x0 = (THEME_SCREEN_W - BOARD) / 2;
    s_ui.score = score_box(content, x0);
    s_ui.best = score_box(content, x0 + 70);
    lv_obj_t *nb = kit_button(content, "New", THEME_ORANGE);
    lv_obj_set_size(nb, 66, 34);
    lv_obj_set_pos(nb, x0 + BOARD - 66, 0);
    lv_obj_add_event_cb(nb, new_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *board = lv_obj_create(content);
    lv_obj_remove_style_all(board);
    theme_apply_glass(board);
    lv_obj_set_style_radius(board, 12, 0);
    lv_obj_set_size(board, BOARD, BOARD);
    lv_obj_set_pos(board, x0, BOARD_Y);
    lv_obj_remove_flag(board, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(board, APP_MGR_NO_BACK_GESTURE);   // vuốt phải sát mép trái = chơi, không phải "back"
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            lv_obj_t *t = lv_obj_create(board);
            lv_obj_remove_style_all(t);
            lv_obj_set_size(t, CELL, CELL);
            lv_obj_set_pos(t, GAP + c * (CELL + GAP), GAP + r * (CELL + GAP));
            lv_obj_set_style_radius(t, 8, 0);
            lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_obj_t *l = lv_label_create(t);
            lv_obj_center(l);
            s_ui.tiles[r][c] = t;
            s_ui.labels[r][c] = l;
        }
    }

    s_ui.over = lv_obj_create(board);
    lv_obj_remove_style_all(s_ui.over);
    lv_obj_set_size(s_ui.over, BOARD, BOARD);
    lv_obj_set_style_bg_color(s_ui.over, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.over, 150, 0);
    lv_obj_set_style_radius(s_ui.over, 12, 0);
    lv_obj_remove_flag(s_ui.over, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *ol = lv_label_create(s_ui.over);
    lv_label_set_text(ol, "Game Over");
    lv_obj_set_style_text_font(ol, &font_vi_28, 0);
    lv_obj_align(ol, LV_ALIGN_CENTER, 0, -22);
    lv_obj_t *again = kit_button(s_ui.over, "Try Again", THEME_ORANGE);
    lv_obj_align(again, LV_ALIGN_CENTER, 0, 28);
    lv_obj_add_event_cb(again, new_cb, LV_EVENT_CLICKED, NULL);

    if (!s_started) {
        new_game();
    } else {
        render();
    }
}

static void g2048_destroy(void)
{
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_2048 = {
    .name = "2048",
    .icon = "2048",
    .color = LV_COLOR_MAKE(0xED, 0xC2, 0x2E),
    .create = g2048_create,
    .destroy = g2048_destroy,
};
