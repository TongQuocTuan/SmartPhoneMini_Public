// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Sketch: vẽ tay, lưu bản vẽ qua sketch_store (tối đa 8): thẻ SD /sdcard/PhoneData/sketch, không có
// thẻ thì /data (tự chuyển lên thẻ khi có thẻ, sys/sdstore).
// - Trang gốc: danh sách "Sketch N" + nút "+" trên thanh tiêu đề. Storage lỗi → "Storage unavailable"
//   (vẫn vẽ được nhưng không lưu).
// - Trang vẽ: lv_canvas 240x208 RGB565 (buffer PSRAM) + thanh công cụ 48 px: 6 màu, cỡ bút 3/8 px,
//   tẩy (màu nền trắng), xoá hết. Nét = nối các điểm PRESSING liên tiếp bằng lv_draw_line đầu tròn.
//   Canvas mang cờ APP_MGR_NO_BACK_GESTURE (kéo từ mép trái là nét vẽ). Thùng rác trên tiêu đề = xoá.
// - Lưu khi rời trang (LV_EVENT_DELETE của content) bằng một task nền: task nhận luôn buffer
//   (không chép), ghi ~100 KB xuống thẻ / SPIFFS rồi giải phóng → hiệu ứng quay lại không bị khựng.
//   Task có stack RAM nội (ghi flash tắt cache → stack không được nằm trong PSRAM).
#include "apps/apps.h"

#include <stdio.h>
#include <string.h>
#include "apps/sketch_store.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys/sdstore.h"
#include "sys/storage.h"
#include "ui/kit.h"
#include "ui/theme.h"

static const char *TAG = "sketch";

#define TOOL_H      48
#define DOT_D       20
#define TOOL_BTN_D  28
#define PEN_SMALL   3
#define PEN_LARGE   8
#define BG_COLOR    0xFFFFFF

static const uint32_t k_colors[6] = {0xFFFFFF, 0x1C1C1E, 0xFF453A, 0xFF9F0A, 0x30D158, 0x0A84FF};

// Trang gốc
static struct {
    lv_obj_t *content;
    lv_obj_t *card;
    lv_obj_t *empty;
    lv_obj_t *plus;
} s_root;

// Trang vẽ
static struct {
    lv_obj_t *content;
    lv_obj_t *canvas;
    uint16_t *buf;
    int id;                // -1 = không lưu được
    bool dirty;
    bool discard;
    int color;             // chỉ số k_colors; -1 = tẩy
    int pen;
    lv_point_t last;
    lv_obj_t *dots[6];
    lv_obj_t *size_btn;
    lv_obj_t *size_dot;
    lv_obj_t *eraser;
} s_ed;

static volatile int s_saving_id = -1;

static void root_rebuild(void);

// ---------- Lưu nền ----------

typedef struct {
    int id;
    uint16_t *buf;
} save_job_t;

static void root_rebuild_async(void *arg)
{
    (void)arg;
    root_rebuild();
}

static void save_task(void *arg)
{
    save_job_t *job = (save_job_t *)arg;
    esp_err_t err = sketch_save(job->id, job->buf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "lưu sk%d lỗi: %s", job->id, esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "saved sk%d", job->id);
    }
    heap_caps_free(job->buf);
    free(job);
    s_saving_id = -1;
    if (lvgl_port_lock(0)) {
        lv_async_call(root_rebuild_async, NULL);
        lvgl_port_unlock();
    }
    vTaskDelete(NULL);
}

static void wait_saving(int id)
{
    // Mở lại đúng bản vẽ đang ghi: chờ ghi xong (task không cần khoá LVGL tới khi đã xong)
    for (int i = 0; i < 100 && s_saving_id == id && id >= 0; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// ---------- Vẽ ----------

static lv_color_t pen_color(void)
{
    return lv_color_hex(s_ed.color < 0 ? BG_COLOR : k_colors[s_ed.color]);
}

static void draw_segment(lv_point_t a, lv_point_t b)
{
    lv_layer_t layer;
    lv_canvas_init_layer(s_ed.canvas, &layer);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = pen_color();
    d.width = s_ed.color < 0 ? PEN_LARGE * 2 : s_ed.pen;
    d.round_start = 1;
    d.round_end = 1;
    d.p1.x = a.x;
    d.p1.y = a.y;
    d.p2.x = b.x;
    d.p2.y = b.y;
    lv_draw_line(&layer, &d);
    lv_canvas_finish_layer(s_ed.canvas, &layer);
    s_ed.dirty = true;
}

static lv_point_t canvas_point(void)
{
    lv_point_t p = {0, 0};
    lv_indev_t *indev = lv_indev_active();
    if (indev) {
        lv_indev_get_point(indev, &p);
    }
    lv_area_t c;
    lv_obj_get_coords(s_ed.canvas, &c);
    p.x -= c.x1;
    p.y -= c.y1;
    return p;
}

static void canvas_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p = canvas_point();
    if (code == LV_EVENT_PRESSED) {
        s_ed.last = p;
        draw_segment(p, p);
    } else if (code == LV_EVENT_PRESSING) {
        if (p.x != s_ed.last.x || p.y != s_ed.last.y) {
            draw_segment(s_ed.last, p);
            s_ed.last = p;
        }
    }
}

static void tools_render(void)
{
    for (int i = 0; i < 6; i++) {
        bool sel = i == s_ed.color;
        lv_obj_set_style_border_width(s_ed.dots[i], sel ? 3 : 1, 0);
        lv_obj_set_style_border_opa(s_ed.dots[i], sel ? LV_OPA_COVER : LV_OPA_50, 0);
    }
    int d = s_ed.pen == PEN_SMALL ? 6 : 14;
    lv_obj_set_size(s_ed.size_dot, d, d);
    lv_obj_center(s_ed.size_dot);
    lv_obj_set_style_bg_color(s_ed.eraser, s_ed.color < 0 ? THEME_ACCENT : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_ed.eraser, s_ed.color < 0 ? LV_OPA_COVER : 64, 0);
}

static void dot_cb(lv_event_t *e)
{
    s_ed.color = (int)(intptr_t)lv_event_get_user_data(e);
    tools_render();
}

static void size_cb(lv_event_t *e)
{
    (void)e;
    s_ed.pen = s_ed.pen == PEN_SMALL ? PEN_LARGE : PEN_SMALL;
    if (s_ed.color < 0) {
        s_ed.color = 1;
    }
    tools_render();
}

static void eraser_cb(lv_event_t *e)
{
    (void)e;
    s_ed.color = s_ed.color < 0 ? 1 : -1;
    tools_render();
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    lv_canvas_fill_bg(s_ed.canvas, lv_color_hex(BG_COLOR), LV_OPA_COVER);
    s_ed.dirty = true;
}

static void trash_cb(lv_event_t *e)
{
    (void)e;
    if (s_ed.id >= 0) {
        sketch_delete(s_ed.id);
    }
    s_ed.discard = true;
    app_mgr_pop_page();
    lv_async_call(root_rebuild_async, NULL);
}

static void ed_deleted_cb(lv_event_t *e)
{
    if (s_ed.content != lv_event_get_target(e)) {
        return;
    }
    uint16_t *buf = s_ed.buf;
    bool save = s_ed.dirty && !s_ed.discard && s_ed.id >= 0 && buf;
    int id = s_ed.id;
    memset(&s_ed, 0, sizeof(s_ed));
    if (!save) {
        heap_caps_free(buf);
        return;
    }
    save_job_t *job = malloc(sizeof(*job));
    if (job) {
        job->id = id;
        job->buf = buf;
        s_saving_id = id;
        if (xTaskCreatePinnedToCore(save_task, "sk_save", 4096, job, 3, NULL, 0) == pdPASS) {
            return;
        }
        s_saving_id = -1;
        free(job);
    }
    // Không tạo được task: ghi đồng bộ
    sketch_save(id, buf);
    heap_caps_free(buf);
}

static lv_obj_t *tool_button(lv_obj_t *bar, const char *sym, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(bar);
    lv_obj_remove_style_all(b);
    theme_apply_glass_button(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(b, TOOL_BTN_D, TOOL_BTN_D);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 4);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    if (sym) {
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, sym);
        lv_obj_center(l);
    }
    return b;
}

static void open_canvas(int id, bool load)
{
    uint16_t *buf = heap_caps_malloc(SKETCH_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        ESP_LOGE(TAG, "hết PSRAM cho canvas");
        return;
    }
    if (load) {
        wait_saving(id);
        if (sketch_load(id, buf) != ESP_OK) {
            // Thẻ vừa bị rút / file hỏng: không mở canvas trắng (lưu sẽ ghi đè id này)
            heap_caps_free(buf);
            lv_async_call(root_rebuild_async, NULL);
            return;
        }
    }
    lv_obj_t *content = app_mgr_push_page(id >= 0 ? "Sketch" : "Sketch (unsaved)");
    if (!content) {
        heap_caps_free(buf);
        return;
    }
    memset(&s_ed, 0, sizeof(s_ed));
    s_ed.content = content;
    s_ed.buf = buf;
    s_ed.id = id;
    s_ed.color = 1;
    s_ed.pen = PEN_SMALL;
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(content, ed_deleted_cb, LV_EVENT_DELETE, NULL);

    kit_title_button(content, LV_SYMBOL_TRASH, THEME_RED, trash_cb, NULL);

    lv_obj_t *cv = lv_canvas_create(content);
    s_ed.canvas = cv;
    lv_canvas_set_buffer(cv, buf, SKETCH_W, SKETCH_H, LV_COLOR_FORMAT_RGB565);
    if (!load) {
        lv_canvas_fill_bg(cv, lv_color_hex(BG_COLOR), LV_OPA_COVER);
    }
    lv_obj_set_pos(cv, 0, 0);
    lv_obj_add_flag(cv, LV_OBJ_FLAG_CLICKABLE | APP_MGR_NO_BACK_GESTURE);
    lv_obj_remove_flag(cv, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(cv, canvas_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(cv, canvas_cb, LV_EVENT_PRESSING, NULL);

    lv_obj_t *bar = lv_obj_create(content);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, THEME_SCREEN_W, TOOL_H);
    lv_obj_set_pos(bar, 0, SKETCH_H);
    lv_obj_set_style_bg_color(bar, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_40, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < 6; i++) {
        lv_obj_t *d = lv_obj_create(bar);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, DOT_D, DOT_D);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(k_colors[i]), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(d, lv_color_white(), 0);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(d, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(d, 5);
        lv_obj_add_event_cb(d, dot_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_ed.dots[i] = d;
    }
    s_ed.size_btn = tool_button(bar, NULL, size_cb);
    s_ed.size_dot = lv_obj_create(s_ed.size_btn);
    lv_obj_remove_style_all(s_ed.size_dot);
    lv_obj_set_style_radius(s_ed.size_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ed.size_dot, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_ed.size_dot, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_ed.size_dot, LV_OBJ_FLAG_CLICKABLE);
    s_ed.eraser = tool_button(bar, LV_SYMBOL_BACKSPACE, eraser_cb);
    tool_button(bar, LV_SYMBOL_REFRESH, clear_cb);
    tools_render();
}

// ---------- Trang gốc ----------

static void row_cb(lv_event_t *e)
{
    open_canvas((int)(intptr_t)lv_event_get_user_data(e), true);
}

static void plus_cb(lv_event_t *e)
{
    (void)e;
    if (!sketch_can_save()) {
        open_canvas(-1, false);   // vẽ được, không lưu
        return;
    }
    int id = sketch_new_id();
    if (id >= 0) {
        open_canvas(id, false);
    }
}

static void root_rebuild(void)
{
    if (!s_root.card) {
        return;
    }
    lv_obj_clean(s_root.card);
    int ids[SKETCH_MAX];
    int n = sketch_list(ids, SKETCH_MAX);
    for (int i = 0; i < n; i++) {
        lv_obj_t *row = lv_obj_create(s_root.card);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 44);
        lv_obj_set_style_pad_hor(row, 14, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_STATE_PRESSED);
        if (i > 0) {
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_color(row, lv_color_white(), 0);
            lv_obj_set_style_border_opa(row, LV_OPA_20, 0);
        }
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)ids[i]);
        lv_obj_t *ic = lv_label_create(row);
        lv_label_set_text(ic, LV_SYMBOL_IMAGE);
        lv_obj_set_style_text_color(ic, lv_color_hex(0x5E5CE6), 0);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *l = lv_label_create(row);
        lv_label_set_text_fmt(l, "Sketch %d", ids[i] + 1);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 28, 0);
        lv_obj_t *chev = lv_label_create(row);
        lv_label_set_text(chev, LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_opa(chev, LV_OPA_50, 0);
        lv_obj_align(chev, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (n == 0) {
        lv_obj_add_flag(s_root.card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_root.empty, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_root.empty, sketch_can_save() ? "No Sketches\n\nTap " LV_SYMBOL_PLUS " to draw"
                                                        : "Storage unavailable\n\nDrawings won't be saved");
    } else {
        lv_obj_remove_flag(s_root.card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_root.empty, LV_OBJ_FLAG_HIDDEN);
    }
    if (sketch_can_save() && n >= SKETCH_MAX) {
        lv_obj_add_state(s_root.plus, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_root.plus, LV_STATE_DISABLED);
    }
}

static void sketch_create(lv_obj_t *content)
{
    memset(&s_root, 0, sizeof(s_root));
    s_root.content = content;
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(content, 8, 0);
    lv_obj_set_style_pad_top(content, 4, 0);
    s_root.plus = kit_title_button(content, LV_SYMBOL_PLUS, THEME_ORANGE, plus_cb, NULL);
    s_root.card = kit_card(content);
    s_root.empty = lv_label_create(content);
    lv_obj_set_style_text_align(s_root.empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_opa(s_root.empty, LV_OPA_70, 0);
    lv_obj_set_style_pad_top(s_root.empty, 60, 0);
    sdstore_add_watcher(root_rebuild);   // chuyển lên thẻ / cắm-rút thẻ -> làm mới danh sách
    root_rebuild();
}

static void sketch_destroy(void)
{
    sdstore_remove_watcher(root_rebuild);
    // Trang vẽ (nếu đang mở) tự lưu trong ed_deleted_cb khi screen bị xoá.
    memset(&s_root, 0, sizeof(s_root));
}

const app_desc_t app_sketch = {
    .name = "Sketch",
    .icon = LV_SYMBOL_EDIT,
    .color = LV_COLOR_MAKE(0x5E, 0x5C, 0xE6),
    .create = sketch_create,
    .destroy = sketch_destroy,
};
