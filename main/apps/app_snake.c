// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Snake: bàn 20x20 ô 11 px (220x220) vẽ trong MỘT object (LV_EVENT_DRAW_MAIN), không tạo object/ô.
// lv_timer 180 ms, nhanh dần 4 ms mỗi mồi (tối thiểu 80 ms). Vuốt đổi hướng; chạm để bắt đầu / tiếp
// tục / chơi lại. Đóng app = tạm dừng (ván giữ trong biến tĩnh). Kỷ lục NVS "games"/"bsnake".
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <string.h>
#include "apps/snake.h"
#include "esp_random.h"
#include "nvs.h"
#include "ui/theme.h"

#define CELL      11
#define BOARD_PX  (SNAKE_W * CELL)   // 220
#define BOARD_Y   26
#define TICK_MS   180
#define TICK_MIN  80
#define TICK_STEP 4

typedef enum { ST_READY, ST_RUN, ST_PAUSED, ST_OVER } st_t;

static snake_t s_snake;
static st_t s_st = ST_READY;
static bool s_inited;
static uint32_t s_best;

static struct {
    lv_obj_t *content;
    lv_obj_t *board;
    lv_obj_t *score;
    lv_obj_t *msg;
    lv_timer_t *timer;
} s_ui;

static uint32_t best_load(void)
{
    uint32_t v = 0;
    nvs_handle_t h;
    if (nvs_open("games", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, "bsnake", &v);
        nvs_close(h);
    }
    return v;
}

static void best_save(uint32_t v)
{
    nvs_handle_t h;
    if (nvs_open("games", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, "bsnake", v);
        nvs_commit(h);
        nvs_close(h);
    }
}

static uint32_t tick_period(void)
{
    uint32_t dec = s_snake.score * TICK_STEP;
    return dec >= TICK_MS - TICK_MIN ? TICK_MIN : TICK_MS - dec;
}

static void render_text(void)
{
    lv_label_set_text_fmt(s_ui.score, "Score %u    Best %u", (unsigned)s_snake.score, (unsigned)s_best);
    switch (s_st) {
    case ST_READY:  lv_label_set_text(s_ui.msg, "Tap to start  \xE2\x80\xA2  swipe to turn"); break;
    case ST_PAUSED: lv_label_set_text(s_ui.msg, "Paused \xE2\x80\xA2 tap to resume"); break;
    case ST_OVER:   lv_label_set_text(s_ui.msg, "Game over \xE2\x80\xA2 tap to play again"); break;
    default:        lv_label_set_text(s_ui.msg, ""); break;
    }
}

static void draw_cell(lv_layer_t *layer, const lv_area_t *b, int x, int y, lv_color_t c, int radius)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.bg_opa = LV_OPA_COVER;
    d.radius = radius;
    lv_area_t a = {
        .x1 = b->x1 + x * CELL + 1,
        .y1 = b->y1 + y * CELL + 1,
        .x2 = b->x1 + x * CELL + CELL - 2,
        .y2 = b->y1 + y * CELL + CELL - 2,
    };
    lv_draw_rect(layer, &d, &a);
}

static void board_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t b;
    lv_obj_get_coords(s_ui.board, &b);
    if (s_snake.fx < SNAKE_W) {
        draw_cell(layer, &b, s_snake.fx, s_snake.fy, THEME_RED, LV_RADIUS_CIRCLE);
    }
    for (int i = s_snake.len - 1; i >= 0; i--) {
        lv_color_t c = i == 0 ? lv_color_hex(0xB8F5C8) : THEME_GREEN;
        draw_cell(layer, &b, s_snake.x[i], s_snake.y[i], c, 3);
    }
}

static void tick_cb(lv_timer_t *t)
{
    if (s_st != ST_RUN) {
        return;
    }
    uint32_t before = s_snake.score;
    snake_step(&s_snake, esp_random());
    if (s_snake.dead) {
        s_st = ST_OVER;
        if (s_snake.score > s_best) {
            s_best = s_snake.score;
            best_save(s_best);
        }
        render_text();
    } else if (s_snake.score != before) {
        lv_timer_set_period(t, tick_period());
        render_text();
    }
    lv_obj_invalidate(s_ui.board);
}

static void board_click_cb(lv_event_t *e)
{
    (void)e;
    if (s_st == ST_OVER || s_st == ST_READY) {
        if (s_st == ST_OVER) {
            snake_new(&s_snake, esp_random());
        }
        s_st = ST_RUN;
        lv_timer_set_period(s_ui.timer, tick_period());
    } else if (s_st == ST_PAUSED) {
        s_st = ST_RUN;
    } else {
        s_st = ST_PAUSED;
    }
    render_text();
    lv_obj_invalidate(s_ui.board);
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    switch (lv_indev_get_gesture_dir(indev)) {
    case LV_DIR_TOP:    snake_turn(&s_snake, 0); break;
    case LV_DIR_RIGHT:  snake_turn(&s_snake, 1); break;
    case LV_DIR_BOTTOM: snake_turn(&s_snake, 2); break;
    case LV_DIR_LEFT:   snake_turn(&s_snake, 3); break;
    default: break;
    }
    lv_indev_wait_release(indev);   // không tính là chạm (tạm dừng)
}

static void snake_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    s_best = best_load();
    if (!s_inited) {
        snake_new(&s_snake, esp_random());
        s_inited = true;
    }
    if (s_st == ST_RUN) {
        s_st = ST_PAUSED;
    }
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.score = lv_label_create(content);
    lv_obj_align(s_ui.score, LV_ALIGN_TOP_MID, 0, 2);

    lv_obj_t *b = lv_obj_create(content);
    s_ui.board = b;
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, BOARD_PX, BOARD_PX);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, BOARD_Y);
    lv_obj_set_style_bg_color(b, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(b, 120, 0);
    lv_obj_set_style_border_color(b, lv_color_white(), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_opa(b, 60, 0);
    lv_obj_set_style_border_post(b, true, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | APP_MGR_NO_BACK_GESTURE);
    lv_obj_add_event_cb(b, board_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(b, board_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(b, gesture_cb, LV_EVENT_GESTURE, NULL);

    s_ui.msg = lv_label_create(content);
    lv_obj_set_style_text_font(s_ui.msg, &font_vi_12, 0);
    lv_obj_set_style_text_opa(s_ui.msg, LV_OPA_70, 0);
    lv_obj_align(s_ui.msg, LV_ALIGN_TOP_MID, 0, BOARD_Y + BOARD_PX + 4);

    s_ui.timer = lv_timer_create(tick_cb, tick_period(), NULL);
    render_text();
}

static void snake_destroy(void)
{
    if (s_ui.timer) {
        lv_timer_delete(s_ui.timer);
    }
    if (s_st == ST_RUN) {
        s_st = ST_PAUSED;
    }
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_snake = {
    .name = "Snake",
    .icon = "S",
    .color = LV_COLOR_MAKE(0x34, 0xC7, 0x59),
    .create = snake_create,
    .destroy = snake_destroy,
};
