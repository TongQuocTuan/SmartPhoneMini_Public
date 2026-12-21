// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Notes: tối đa 10 ghi chú (mỗi ghi chú ≤ 512 byte kể cả '\0'), lưu qua apps/notes_store: thẻ SD
// (/sdcard/PhoneData/notes/n<slot>.txt), không có thẻ thì NVS (namespace "notes", key n0..n9) và tự
// chuyển lên thẻ khi có thẻ (sys/sdstore).
//
// - Trang gốc: thẻ kính liệt kê ghi chú (dòng đầu = tiêu đề, dòng kế = xem trước), nút "+" kính
//   tròn trên thanh tiêu đề (đủ 10 → DISABLED). Chạm ghi chú / "+" → app_mgr_push_page("Note").
// - Trang soạn: textarea nhiều dòng + lv_keyboard QWERTY; nút thùng rác (đỏ) trên thanh tiêu đề.
//   Phím bàn phím (ẩn) = ẩn bàn phím (textarea giãn ra), chạm textarea = hiện lại; phím OK = xong
//   (quay lại). Ghi chú rỗng không được lưu (như iOS).
// - Lưu khi quay lại: nội dung được chép vào RAM (s_ed.text) mỗi lần VALUE_CHANGED; ghi NVS khi
//   trang soạn bị xoá (LV_EVENT_DELETE của content — sau back/vuốt/OK) hoặc trong destroy() nếu
//   đóng app khi đang soạn. Việc lưu chỉ đọc RAM, không đụng object LVGL đang bị xoá.
//   Danh sách trên trang gốc được cập nhật ngay khi gõ (trang gốc nằm dưới, bị ẩn) nên khi trượt
//   về đã đúng tiêu đề.
// - Vòng đời: handler LV_EVENT_DELETE chỉ xoá struct khi đúng object (mở lại app trong lúc
//   hiệu ứng đóng); destroy() lưu bản đang soạn rồi xoá mọi con trỏ. Không có lv_timer.
#include "apps/apps.h"
#include "ui/vi_ime.h"
#include "ui/font_vi.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "apps/notes_store.h"
#include "sys/sdstore.h"
#include "ui/i18n.h"
#include "ui/theme.h"

// LVGL 9.3 đổi tên enum long mode (9.2: LV_LABEL_LONG_DOT)
#if (LVGL_VERSION_MAJOR > 9) || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
#define LBL_DOTS  LV_LABEL_LONG_MODE_DOTS
#else
#define LBL_DOTS  LV_LABEL_LONG_DOT
#endif

#define SNIP_MAX        48              // bản chụp tiêu đề / xem trước trong RAM
#define ROW_H           52
#define TOOL_BTN        34
#define KB_H            144
#define PAD             8

static const char *TAG = "notes";

// ---------- Mô hình (RAM) ----------
static bool s_used[NOTES_MAX];
static char s_title[NOTES_MAX][SNIP_MAX];
static char s_preview[NOTES_MAX][SNIP_MAX];
static char s_buf[NOTE_BYTES];          // bộ đệm đọc (tránh dùng stack task LVGL)

// ---------- UI ----------
static struct {
    lv_obj_t *content;
    lv_obj_t *plus;
    lv_obj_t *card;
    lv_obj_t *empty;
    lv_obj_t *count;
    lv_obj_t *row_title[NOTES_MAX];
    lv_obj_t *row_prev[NOTES_MAX];
} s_list;

static struct {
    lv_obj_t *content;
    lv_obj_t *ta;
    lv_obj_t *kb;
    int32_t h;                          // chiều cao content
    int slot;
    bool deleted;                       // đã bấm thùng rác → không lưu
    char text[NOTE_BYTES];
} s_ed;

static void list_rebuild(void);
static void notes_refresh_async(void *arg);

// =====================================================================
// Lưu trữ (notes_store: thẻ trước, NVS dự phòng)
// =====================================================================

static bool note_load(int slot, char *buf, size_t cap)
{
    return notes_store_load(slot, buf, cap);
}

static bool is_blank(const char *s)
{
    for (; *s; s++) {
        if (!isspace((unsigned char)*s)) {
            return false;
        }
    }
    return true;
}

// Lưu (hoặc xoá nếu rỗng/del). Trả về true nếu ghi chú còn tồn tại sau thao tác.
static bool note_store(int slot, const char *text, bool del)
{
    bool keep = !del && !is_blank(text);
    bool ok = keep ? notes_store_save(slot, text, NULL) : notes_store_delete(slot);
    if (!ok) {
        ESP_LOGE(TAG, "%s n%d failed", keep ? "save" : "delete", slot);
    }
    return keep;
}

// =====================================================================
// Tiêu đề / xem trước
// =====================================================================

// Chép dòng không rỗng đầu tiên từ *p vào out, đẩy *p qua dòng đó.
static void next_line(const char **p, char *out, size_t cap)
{
    const char *s = *p;
    while (*s == '\n' || *s == '\r' || *s == ' ' || *s == '\t') {
        s++;
    }
    size_t n = 0;
    while (*s && *s != '\n' && *s != '\r') {
        if (n + 1 < cap) {
            out[n++] = *s;
        }
        s++;
    }
    out[n] = '\0';
    *p = s;
}

static void derive(int slot, const char *text)
{
    const char *p = text;
    next_line(&p, s_title[slot], SNIP_MAX);
    next_line(&p, s_preview[slot], SNIP_MAX);
}

static int free_slot(void)
{
    uint16_t busy = 0;
    for (int i = 0; i < NOTES_MAX; i++) {
        busy |= s_used[i] ? (uint16_t)(1u << i) : 0;
    }
    return notes_store_free_slot(busy);   // tránh cả slot đang nằm trên thẻ vắng mặt
}

// =====================================================================
// Trang soạn
// =====================================================================

// Ghi bản đang soạn (chỉ đọc RAM), cập nhật mô hình.
static void ed_commit(void)
{
    int slot = s_ed.slot;
    if (slot < 0 || slot >= NOTES_MAX) {
        return;
    }
    bool keep = note_store(slot, s_ed.text, s_ed.deleted);
    s_used[slot] = keep;
    if (keep) {
        derive(slot, s_ed.text);
    }
}

static void ed_deleted_cb(lv_event_t *e)
{
    if (s_ed.content != lv_event_get_target(e)) {
        return;                         // đã lưu trong destroy() hoặc là trang cũ
    }
    ed_commit();
    memset(&s_ed, 0, sizeof(s_ed));
    s_ed.slot = -1;
    list_rebuild();                     // no-op nếu trang gốc không còn
}

// Trang soạn đang ở trên cùng và không trong hiệu ứng?
static bool ed_active(void)
{
    if (!s_ed.content) {
        return false;
    }
    lv_obj_t *page = lv_obj_get_parent(s_ed.content);
    return page && lv_anim_get(page, NULL) == NULL && !lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN);
}

static void ed_show_kb(bool show)
{
    if (!s_ed.kb) {
        return;
    }
    if (show) {
        lv_obj_remove_flag(s_ed.kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_height(s_ed.ta, s_ed.h - KB_H - 2 * PAD);
    } else {
        lv_obj_add_flag(s_ed.kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_height(s_ed.ta, s_ed.h - 2 * PAD);
    }
}

static void ta_changed_cb(lv_event_t *e)
{
    (void)e;
    if (!s_ed.ta) {
        return;
    }
    snprintf(s_ed.text, sizeof(s_ed.text), "%s", lv_textarea_get_text(s_ed.ta));
    int slot = s_ed.slot;
    bool had_row = s_list.row_title[slot] != NULL;
    derive(slot, s_ed.text);
    s_used[slot] = !is_blank(s_ed.text);   // tạm (RAM) để danh sách phía dưới hiện đúng
    if (had_row && s_used[slot]) {
        i18n_label_raw(s_list.row_title[slot], s_title[slot]);   // chu cua nguoi dung: khong dich
        if (s_preview[slot][0]) {
            i18n_label_raw(s_list.row_prev[slot], s_preview[slot]);
        } else {
            lv_label_set_text(s_list.row_prev[slot], "No additional text");
        }
    } else if (had_row != s_used[slot]) {
        list_rebuild();                    // ghi chú mới xuất hiện / bị xoá trắng
    }
}

static void ta_clicked_cb(lv_event_t *e)
{
    (void)e;
    if (s_ed.kb && lv_obj_has_flag(s_ed.kb, LV_OBJ_FLAG_HIDDEN)) {
        ed_show_kb(true);
    }
}

static void kb_cancel_cb(lv_event_t *e)
{
    (void)e;
    ed_show_kb(false);                  // phím "ẩn bàn phím"
}

static void kb_ready_cb(lv_event_t *e)
{
    (void)e;
    if (ed_active()) {
        app_mgr_pop_page();             // OK = xong → lưu khi trang bị xoá
    }
}

static void trash_cb(lv_event_t *e)
{
    (void)e;
    if (!ed_active()) {
        return;
    }
    s_ed.deleted = true;
    s_used[s_ed.slot] = false;          // bỏ khỏi danh sách ngay (xoá NVS khi trang bị xoá)
    list_rebuild();
    app_mgr_pop_page();
}

static void style_keyboard(lv_obj_t *kb)
{
    lv_obj_set_style_bg_color(kb, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_40, 0);
    lv_obj_set_style_border_side(kb, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(kb, 1, 0);
    lv_obj_set_style_border_color(kb, lv_color_white(), 0);
    lv_obj_set_style_border_opa(kb, LV_OPA_40, 0);
    lv_obj_set_style_radius(kb, 0, 0);
    lv_obj_set_style_pad_all(kb, 4, 0);
    lv_obj_set_style_pad_row(kb, 5, 0);
    lv_obj_set_style_pad_column(kb, 3, 0);

    static const lv_state_t states[] = {LV_STATE_DEFAULT, LV_STATE_CHECKED};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        lv_style_selector_t sel = LV_PART_ITEMS | states[i];
        lv_obj_set_style_radius(kb, 6, sel);
        lv_obj_set_style_border_width(kb, 0, sel);
        lv_obj_set_style_shadow_width(kb, 0, sel);
        lv_obj_set_style_bg_color(kb, lv_color_white(), sel);
        lv_obj_set_style_text_color(kb, lv_color_white(), sel);
        lv_obj_set_style_text_font(kb, &font_vi_14, sel);
    }
    lv_obj_set_style_bg_opa(kb, 70, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, 35, LV_PART_ITEMS | LV_STATE_CHECKED);   // phím chức năng
    lv_obj_set_style_bg_opa(kb, 150, LV_PART_ITEMS | LV_STATE_PRESSED);
}

// Nút kính tròn đặt trên thanh tiêu đề của trang (con của trang, căn phải, ngay trên content).
static lv_obj_t *make_title_button(lv_obj_t *content, const char *sym, lv_color_t color, lv_event_cb_t cb)
{
    lv_obj_t *page = lv_obj_get_parent(content);
    lv_obj_t *b = lv_obj_create(page);
    lv_obj_remove_style_all(b);
    theme_apply_glass_button(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(b, TOOL_BTN, TOOL_BTN);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    // Thanh tiêu đề cao 44 px ngay trên content; nút 34 px → cách đáy thanh 5 px
    lv_obj_align_to(b, content, LV_ALIGN_OUT_TOP_RIGHT, -PAD, -(44 - TOOL_BTN) / 2);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_center(l);
    return b;
}

static void open_editor(int slot, bool is_new)
{
    if (slot < 0 || slot >= NOTES_MAX) {
        return;
    }
    // Ghi chú cũ không đọc được (thẻ vừa bị rút): không mở trình soạn rỗng (lưu sẽ ghi đè slot),
    // làm mới danh sách sau sự kiện CLICKED hiện tại.
    if (!is_new && !note_load(slot, s_buf, sizeof(s_buf))) {
        lv_async_call(notes_refresh_async, NULL);
        return;
    }
    // Trang soạn trước còn đang trượt ra (pop chưa xong): handler DELETE của nó sẽ thấy
    // s_ed.content khác và bỏ qua → lưu ngay tại đây (chỉ đọc bản sao RAM), như destroy().
    // Không list_rebuild() ở đây: ta có thể đang ở trong sự kiện CLICKED của chính một dòng
    // danh sách (xoá nó lúc này là không an toàn); danh sách dựng lại khi trang mới đóng.
    if (s_ed.content) {
        ed_commit();
        s_ed.content = NULL;
    }
    lv_obj_t *content = app_mgr_push_page("Note");
    if (!content) {
        return;
    }
    memset(&s_ed, 0, sizeof(s_ed));
    s_ed.content = content;
    s_ed.slot = slot;
    if (!is_new) {
        memcpy(s_ed.text, s_buf, sizeof(s_ed.text));   // đã đọc ở trên
    }
    lv_obj_add_event_cb(content, ed_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(content);
    s_ed.h = lv_obj_get_content_height(content);

    make_title_button(content, LV_SYMBOL_TRASH, THEME_RED, trash_cb);

    lv_obj_t *ta = lv_textarea_create(content);
    s_ed.ta = ta;
    lv_obj_remove_style_all(ta);
    theme_apply_glass(ta);
    lv_obj_set_style_radius(ta, 16, 0);
    lv_obj_set_style_pad_all(ta, 10, 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_text_font(ta, &font_vi_14, 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_opa(ta, LV_OPA_50, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(ta, THEME_ACCENT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_scrollbar_mode(ta, LV_SCROLLBAR_MODE_OFF);
    lv_textarea_set_one_line(ta, false);
    lv_textarea_set_max_length(ta, NOTE_BYTES - 1);
    lv_textarea_set_placeholder_text(ta, "Start typing...");
    lv_textarea_set_text(ta, s_ed.text);
    lv_textarea_set_cursor_pos(ta, LV_TEXTAREA_CURSOR_LAST);
    lv_obj_set_width(ta, THEME_SCREEN_W - 2 * PAD);
    lv_obj_set_pos(ta, PAD, PAD);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);   // hiện con trỏ
    lv_obj_add_event_cb(ta, ta_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(ta, ta_clicked_cb, LV_EVENT_CLICKED, NULL);

    // Bàn phím trên content của trang: trượt cùng trang và bị xoá cùng trang.
    lv_obj_t *kb = lv_keyboard_create(content);
    s_ed.kb = kb;
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(kb, true);
    lv_keyboard_set_textarea(kb, ta);
    lv_obj_set_size(kb, THEME_SCREEN_W, KB_H);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    style_keyboard(kb);
    vi_ime_attach(kb);   // nut VI/EN + go Telex
    lv_obj_add_event_cb(kb, kb_cancel_cb, LV_EVENT_CANCEL, NULL);
    lv_obj_add_event_cb(kb, kb_ready_cb, LV_EVENT_READY, NULL);

    // Ghi chú cũ: mở ở chế độ đọc (bàn phím ẩn); ghi chú mới: gõ ngay.
    ed_show_kb(is_new);
}

// =====================================================================
// Trang gốc (danh sách)
// =====================================================================

static void row_cb(lv_event_t *e)
{
    open_editor((int)(intptr_t)lv_event_get_user_data(e), false);
}

static void plus_cb(lv_event_t *e)
{
    (void)e;
    int slot = free_slot();
    if (slot >= 0) {
        open_editor(slot, true);
    }
}

static void list_rebuild(void)
{
    if (!s_list.card) {
        return;
    }
    lv_obj_clean(s_list.card);
    memset(s_list.row_title, 0, sizeof(s_list.row_title));
    memset(s_list.row_prev, 0, sizeof(s_list.row_prev));

    int n = 0;
    for (int i = 0; i < NOTES_MAX; i++) {
        if (!s_used[i]) {
            continue;
        }
        lv_obj_t *row = lv_obj_create(s_list.card);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), ROW_H);
        lv_obj_set_style_pad_hor(row, 14, 0);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_STATE_PRESSED);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        if (n > 0) {
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_color(row, lv_color_white(), 0);
            lv_obj_set_style_border_opa(row, LV_OPA_20, 0);
        }

        lv_obj_t *t = lv_label_create(row);
        i18n_label_raw(t, s_title[i]);   // chu cua nguoi dung: khong dich
        lv_label_set_long_mode(t, LBL_DOTS);
        lv_obj_set_size(t, LV_PCT(100), 18);      // 1 dòng → "..."
        lv_obj_set_style_text_color(t, lv_color_white(), 0);
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, 0, 8);
        s_list.row_title[i] = t;

        lv_obj_t *p = lv_label_create(row);
        if (s_preview[i][0]) {
            i18n_label_raw(p, s_preview[i]);
        } else {
            lv_label_set_text(p, "No additional text");
        }
        lv_label_set_long_mode(p, LBL_DOTS);
        lv_obj_set_size(p, LV_PCT(100), 18);
        lv_obj_set_style_text_color(p, lv_color_white(), 0);
        lv_obj_set_style_text_opa(p, LV_OPA_60, 0);
        lv_obj_align(p, LV_ALIGN_TOP_LEFT, 0, 27);
        s_list.row_prev[i] = p;
        n++;
    }

    if (n == 0) {
        lv_obj_add_flag(s_list.card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_list.empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_list.card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_list.empty, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text_fmt(s_list.count, n == 1 ? "%d Note" : "%d Notes", n);
    if (n >= NOTES_MAX) {
        lv_obj_add_state(s_list.plus, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_list.plus, LV_STATE_DISABLED);
    }
}

static void list_deleted_cb(lv_event_t *e)
{
    if (s_list.content == lv_event_get_target(e)) {
        memset(&s_list, 0, sizeof(s_list));
    }
}

// Đọc tiêu đề (thẻ + NVS; chỉ đọc slot đang có)
static void model_load(void)
{
    uint16_t m = notes_store_list();
    for (int i = 0; i < NOTES_MAX; i++) {
        s_used[i] = (m & (1u << i)) && note_load(i, s_buf, sizeof(s_buf)) && !is_blank(s_buf);
        if (s_used[i]) {
            derive(i, s_buf);
        }
    }
}

// Sau khi chuyển lên thẻ / cắm-rút thẻ (ngữ cảnh LVGL): làm mới danh sách nếu không đang soạn.
static void notes_refresh(void)
{
    if (!s_list.content || s_ed.content) {
        return;
    }
    model_load();
    list_rebuild();
}

static void notes_refresh_async(void *arg)
{
    (void)arg;
    notes_refresh();
}

static void notes_create(lv_obj_t *content)
{
    memset(&s_list, 0, sizeof(s_list));
    memset(&s_ed, 0, sizeof(s_ed));
    s_ed.slot = -1;
    model_load();
    sdstore_add_watcher(notes_refresh);

    s_list.content = content;
    lv_obj_add_event_cb(content, list_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(content, PAD, 0);
    lv_obj_set_style_pad_top(content, 4, 0);
    lv_obj_set_style_pad_bottom(content, 12, 0);
    lv_obj_set_style_pad_row(content, 8, 0);

    s_list.plus = make_title_button(content, LV_SYMBOL_PLUS, THEME_ORANGE, plus_cb);

    s_list.card = lv_obj_create(content);
    lv_obj_remove_style_all(s_list.card);
    theme_apply_glass(s_list.card);
    lv_obj_set_style_radius(s_list.card, 18, 0);
    lv_obj_set_size(s_list.card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_list.card, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(s_list.card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    s_list.empty = lv_label_create(content);
    lv_label_set_text(s_list.empty, "No Notes\n\nTap " LV_SYMBOL_PLUS " to create one");
    lv_obj_set_style_text_align(s_list.empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_list.empty, lv_color_white(), 0);
    lv_obj_set_style_text_opa(s_list.empty, LV_OPA_70, 0);
    lv_obj_set_style_pad_top(s_list.empty, 60, 0);

    s_list.count = lv_label_create(content);
    lv_label_set_text(s_list.count, "");
    lv_obj_set_style_text_color(s_list.count, lv_color_white(), 0);
    lv_obj_set_style_text_opa(s_list.count, LV_OPA_60, 0);

    list_rebuild();
}

static void notes_destroy(void)
{
    sdstore_remove_watcher(notes_refresh);
    // Đóng app khi đang soạn: lưu ngay (object còn sống nhưng ta chỉ đọc bản sao RAM).
    if (s_ed.content) {
        ed_commit();
    }
    memset(&s_ed, 0, sizeof(s_ed));
    s_ed.slot = -1;
    memset(&s_list, 0, sizeof(s_list));
}

const app_desc_t app_notes = {
    .name = "Notes",
    .icon = LV_SYMBOL_EDIT,
    .color = LV_COLOR_MAKE(0xFF, 0xD6, 0x0A),
    .create = notes_create,
    .destroy = notes_destroy,
};
