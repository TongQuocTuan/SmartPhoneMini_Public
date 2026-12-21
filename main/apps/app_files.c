// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Files: duyet the nho (/sdcard) va bo nho trong (/data), doi ten / xoa / thu muc moi, cai game JAR.
//
// - Man goc: the kinh "SD Card" (dung luong doc 1 lan o task rieng, khong chan LVGL) + "Internal".
// - Moi trang con (thu muc / cai dat / thong tin / nhap ten) la mot muc trong ngan xep s_pg[],
//   song song voi ngan xep trang cua app_mgr; hook on_pop giai phong muc tren cung.
// - /data la SPIFFS phang: khong co thu muc that, khong co "New Folder".
// - Tac vu cham (doc JAR, cai dat) chay o lv_timer mot lan sau khi da hien spinner / "Installing...".
// - Listener the nho + timer duoc go trong destroy(); moi callback tre deu kiem tra app con mo.
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "apps/photo_util.h"
#include "sys/fsutil.h"
#include "sys/jar.h"
#include "sys/media.h"
#include "sys/sdcard.h"
#include "sys/storage.h"
#include "ui/kit.h"
#include "ui/notify.h"
#include "ui/theme.h"

#if (LVGL_VERSION_MAJOR > 9) || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
#define LBL_DOTS  LV_LABEL_LONG_MODE_DOTS
#define LBL_WRAP  LV_LABEL_LONG_MODE_WRAP
#else
#define LBL_DOTS  LV_LABEL_LONG_DOT
#define LBL_WRAP  LV_LABEL_LONG_WRAP
#endif

#define LIST_MAX     300
#define PATH_LEN     300
#define ROW_H        40
#define KB_H         144
#define ICON_PNG_MAX (128 * 1024)

static const char *TAG = "files";

// Co trong LVGL nhung khong nam o header cong khai.
void lv_image_cache_drop(const void *src);

typedef enum { PK_ROOT, PK_DIR, PK_INSTALL, PK_INFO, PK_NAME } pk_t;

typedef struct {
    pk_t kind;
    lv_obj_t *content;
    char path[PATH_LEN];     // thu muc (PK_DIR), file (INSTALL/INFO/rename), thu muc cha (New Folder)
    fs_entry_t *list;        // PK_DIR (PSRAM)
    int n;
    lv_obj_t *ta;            // PK_NAME
    lv_obj_t *status;        // PK_NAME / PK_INSTALL
    bool rename;             // PK_NAME
} fpage_t;

// RAM noi rat it: s_pg va bo dem icon cap phat 1 lan o PSRAM, khong giai phong (icon con duoc ve
// trong anh chup chuyen canh sau destroy()).
static fpage_t *s_pg;
static int s_np;             // so muc dang dung (gom goc), bang do sau ngan xep app_mgr
static bool s_open;

static struct {
    lv_obj_t *sd_card;
    lv_obj_t *sd_sub;
    lv_obj_t *int_sub;
} s_root;

// Dung luong the nho: doc o task rieng
static volatile bool s_info_busy;
static bool s_info_again;
static bool s_info_valid;            // ket qua da co cho lan cam hien tai
static bool s_info_ok;
static uint64_t s_info_total, s_info_free;

// Tam thoi: hop thoai (tam / xac nhan) tren trang hien tai
static lv_obj_t *s_sheet;
static lv_obj_t *s_sheet_owner;      // content cua trang chua sheet
static lv_obj_t *s_sheet_title;
static int s_sel;                    // muc dang chon (nhan giu)

// Viec tre (mot lan)
static lv_timer_t *s_defer;
static void (*s_defer_fn)(void);

// Trang cai game (PSRAM: thuoc tinh phai dat truoc khai bao bien, khong sau dau } cua struct)
typedef struct {
    jar_info_t info;
    bool ok;
    bool has_icon;
    lv_image_dsc_t dsc;
    uint16_t *px;                 // PSRAM, cap phat 1 lan
    lv_obj_t *wait;
    lv_obj_t *btn;
} files_inst_t;
EXT_RAM_BSS_ATTR static files_inst_t s_inst;

static void dir_fill(fpage_t *p);
static void root_build(void);
static void info_start(void);
static void pg_pop_hook(void);

// =====================================================================
// Tien ich
// =====================================================================

static fpage_t *top(void)
{
    return s_np > 0 ? &s_pg[s_np - 1] : NULL;
}

static bool is_sd_path(const char *p)
{
    return strncmp(p, SDCARD_ROOT, strlen(SDCARD_ROOT)) == 0;
}

// Bao ve thao tac file tren /sdcard khoi unmount (the rut). Duong dan /data: khong can giu gi.
static bool io_enter(const char *path)
{
    return !is_sd_path(path) || sdcard_io_begin();
}

static void io_leave(const char *path)
{
    if (is_sd_path(path)) {
        sdcard_io_end();
    }
}

// Noi dir + "/" + name; false (va khong ghi gi) neu khong vua buf -> khong bao gio thao tac tren duong dan bi cat.
static bool join_ok(char *buf, size_t n, const char *dir, const char *name)
{
    size_t dl = strlen(dir);
    size_t need = dl + (dl > 0 && dir[dl - 1] == '/' ? 0 : 1) + strlen(name);
    if (need >= n) {
        notify_post(LV_SYMBOL_WARNING, "Path too long");
        return false;
    }
    fs_join(buf, n, dir, name);
    return true;
}

static const char *base_name(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

static void cancel_defer(void)
{
    if (s_defer) {
        lv_timer_delete(s_defer);
        s_defer = NULL;
    }
    s_defer_fn = NULL;
}

static void defer_tick(lv_timer_t *t)
{
    (void)t;
    void (*fn)(void) = s_defer_fn;
    s_defer = NULL;               // lv_timer tu xoa sau khi het repeat_count
    s_defer_fn = NULL;
    if (fn && s_open) {
        fn();
    }
}

static void defer(void (*fn)(void), uint32_t ms)
{
    cancel_defer();
    s_defer_fn = fn;
    s_defer = lv_timer_create(defer_tick, ms, NULL);
    lv_timer_set_repeat_count(s_defer, 1);
}

static lv_obj_t *label(lv_obj_t *parent, const char *txt, const lv_font_t *font, lv_opa_t opa)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_opa(l, opa, 0);
    return l;
}

// =====================================================================
// Trang (ngan xep song song voi app_mgr)
// =====================================================================

static void sheet_close(void)
{
    if (s_sheet) {
        lv_obj_delete_async(s_sheet);
        s_sheet = NULL;
        s_sheet_title = NULL;
        s_sheet_owner = NULL;
    }
}

static void pg_pop_hook(void)
{
    if (s_np <= 1) {
        return;
    }
    fpage_t *p = &s_pg[--s_np];
    if (s_sheet && s_sheet_owner == p->content) {
        s_sheet = NULL;               // bi xoa cung trang
        s_sheet_title = NULL;
        s_sheet_owner = NULL;
    }
    if (p->kind == PK_INSTALL) {
        s_inst.wait = NULL;
        s_inst.btn = NULL;
    }
    cancel_defer();
    free(p->list);
    memset(p, 0, sizeof(*p));
}

static fpage_t *page_push(pk_t kind, const char *title, const char *path)
{
    if (s_np >= APP_MGR_MAX_PAGES) {
        notify_post(LV_SYMBOL_WARNING, "Folders nested too deep");
        return NULL;
    }
    lv_obj_t *c = app_mgr_push_page_ex(title, pg_pop_hook);
    if (!c) {
        return NULL;
    }
    fpage_t *p = &s_pg[s_np++];
    memset(p, 0, sizeof(*p));
    p->kind = kind;
    p->content = c;
    snprintf(p->path, sizeof(p->path), "%s", path ? path : "");
    return p;
}

// =====================================================================
// Hop thoai
// =====================================================================

static void sheet_backdrop_cb(lv_event_t *e)
{
    (void)e;
    sheet_close();
}

static lv_obj_t *sheet_open(lv_obj_t *content, const char *title)
{
    sheet_close();
    lv_obj_t *page = lv_obj_get_parent(content);
    lv_obj_t *bd = lv_obj_create(page);
    lv_obj_remove_style_all(bd);
    lv_obj_add_flag(bd, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(bd, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(bd, 0, 0);
    lv_obj_set_size(bd, THEME_SCREEN_W, THEME_SCREEN_H);
    lv_obj_set_style_bg_color(bd, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(bd, LV_OPA_60, 0);
    lv_obj_add_event_cb(bd, sheet_backdrop_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *card = kit_card(bd);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);   // chan cham xuyen xuong backdrop
    lv_obj_set_width(card, 210);
    lv_obj_center(card);
    lv_obj_set_style_pad_all(card, 12, 0);
    lv_obj_set_style_pad_row(card, 8, 0);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_sheet_title = label(card, title, &font_vi_14, LV_OPA_COVER);
    lv_obj_set_width(s_sheet_title, LV_PCT(100));
    lv_label_set_long_mode(s_sheet_title, LBL_WRAP);
    lv_obj_set_style_text_align(s_sheet_title, LV_TEXT_ALIGN_CENTER, 0);

    s_sheet = bd;
    s_sheet_owner = content;
    return card;
}

static lv_obj_t *sheet_btn(lv_obj_t *card, const char *txt, lv_color_t color, lv_event_cb_t cb)
{
    lv_obj_t *b = kit_button(card, txt, color);
    lv_obj_set_width(b, LV_PCT(100));
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static void sheet_cancel_cb(lv_event_t *e)
{
    (void)e;
    sheet_close();
}

// =====================================================================
// Trang nhap ten (Rename / New Folder)
// =====================================================================

static void name_submit(void)
{
    fpage_t *p = top();
    if (!p || p->kind != PK_NAME || !p->ta) {
        return;
    }
    char name[128];
    snprintf(name, sizeof(name), "%s", lv_textarea_get_text(p->ta));
    if (!fs_name_valid(name)) {
        lv_label_set_text(p->status, "Invalid name");
        return;
    }
    char dir[PATH_LEN], to[PATH_LEN];
    snprintf(dir, sizeof(dir), "%s", p->path);
    if (p->rename) {
        fs_parent(dir);
    }
    if (!join_ok(to, sizeof(to), dir, name)) {
        lv_label_set_text(p->status, "Path too long");
        return;
    }
    if (p->rename && strcmp(to, p->path) == 0) {
        app_mgr_pop_page();
        return;
    }
    esp_err_t err = ESP_FAIL;
    if (io_enter(to)) {
        err = p->rename ? fs_rename(p->path, to) : fs_mkdir(to);
        io_leave(to);
    }
    if (err == ESP_ERR_INVALID_STATE) {
        lv_label_set_text(p->status, "Name already exists");
        return;
    }
    if (err != ESP_OK) {
        lv_label_set_text(p->status, p->rename ? "Rename failed" : "Could not create folder");
        return;
    }
    app_mgr_pop_page();
    fpage_t *d = top();
    if (d && d->kind == PK_DIR) {
        dir_fill(d);
    }
}

static void name_ready_cb(lv_event_t *e)
{
    (void)e;
    name_submit();
}

static void name_changed_cb(lv_event_t *e)
{
    (void)e;
    fpage_t *p = top();
    if (p && p->kind == PK_NAME && p->status) {
        lv_label_set_text(p->status, "");
    }
}

static void push_name(bool rename, const char *path)
{
    fpage_t *p = page_push(PK_NAME, rename ? "Rename" : "New Folder", path);
    if (!p) {
        return;
    }
    p->rename = rename;
    lv_obj_t *content = p->content;
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hint = label(content, rename ? "New name" : "Folder name", &font_vi_14, LV_OPA_80);
    lv_obj_set_pos(hint, 10, 2);

    lv_obj_t *ta = lv_textarea_create(content);
    p->ta = ta;
    lv_obj_remove_style_all(ta);
    theme_apply_glass(ta);
    lv_obj_set_style_radius(ta, 14, 0);
    lv_obj_set_style_pad_hor(ta, 12, 0);
    lv_obj_set_style_pad_ver(ta, 10, 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_text_opa(ta, LV_OPA_50, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_color(ta, lv_color_white(), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(ta, THEME_ACCENT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, 100);
    lv_textarea_set_placeholder_text(ta, "Name");
    if (rename) {
        lv_textarea_set_text(ta, base_name(path));
    }
    lv_obj_set_size(ta, 224, 40);
    lv_obj_set_pos(ta, 8, 24);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    lv_obj_add_event_cb(ta, name_ready_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(ta, name_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    p->status = label(content, "", &font_vi_12, LV_OPA_COVER);
    lv_obj_set_style_text_color(p->status, THEME_RED, 0);
    lv_label_set_long_mode(p->status, LBL_DOTS);
    lv_obj_set_width(p->status, 224);
    lv_obj_set_pos(p->status, 10, 72);

    lv_obj_t *kb = lv_keyboard_create(content);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(kb, true);
    lv_keyboard_set_textarea(kb, ta);
    lv_obj_set_size(kb, THEME_SCREEN_W, KB_H);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    kit_style_keyboard(kb);
}

// =====================================================================
// Trang thong tin file
// =====================================================================

static const char *kind_name(fs_kind_t k)
{
    switch (k) {
    case FS_DIR:   return "Folder";
    case FS_JAR:   return "Java game (JAR)";
    case FS_AUDIO: return "Audio";
    case FS_VIDEO: return "Video";
    case FS_IMAGE: return "Image";
    case FS_TEXT:  return "Text";
    default:       return "File";
    }
}

static const char *kind_icon(fs_kind_t k, lv_color_t *c)
{
    *c = lv_color_white();
    switch (k) {
    case FS_DIR:   *c = THEME_ORANGE; return LV_SYMBOL_DIRECTORY;
    case FS_JAR:   *c = THEME_GREEN;  return LV_SYMBOL_DOWNLOAD;
    case FS_AUDIO: *c = THEME_ACCENT; return LV_SYMBOL_AUDIO;
    case FS_VIDEO: *c = THEME_ACCENT; return LV_SYMBOL_VIDEO;
    case FS_IMAGE: *c = THEME_GREEN;  return LV_SYMBOL_IMAGE;
    default:       return LV_SYMBOL_FILE;
    }
}

static void push_info(const char *full, const fs_entry_t *e)
{
    fpage_t *p = page_push(PK_INFO, "Info", full);
    if (!p) {
        return;
    }
    lv_obj_t *c = p->content;
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_set_style_pad_row(c, 8, 0);

    lv_color_t col;
    const char *ic = kind_icon(e->kind, &col);
    lv_obj_t *il = label(c, ic, &lv_font_montserrat_48, LV_OPA_COVER);
    lv_obj_set_style_text_color(il, col, 0);

    lv_obj_t *nm = label(c, "", &font_vi_20, LV_OPA_COVER);
    i18n_label_raw(nm, e->name);   // ten tep: khong dich
    lv_obj_set_width(nm, LV_PCT(100));
    lv_label_set_long_mode(nm, LBL_WRAP);
    lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);

    char sz[24] = "?";
    if (io_enter(full)) {
        struct stat st;
        if (stat(full, &st) == 0) {
            fs_format_size((uint64_t)st.st_size, sz, sizeof(sz));
        }
        io_leave(full);
    }
    lv_obj_t *d = label(c, "", &font_vi_14, LV_OPA_80);
    lv_label_set_text_fmt(d, "Size: %s\nType: %s", sz, kind_name(e->kind));
    lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);

    if (e->kind == FS_AUDIO) {
        label(c, "Music player coming soon", &font_vi_14, LV_OPA_60);
    } else if (e->kind == FS_VIDEO) {
        label(c, "Video player coming soon", &font_vi_14, LV_OPA_60);
    }
}

// =====================================================================
// Trang cai game JAR
// =====================================================================

static void inst_set_btn(const char *txt, bool enabled)
{
    if (!s_inst.btn) {
        return;
    }
    lv_label_set_text(lv_obj_get_child(s_inst.btn, 0), txt);
    if (enabled) {
        lv_obj_remove_state(s_inst.btn, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(s_inst.btn, LV_STATE_DISABLED);
    }
}

static void inst_do(void)
{
    fpage_t *p = top();
    if (!p || p->kind != PK_INSTALL || !s_inst.ok) {
        return;
    }
    esp_err_t err = ESP_FAIL;
    if (io_enter(p->path)) {
        err = j2me_reg_install(p->path, &s_inst.info);
        io_leave(p->path);
    }
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
        inst_set_btn("Installed", false);
        if (err == ESP_OK) {
            char msg[64];
            snprintf(msg, sizeof(msg), TR("%.50s installed"), s_inst.info.name);
            notify_post(LV_SYMBOL_OK, msg);
        }
        return;
    }
    inst_set_btn("Install", true);
    lv_label_set_text(p->status, err == ESP_ERR_NO_MEM ? "Too many games installed" : "Install failed");
    ESP_LOGW(TAG, "install: %s", esp_err_to_name(err));
}

static void inst_click_cb(lv_event_t *e)
{
    (void)e;
    if (!s_inst.btn || lv_obj_has_state(s_inst.btn, LV_STATE_DISABLED)) {
        return;
    }
    fpage_t *p = top();
    if (!p || p->kind != PK_INSTALL) {
        return;
    }
    lv_label_set_text(p->status, "");
    inst_set_btn("Installing...", false);
    defer(inst_do, 80);           // de man hinh ve "Installing..." truoc khi bi chan ~1.3 s
}

static void inst_load(void)
{
    fpage_t *p = top();
    if (!p || p->kind != PK_INSTALL) {
        return;
    }
    lv_obj_t *c = p->content;
    if (s_inst.wait) {
        lv_obj_delete(s_inst.wait);
        s_inst.wait = NULL;
    }
    bool io = io_enter(p->path);
    s_inst.ok = io && jar_read_info(p->path, &s_inst.info) == ESP_OK;
    s_inst.has_icon = false;
    char sz[24] = "?";
    if (s_inst.ok) {
        struct stat st;
        if (stat(p->path, &st) == 0) {
            fs_format_size((uint64_t)st.st_size, sz, sizeof(sz));
        }
    }
    if (!s_inst.px) {
        s_inst.px = heap_caps_malloc(J2ME_ICON_SZ * J2ME_ICON_SZ * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }

    if (!s_inst.ok) {
        if (io) {
            io_leave(p->path);
        }
        lv_obj_t *w = label(c, LV_SYMBOL_WARNING, &lv_font_montserrat_48, LV_OPA_COVER);
        lv_obj_set_style_text_color(w, THEME_ORANGE, 0);
        label(c, "Not a J2ME game", &font_vi_20, LV_OPA_COVER);
        lv_obj_t *s = label(c, base_name(p->path), &font_vi_12, LV_OPA_60);
        lv_obj_set_width(s, LV_PCT(100));
        lv_label_set_long_mode(s, LBL_DOTS);
        lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
        return;
    }

    if (s_inst.info.icon_path[0]) {
        uint8_t *png = NULL;
        size_t len = 0;
        if (s_inst.px && jar_extract(p->path, s_inst.info.icon_path, &png, &len, ICON_PNG_MAX) == ESP_OK && png) {
            if (jar_icon_rgb565(png, len, s_inst.px, J2ME_ICON_SZ) == ESP_OK) {
                memset(&s_inst.dsc, 0, sizeof(s_inst.dsc));
                s_inst.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
                s_inst.dsc.header.cf = LV_COLOR_FORMAT_RGB565;
                s_inst.dsc.header.w = J2ME_ICON_SZ;
                s_inst.dsc.header.h = J2ME_ICON_SZ;
                s_inst.dsc.header.stride = J2ME_ICON_SZ * 2;
                s_inst.dsc.data_size = J2ME_ICON_SZ * J2ME_ICON_SZ * 2;
                s_inst.dsc.data = (const uint8_t *)s_inst.px;
                s_inst.has_icon = true;
            }
        }
        free(png);
    }
    if (io) {
        io_leave(p->path);
    }

    if (s_inst.has_icon) {
        lv_obj_t *im = lv_image_create(c);
        lv_image_set_src(im, &s_inst.dsc);
        lv_obj_set_size(im, J2ME_ICON_SZ, J2ME_ICON_SZ);
        lv_obj_set_style_radius(im, 14, 0);
        lv_obj_set_style_clip_corner(im, true, 0);
    } else {
        lv_obj_t *tile = lv_obj_create(c);
        lv_obj_remove_style_all(tile);
        lv_obj_set_size(tile, J2ME_ICON_SZ, J2ME_ICON_SZ);
        lv_obj_set_style_radius(tile, 14, 0);
        lv_obj_set_style_bg_color(tile, THEME_ACCENT, 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
        lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        char g[2] = {s_inst.info.name[0] ? s_inst.info.name[0] : '?', 0};
        if ((unsigned char)g[0] >= 0x80) {
            g[0] = '?';
        }
        lv_obj_t *l = label(tile, g, &font_vi_28, LV_OPA_COVER);
        lv_obj_center(l);
    }

    lv_obj_t *nm = label(c, s_inst.info.name, &font_vi_20, LV_OPA_COVER);
    lv_obj_set_width(nm, LV_PCT(100));
    lv_label_set_long_mode(nm, LBL_DOTS);
    lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *meta = label(c, "", &font_vi_12, LV_OPA_70);
    lv_obj_set_width(meta, LV_PCT(100));
    lv_label_set_long_mode(meta, LBL_WRAP);
    lv_obj_set_style_text_align(meta, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text_fmt(meta, "%s%s%s\n%s", s_inst.info.vendor[0] ? s_inst.info.vendor : "Unknown vendor",
                          s_inst.info.version[0] ? "  -  v" : "", s_inst.info.version, sz);

    bool installed = j2me_reg_find_path(p->path) != NULL;
    s_inst.btn = kit_button(c, installed ? "Installed" : "Install", THEME_ACCENT);
    if (installed) {
        lv_obj_add_state(s_inst.btn, LV_STATE_DISABLED);
    }
    lv_obj_add_event_cb(s_inst.btn, inst_click_cb, LV_EVENT_CLICKED, NULL);

    p->status = label(c, "", &font_vi_12, LV_OPA_COVER);
    lv_obj_set_style_text_color(p->status, THEME_RED, 0);
}

static void push_install(const char *full, const char *name)
{
    (void)name;
    fpage_t *p = page_push(PK_INSTALL, "Install", full);
    if (!p) {
        return;
    }
    uint16_t *keep_px = s_inst.px;
    memset(&s_inst, 0, sizeof(s_inst));
    s_inst.px = keep_px;
    lv_obj_t *c = p->content;
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_set_style_pad_row(c, 8, 0);

    lv_obj_t *w = lv_obj_create(c);
    lv_obj_remove_style_all(w);
    lv_obj_set_size(w, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(w, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(w, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(w, 10, 0);
    lv_obj_set_style_pad_top(w, 60, 0);
    s_inst.wait = w;
    lv_obj_t *sp = lv_spinner_create(w);
    lv_spinner_set_anim_params(sp, 1000, 270);
    lv_obj_set_size(sp, 40, 40);
    lv_obj_set_style_arc_width(sp, 4, 0);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_white(), 0);
    lv_obj_set_style_arc_opa(sp, LV_OPA_20, 0);
    lv_obj_set_style_arc_color(sp, lv_color_white(), LV_PART_INDICATOR);
    label(w, "Reading...", &font_vi_14, LV_OPA_80);

    defer(inst_load, 320);        // sau khi hieu ung trang xong
}

// =====================================================================
// Trang thu muc
// =====================================================================

static void push_dir(const char *path, const char *title);

static void row_click_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    fpage_t *p = top();
    if (!p || p->kind != PK_DIR || idx < 0 || idx >= p->n || s_sheet) {
        return;
    }
    const fs_entry_t *en = &p->list[idx];
    char full[PATH_LEN];
    if (!join_ok(full, sizeof(full), p->path, en->name)) {
        return;
    }
    if (en->is_dir) {
        push_dir(full, en->name);
    } else if (en->kind == FS_JAR) {
        push_install(full, en->name);
    } else if (en->kind == FS_AUDIO && (media_kind_of(en->name) == MEDIA_WAV || media_kind_of(en->name) == MEDIA_MP3)) {
        music_open_file(full);
    } else if (en->kind == FS_IMAGE && img_type_of(en->name) != IMG_NONE && is_sd_path(full)) {
        photos_open_file(full);
    } else {
        push_info(full, en);
    }
}

static void rename_cb(lv_event_t *e)
{
    (void)e;
    fpage_t *p = top();
    if (!p || p->kind != PK_DIR || s_sel < 0 || s_sel >= p->n) {
        return;
    }
    char full[PATH_LEN];
    if (!join_ok(full, sizeof(full), p->path, p->list[s_sel].name)) {
        sheet_close();
        return;
    }
    sheet_close();
    push_name(true, full);
}

static void delete_do_cb(lv_event_t *e)
{
    fpage_t *p = top();
    if (!p || p->kind != PK_DIR || s_sel < 0 || s_sel >= p->n) {
        sheet_close();
        return;
    }
    char full[PATH_LEN];
    if (!join_ok(full, sizeof(full), p->path, p->list[s_sel].name)) {
        sheet_close();
        return;
    }
    esp_err_t err = ESP_FAIL;
    if (io_enter(full)) {
        err = fs_delete(full);
        io_leave(full);
    }
    if (err == ESP_OK || err == ESP_ERR_NOT_FOUND) {
        sheet_close();
        dir_fill(p);
        return;
    }
    if (s_sheet_title) {
        lv_label_set_text(s_sheet_title, err == ESP_ERR_INVALID_STATE ? "Folder is not empty" : "Delete failed");
        lv_obj_set_style_text_color(s_sheet_title, THEME_RED, 0);
    }
    lv_obj_add_flag(lv_event_get_target_obj(e), LV_OBJ_FLAG_HIDDEN);
}

static void delete_ask_cb(lv_event_t *e)
{
    (void)e;
    fpage_t *p = top();
    if (!p || p->kind != PK_DIR || s_sel < 0 || s_sel >= p->n) {
        return;
    }
    char t[160];
    snprintf(t, sizeof(t), TR("Delete \"%s\"?"), p->list[s_sel].name);
    lv_obj_t *card = sheet_open(p->content, t);
    lv_label_set_long_mode(s_sheet_title, LBL_DOTS);
    sheet_btn(card, "Delete", THEME_RED, delete_do_cb);
    sheet_btn(card, "Cancel", lv_color_black(), sheet_cancel_cb);
}

static void row_long_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    fpage_t *p = top();
    lv_indev_t *indev = lv_indev_active();
    if (indev) {
        lv_indev_wait_release(indev);
    }
    if (!p || p->kind != PK_DIR || idx < 0 || idx >= p->n) {
        return;
    }
    s_sel = idx;
    lv_obj_t *card = sheet_open(p->content, p->list[idx].name);
    lv_label_set_long_mode(s_sheet_title, LBL_DOTS);
    sheet_btn(card, "Rename", lv_color_black(), rename_cb);
    sheet_btn(card, "Delete", THEME_RED, delete_ask_cb);
    sheet_btn(card, "Cancel", lv_color_black(), sheet_cancel_cb);
}

static void newfolder_cb(lv_event_t *e)
{
    (void)e;
    fpage_t *p = top();
    sheet_close();
    if (p && p->kind == PK_DIR) {
        push_name(false, p->path);
    }
}

static void refresh_cb(lv_event_t *e)
{
    (void)e;
    fpage_t *p = top();
    sheet_close();
    if (p && p->kind == PK_DIR) {
        dir_fill(p);
    }
}

static void menu_cb(lv_event_t *e)
{
    (void)e;
    fpage_t *p = top();
    if (!p || p->kind != PK_DIR || s_sheet) {
        return;
    }
    lv_obj_t *card = sheet_open(p->content, "Options");
    if (is_sd_path(p->path)) {      // /data la SPIFFS phang: khong co thu muc
        sheet_btn(card, "New Folder", lv_color_black(), newfolder_cb);
    }
    sheet_btn(card, "Refresh", lv_color_black(), refresh_cb);
    sheet_btn(card, "Cancel", lv_color_black(), sheet_cancel_cb);
}

static void dir_fill(fpage_t *p)
{
    lv_obj_clean(p->content);
    free(p->list);
    p->list = NULL;
    p->n = 0;
    lv_obj_t *c = p->content;
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(c, 8, 0);
    lv_obj_set_style_pad_row(c, 8, 0);
    lv_obj_scroll_to_y(c, 0, LV_ANIM_OFF);

    int n = -1;
    if (io_enter(p->path)) {
        n = fs_list(p->path, &p->list, LIST_MAX);
        io_leave(p->path);
    }
    if (n < 0) {
        p->list = NULL;
        lv_obj_t *l = label(c, "Cannot read folder", &font_vi_14, LV_OPA_70);
        lv_obj_set_style_pad_top(l, 40, 0);
        return;
    }
    p->n = n;
    if (n == 0) {
        lv_obj_t *l = label(c, "Empty folder", &font_vi_14, LV_OPA_70);
        lv_obj_set_style_pad_top(l, 40, 0);
        return;
    }

    lv_obj_t *card = kit_card(c);
    lv_obj_set_style_pad_all(card, 0, 0);
    lv_obj_set_style_clip_corner(card, true, 0);
    for (int i = 0; i < n; i++) {
        const fs_entry_t *en = &p->list[i];
        lv_obj_t *row = lv_obj_create(card);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), ROW_H);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(row, 10, 0);
        lv_obj_set_style_pad_column(row, 8, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS);
        lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_STATE_PRESSED);
        if (i > 0) {
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_color(row, lv_color_white(), 0);
            lv_obj_set_style_border_opa(row, LV_OPA_20, 0);
        }
        lv_obj_add_event_cb(row, row_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(row, row_long_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);

        lv_color_t col;
        const char *ic = kind_icon(en->kind, &col);
        lv_obj_t *il = label(row, ic, &font_vi_14, LV_OPA_COVER);
        lv_obj_set_style_text_color(il, col, 0);
        lv_obj_set_width(il, 20);

        lv_obj_t *nm = label(row, "", &font_vi_14, LV_OPA_COVER);
        i18n_label_raw(nm, en->name);   // ten tep: khong dich
        lv_label_set_long_mode(nm, LBL_DOTS);
        lv_obj_set_flex_grow(nm, 1);

        if (en->is_dir) {
            lv_obj_t *r = label(row, LV_SYMBOL_RIGHT, &font_vi_12, LV_OPA_50);
            (void)r;
        }
    }
    if (n >= LIST_MAX) {
        lv_obj_t *l = label(c, "Showing first 300", &font_vi_12, LV_OPA_60);
        lv_obj_set_style_pad_bottom(l, 8, 0);
    }
}

static void push_dir(const char *path, const char *title)
{
    fpage_t *p = page_push(PK_DIR, title, path);
    if (!p) {
        return;
    }
    kit_title_button(p->content, "...", lv_color_white(), menu_cb, NULL);
    dir_fill(p);
}

// =====================================================================
// Man goc
// =====================================================================

static void info_done(void *arg)
{
    (void)arg;
    s_info_busy = false;
    if (!s_open) {
        s_info_again = false;
        return;
    }
    if (s_info_again) {
        s_info_again = false;
        s_info_valid = false;
        info_start();
        return;
    }
    if (!sdcard_present()) {      // the da rut trong luc doc: bo ket qua cu
        s_info_valid = false;
        return;
    }
    s_info_valid = true;
    if (!s_root.sd_sub) {
        return;
    }
    if (s_info_ok) {
        char f[24], t[24];
        fs_format_size(s_info_free, f, sizeof(f));
        fs_format_size(s_info_total, t, sizeof(t));
        lv_label_set_text_fmt(s_root.sd_sub, "%s free of %s", f, t);
    } else {
        lv_label_set_text(s_root.sd_sub, "Card ready");
    }
}

static void info_task(void *arg)
{
    (void)arg;
    uint64_t t = 0, f = 0;
    bool ok = sdcard_info(&t, &f);
    s_info_ok = ok;
    s_info_total = t;
    s_info_free = f;
    if (lvgl_port_lock(0)) {
        lv_async_call(info_done, NULL);
        lvgl_port_unlock();
    }
    vTaskDeleteWithCaps(NULL);   // stack PSRAM (chi doc FATFS qua SD, khong ghi flash noi)
}

static void info_start(void)
{
    if (!sdcard_present()) {
        return;
    }
    if (s_info_busy) {
        s_info_again = true;
        return;
    }
    s_info_busy = true;
    if (xTaskCreateWithCaps(info_task, "files_info", 3072, NULL, 3, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_info_busy = false;
        if (s_root.sd_sub) {
            lv_label_set_text(s_root.sd_sub, "Card ready");
        }
    }
}

static void root_card_cb(lv_event_t *e)
{
    int which = (int)(intptr_t)lv_event_get_user_data(e);
    fpage_t *p = top();
    if (!p || p->kind != PK_ROOT) {
        return;
    }
    if (which == 0) {
        if (sdcard_present()) {
            push_dir(SDCARD_ROOT, "SD Card");
        }
    } else {
        push_dir(STORAGE_ROOT, "Internal");
    }
}

static lv_obj_t *nav_card(lv_obj_t *parent, const char *sym, lv_color_t col, const char *title, lv_obj_t **sub)
{
    lv_obj_t *c = kit_card(parent);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_set_style_pad_column(c, 12, 0);

    lv_obj_t *ic = label(c, sym, &font_vi_28, LV_OPA_COVER);
    lv_obj_set_style_text_color(ic, col, 0);

    lv_obj_t *box = lv_obj_create(c);
    lv_obj_remove_style_all(box);
    lv_obj_set_height(box, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(box, 1);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, 2, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    label(box, title, &font_vi_14, LV_OPA_COVER);
    *sub = label(box, "", &font_vi_12, LV_OPA_70);
    lv_obj_set_width(*sub, LV_PCT(100));
    lv_label_set_long_mode(*sub, LBL_DOTS);

    label(c, LV_SYMBOL_RIGHT, &font_vi_14, LV_OPA_50);
    return c;
}

static void root_build(void)
{
    fpage_t *r = &s_pg[0];
    if (!r->content) {
        return;
    }
    s_root.sd_card = NULL;
    s_root.sd_sub = NULL;
    s_root.int_sub = NULL;
    lv_obj_clean(r->content);
    lv_obj_t *c = r->content;
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_set_style_pad_row(c, 12, 0);

    bool present = sdcard_present();
    s_root.sd_card = nav_card(c, LV_SYMBOL_SD_CARD, THEME_ACCENT, "SD Card", &s_root.sd_sub);
    if (present) {
        lv_obj_add_flag(s_root.sd_card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(s_root.sd_card, LV_OPA_50, LV_STATE_PRESSED);
        lv_obj_add_event_cb(s_root.sd_card, root_card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)0);
        if (s_info_valid) {
            if (s_info_ok) {
                char f[24], t[24];
                fs_format_size(s_info_free, f, sizeof(f));
                fs_format_size(s_info_total, t, sizeof(t));
                lv_label_set_text_fmt(s_root.sd_sub, "%s free of %s", f, t);
            } else {
                lv_label_set_text(s_root.sd_sub, "Card ready");
            }
        } else {
            lv_label_set_text(s_root.sd_sub, "Reading...");
        }
    } else {
        lv_label_set_text(s_root.sd_sub, "No SD card found");
        lv_obj_set_style_opa(s_root.sd_card, LV_OPA_50, 0);
    }

    lv_obj_t *in = nav_card(c, LV_SYMBOL_DIRECTORY, THEME_ORANGE, "Internal", &s_root.int_sub);
    lv_obj_add_flag(in, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(in, LV_OPA_50, LV_STATE_PRESSED);
    lv_obj_add_event_cb(in, root_card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    size_t total = 0, used = 0;
    if (esp_spiffs_info("storage", &total, &used) == ESP_OK && total >= used) {
        char f[24], t[24];
        fs_format_size(total - used, f, sizeof(f));
        fs_format_size(total, t, sizeof(t));
        lv_label_set_text_fmt(s_root.int_sub, "%s free of %s", f, t);
    } else {
        lv_label_set_text(s_root.int_sub, "Phone storage");
    }
}

// Chay trong ngu canh LVGL (lv_async_call cua sdcard)
static void on_card(bool present)
{
    if (!s_open) {
        return;
    }
    s_info_valid = false;
    sheet_close();
    if (!present) {
        int lo = -1;
        for (int i = 1; i < s_np; i++) {
            if (is_sd_path(s_pg[i].path)) {
                lo = i;
                break;
            }
        }
        if (lo > 0) {
            for (int guard = 0; guard < APP_MGR_MAX_PAGES && s_np > lo; guard++) {
                int before = s_np;
                app_mgr_pop_page();
                if (s_np == before) {
                    break;
                }
            }
            notify_post(LV_SYMBOL_SD_CARD, "SD card removed");
        }
    }
    root_build();
    if (present) {
        info_start();
    }
}

// =====================================================================
// Vong doi app
// =====================================================================

static void files_create(lv_obj_t *content)
{
    if (!s_pg) {
        s_pg = heap_caps_calloc(APP_MGR_MAX_PAGES, sizeof(fpage_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!s_pg) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    memset(s_pg, 0, APP_MGR_MAX_PAGES * sizeof(fpage_t));
    memset(&s_root, 0, sizeof(s_root));
    s_sheet = s_sheet_title = s_sheet_owner = NULL;
    s_np = 1;
    s_pg[0].kind = PK_ROOT;
    s_pg[0].content = content;
    s_info_valid = false;
    s_open = true;
    sdcard_add_listener(on_card);
    root_build();
    info_start();
}

static void files_destroy(void)
{
    s_open = false;
    sdcard_remove_listener(on_card);
    cancel_defer();
    if (s_pg) {
        for (int i = 0; i < APP_MGR_MAX_PAGES; i++) {
            free(s_pg[i].list);
        }
        memset(s_pg, 0, APP_MGR_MAX_PAGES * sizeof(fpage_t));
    }
    s_np = 0;
    memset(&s_root, 0, sizeof(s_root));
    s_sheet = s_sheet_title = s_sheet_owner = NULL;
    s_inst.wait = s_inst.btn = NULL;
}

void files_trim(void)
{
    if (s_open) {
        return;
    }
    if (s_pg) {   // destroy da free cac list
        free(s_pg);
        s_pg = NULL;
    }
    if (s_inst.px) {   // icon xem truoc trang cai jar; cap lai khi can
        lv_image_cache_drop(&s_inst.dsc);
        free(s_inst.px);
        s_inst.px = NULL;
        s_inst.has_icon = false;
        memset(&s_inst.dsc, 0, sizeof(s_inst.dsc));
    }
}

const app_desc_t app_files = {
    .name = "Files",
    .icon = LV_SYMBOL_DIRECTORY,
    .color = LV_COLOR_MAKE(0x0A, 0x84, 0xFF),
    .create = files_create,
    .destroy = files_destroy,
};
