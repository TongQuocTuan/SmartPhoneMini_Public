// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Cleaner ("Don dep"): 4 so song (RAM noi, PSRAM, /data trong, the SD trong) + 1 nut tron lon.
// Bam -> task rieng (stack RAM NOI 4 KB, chi ton tai khi chay: xoa file /data va GC SPIFFS ghi flash):
//   1. Dong app nen: may ao J2ME con song (neu co). Khong dung nhac, khong dong chinh Cleaner.
//   2. Dung cac dich vu nen tao lai duoc (neu ban build co).
//   3. Giai phong bo dem RAM tao lai duoc: cache anh LVGL, cache cua Files.
//   4. Xoa file tam: /data/*.tmp (bo qua file cua viec dang chay), /sdcard/j2me/*.lay (chi cache bo cuc
//      do tu dong, khong xoa lua chon cua nguoi dung), file thu con sot (/sdcard/j2me/vt.avi, vt_bad.avi).
//      Khong dong vao file nguoi dung va khong bao gio dong vao /sdcard/PhoneData (sys/sdstore.h).
//   5. storage_reclaim (GC SPIFFS) sua loi "het cho" gia.
//   6. Do truoc/sau, hien "Freed X KB RAM, Y KB storage".
// Buoc can LVGL / trang thai cua app khac chay duoi lvgl_port_lock (ngan); viec file ngoai khoa.
// Dang co viec dai ghi bo nho (storage_job_busy) -> nut tat + ly do; khong ngat viec do.
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "sys/j2me_vm.h"
#include "sys/sdcard.h"
#include "sys/storage.h"
#define BUSY_MSG "Another task is running"
#include "ui/statusbar.h"
#include "ui/theme.h"

#if (LVGL_VERSION_MAJOR > 9) || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
#define LBL_WRAP  LV_LABEL_LONG_MODE_WRAP
#else
#define LBL_WRAP  LV_LABEL_LONG_WRAP
#endif

// Co trong LVGL (src/misc/cache/instance/lv_image_cache.h) nhung khong nam o header cong khai.
void lv_image_cache_drop(const void *src);

static const char *TAG = "cleaner";

#define POLL_MS        1000
#define BTN_SZ         96
#define ROW_H          20
#define WORKER_STACK   4096
#define GC_BYTES       (3u * 1024u * 1024u)   // "rong tay"
#define MAX_DEL        32                     // ten gom mot luot (lap toi khi het)
#define NAME_MAX_LEN   128

typedef struct {
    size_t ram_int, ram_ps;
    uint64_t data_free, sd_free;
    bool sd;
} snap_t;

typedef struct {
    snap_t before, after;
    bool clean;           // false = chi do (lam moi so)
    int files;            // so file da xoa
} result_t;

static struct {
    lv_obj_t *content;
    lv_obj_t *v_int, *v_ps, *v_data, *v_sd;
    lv_obj_t *btn, *btn_lbl, *spinner, *status;
    lv_timer_t *timer;
} s_ui;

static volatile bool s_running;      // task dang chay (chi 1)
static snap_t s_snap;                // lan do gan nhat (hien lai khi mo app)
static bool s_have_storage;          // s_snap co so /data, SD
static char s_step_txt[64];

// ---------------------------------------------------------------- do

static void snap_ram(snap_t *s)
{
    s->ram_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s->ram_ps = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
}

// Goi tu task (sdcard_info co the cham voi the lon); khong trong sdcard_io_begin..end.
static void snap_all(snap_t *s)
{
    snap_ram(s);
    size_t total = 0, used = 0;
    s->data_free = 0;
    if (storage_ready() && esp_spiffs_info("storage", &total, &used) == ESP_OK && total >= used) {
        s->data_free = total - used;
    }
    uint64_t t = 0, f = 0;
    s->sd = sdcard_info(&t, &f);
    s->sd_free = s->sd ? f : 0;
}

static int64_t diff(uint64_t after, uint64_t before)
{
    return (int64_t)after - (int64_t)before;
}

static void fmt_kb_mb(char *b, size_t n, uint64_t bytes)
{
    uint64_t kb = bytes / 1024;
    if (kb < 1024) {
        snprintf(b, n, "%u KB", (unsigned)kb);
    } else if (kb < 1024ull * 1024ull) {
        snprintf(b, n, "%u.%u MB", (unsigned)(kb / 1024), (unsigned)((kb % 1024) * 10 / 1024));
    } else {
        snprintf(b, n, "%u.%u GB", (unsigned)(kb >> 20), (unsigned)(((kb >> 10) % 1024) * 10 / 1024));
    }
}

// Viec dai dang ghi bo nho trong (khong xoa tep tam / GC luc nay)
static bool storage_job_busy(void)
{
    return false;
}

static bool job_busy(void)
{
    return storage_job_busy();
}

// ---------------------------------------------------------------- UI (task LVGL)

static void show_ram(void)
{
    if (!s_ui.content) {
        return;
    }
    snap_t s;
    snap_ram(&s);
    char b[24];
    snprintf(b, sizeof(b), "%u KB", (unsigned)(s.ram_int / 1024));
    lv_label_set_text(s_ui.v_int, b);
    fmt_kb_mb(b, sizeof(b), s.ram_ps);
    lv_label_set_text(s_ui.v_ps, b);
}

static void show_storage(const snap_t *s)
{
    if (!s_ui.content) {
        return;
    }
    char b[24];
    if (storage_ready()) {
        fmt_kb_mb(b, sizeof(b), s->data_free);
        lv_label_set_text(s_ui.v_data, b);
    } else {
        lv_label_set_text(s_ui.v_data, "--");
    }
    if (s->sd) {
        fmt_kb_mb(b, sizeof(b), s->sd_free);
        lv_label_set_text(s_ui.v_sd, b);
    } else {
        lv_label_set_text(s_ui.v_sd, "No SD card");
    }
}

// Nut + dong trang thai theo s_running / viec sao luu
static void update_state(void)
{
    if (!s_ui.content) {
        return;
    }
    bool busy = job_busy();
    bool off = s_running || busy;
    if (off) {
        lv_obj_add_state(s_ui.btn, LV_STATE_DISABLED);
        lv_obj_set_style_bg_opa(s_ui.btn, LV_OPA_40, 0);
    } else {
        lv_obj_remove_state(s_ui.btn, LV_STATE_DISABLED);
        lv_obj_set_style_bg_opa(s_ui.btn, LV_OPA_COVER, 0);
    }
    if (s_running) {
        lv_obj_remove_flag(s_ui.spinner, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ui.spinner, LV_OBJ_FLAG_HIDDEN);
    }
    if (!s_running && busy) {
        lv_label_set_text(s_ui.status, BUSY_MSG);
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    show_ram();
    bool was_off = lv_obj_has_state(s_ui.btn, LV_STATE_DISABLED);
    update_state();
    if (was_off && !s_running && !job_busy() && !lv_obj_has_state(s_ui.btn, LV_STATE_DISABLED)) {
        // viec dai vua xong: bo ly do
        if (strcmp(lv_label_get_text(s_ui.status), TR(BUSY_MSG)) == 0) {
            lv_label_set_text(s_ui.status, "");
        }
    }
}

typedef struct {
    char txt[64];
} step_msg_t;

static void step_apply(void *arg)
{
    step_msg_t *m = (step_msg_t *)arg;
    snprintf(s_step_txt, sizeof(s_step_txt), "%s", m->txt);
    if (s_ui.content) {
        lv_label_set_text(s_ui.status, m->txt);
    }
    free(m);
}

static void post_step(const char *txt)
{
    step_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!m) {
        return;
    }
    snprintf(m->txt, sizeof(m->txt), "%s", txt);
    bool ok = false;
    if (lvgl_port_lock(0)) {
        ok = lv_async_call(step_apply, m) == LV_RESULT_OK;
        lvgl_port_unlock();
    }
    if (!ok) {
        free(m);
    }
}

static void done_apply(void *arg)
{
    result_t *r = (result_t *)arg;
    s_snap = r->after;
    s_have_storage = true;
    s_running = false;
    s_step_txt[0] = 0;
    if (s_ui.content) {
        show_storage(&r->after);
        show_ram();
        if (r->clean) {
            int64_t ram = diff(r->after.ram_int + r->after.ram_ps, r->before.ram_int + r->before.ram_ps);
            int64_t sto = diff(r->after.data_free + r->after.sd_free, r->before.data_free + r->before.sd_free);
            lv_label_set_text_fmt(s_ui.status, "Freed %u KB RAM, %u KB storage",
                                  (unsigned)(ram > 0 ? ram / 1024 : 0), (unsigned)(sto > 0 ? sto / 1024 : 0));
        }
        update_state();
    }
    free(r);
}

// ---------------------------------------------------------------- cac buoc (task cleaner)

// Chay fn trong khoa LVGL (fn ngan, khong cho)
static void locked(void (*fn)(void))
{
    if (lvgl_port_lock(0)) {
        fn();
        lvgl_port_unlock();
    }
}

static void step_close_bg(void)
{
    // app_mgr chi giu 1 app (chinh Cleaner); con lai: may ao J2ME dang giai phong. Nhac khong dung.
    if (j2me_vm_busy()) {
        j2me_vm_stop();
    }
}

static void step_caches(void)
{
    lv_image_cache_drop(NULL);   // ca cache header; LV_CACHE_DEF_SIZE=0 nen thuong khong co gi
    files_trim();                // trang + icon cai dat cua Files (cap lai khi mo app)
}

static bool ends_with(const char *s, const char *suf)
{
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && strcasecmp(s + a - b, suf) == 0;
}

// Ten trong /data duoc phep xoa luc nay? Chi file *.tmp o goc (khong '/'), khong cua viec dang chay.
static bool data_tmp_ok(const char *name)
{
    if (strchr(name, '/') || !ends_with(name, ".tmp")) {
        return false;
    }
    return true;
}

static bool sd_junk_ok(const char *name)
{
    if (strchr(name, '/')) {
        return false;
    }
    if (ends_with(name, ".lay")) {
        if (j2me_vm_busy()) {
            return false;         // VM ghi .lay luc mo game
        }
        // Chi xoa cache do tu dong ('T'/'K'); lua chon cua nguoi dung ('t'/'k', ban cu chua chuyen
        // sang /sdcard/PhoneData/j2me) thi giu. Goi trong sdcard_io_begin.
        char p[NAME_MAX_LEN + 16];
        snprintf(p, sizeof(p), SDCARD_ROOT "/j2me/%s", name);
        FILE *f = fopen(p, "r");
        int c = f ? fgetc(f) : EOF;
        if (f) {
            fclose(f);
        }
        return c != 't' && c != 'k';
    }
    return strcmp(name, "vt.avi") == 0 || strcmp(name, "vt_bad.avi") == 0;   // file thu cu sot lai
}

typedef char name_t[NAME_MAX_LEN];

// Gom toi da MAX_DEL ten hop le trong dir.
static int collect(const char *dir, bool (*ok)(const char *), name_t *out)
{
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    int n = 0;
    struct dirent *de;
    while (n < MAX_DEL && (de = readdir(d)) != NULL) {
        if (de->d_type == DT_DIR || strlen(de->d_name) >= NAME_MAX_LEN || !ok(de->d_name)) {
            continue;
        }
        snprintf(out[n++], NAME_MAX_LEN, "%s", de->d_name);
    }
    closedir(d);
    return n;
}

static int del_data_tmp(name_t *names)
{
    if (!storage_ready()) {
        return 0;
    }
    int total = 0;
    for (int pass = 0; pass < 8; pass++) {
        int n = collect(STORAGE_ROOT, data_tmp_ok, names);
        int del = 0;
        for (int i = 0; i < n; i++) {
            char path[NAME_MAX_LEN + 8];
            snprintf(path, sizeof(path), STORAGE_ROOT "/%s", names[i]);
            // wallpaper.tmp / j2me_installed.tmp duoc ghi trong task LVGL: giu khoa -> khong xoa giua luc ghi
            bool removed = false;
            if (lvgl_port_lock(0)) {
                removed = data_tmp_ok(names[i]) && remove(path) == 0;
                lvgl_port_unlock();
            }
            if (removed) {
                ESP_LOGI(TAG, "deleted %s", path);
                del++;
            }
        }
        total += del;
        if (n < MAX_DEL || del == 0) {
            break;
        }
    }
    return total;
}

static int del_sd_junk(name_t *names)
{
    if (!sdcard_io_begin()) {
        return 0;
    }
    int total = 0;
    for (int pass = 0; pass < 8; pass++) {
        int n = collect(SDCARD_ROOT "/j2me", sd_junk_ok, names);
        int del = 0;
        for (int i = 0; i < n; i++) {
            char path[NAME_MAX_LEN + 16];
            snprintf(path, sizeof(path), SDCARD_ROOT "/j2me/%s", names[i]);
            if (sd_junk_ok(names[i]) && remove(path) == 0) {
                ESP_LOGI(TAG, "deleted %s", path);
                del++;
            }
        }
        total += del;
        if (n < MAX_DEL || del == 0) {
            break;
        }
    }
    sdcard_io_end();
    return total;
}

static void log_step(int i, const char *name, const snap_t *a, const snap_t *b, int64_t t0)
{
    ESP_LOGI(TAG, "step %d %s: int %+lld B, psram %+lld B, data %+lld B, sd %+lld B, %u ms", i, name,
             (long long)diff(b->ram_int, a->ram_int), (long long)diff(b->ram_ps, a->ram_ps),
             (long long)diff(b->data_free, a->data_free), (long long)diff(b->sd_free, a->sd_free),
             (unsigned)((esp_timer_get_time() - t0) / 1000));
}

static void worker(void *arg)
{
    result_t *r = (result_t *)arg;
    // Bo dem ten cap TRUOC lan do dau va giai phong SAU lan do cuoi: khong lam lech so "da giai phong"
    name_t *names = r->clean ? heap_caps_malloc(sizeof(name_t) * MAX_DEL, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    snap_all(&r->before);
    if (r->clean) {
        snap_t a = r->before, b;
        int64_t t0 = esp_timer_get_time();

        post_step("Closing background apps...");
        locked(step_close_bg);
        for (int i = 0; i < 60 && j2me_vm_busy(); i++) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        snap_all(&b);
        log_step(1, "close apps", &a, &b, t0);

        a = b;
        t0 = esp_timer_get_time();
        post_step("Freeing RAM caches...");
        locked(step_caches);
        snap_all(&b);
        log_step(3, "ram caches", &a, &b, t0);

        a = b;
        t0 = esp_timer_get_time();
        post_step("Deleting temp files...");
        if (names) {
            r->files = del_data_tmp(names) + del_sd_junk(names);
        }
        snap_all(&b);
        log_step(4, "temp files", &a, &b, t0);

        a = b;
        t0 = esp_timer_get_time();
        post_step("Compacting storage...");
        if (storage_ready() && !storage_job_busy()) {
            storage_reclaim(GC_BYTES);
        }
        snap_all(&b);
        log_step(5, "spiffs gc", &a, &b, t0);
    }
    snap_all(&r->after);
    free(names);
    if (r->clean) {
        ESP_LOGI(TAG, "done: %d files, int %+lld B, psram %+lld B, data %+lld B, sd %+lld B", r->files,
                 (long long)diff(r->after.ram_int, r->before.ram_int), (long long)diff(r->after.ram_ps, r->before.ram_ps),
                 (long long)diff(r->after.data_free, r->before.data_free),
                 (long long)diff(r->after.sd_free, r->before.sd_free));
    }
    bool ok = false;
    if (lvgl_port_lock(0)) {
        ok = lv_async_call(done_apply, r) == LV_RESULT_OK;
        lvgl_port_unlock();
    }
    if (!ok) {
        free(r);
        s_running = false;
    }
    vTaskDeleteWithCaps(NULL);
}

// Goi trong task LVGL. false neu dang chay / dang sao luu / khong tao duoc task.
static bool start_worker(bool clean)
{
    if (s_running || (clean && job_busy())) {
        return false;
    }
    result_t *r = heap_caps_calloc(1, sizeof(*r), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!r) {
        return false;
    }
    r->clean = clean;
    s_running = true;
    // Stack RAM NOI: xoa file /data + GC SPIFFS ghi flash (stack PSRAM bi cam khi cache tat)
    if (xTaskCreatePinnedToCoreWithCaps(worker, "cleaner", WORKER_STACK, r, 3, NULL, 0,
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS) {
        s_running = false;
        free(r);
        return false;
    }
    return true;
}

static void clean_cb(lv_event_t *e)
{
    (void)e;
    if (!start_worker(true)) {
        update_state();
        return;
    }
    lv_label_set_text(s_ui.status, "Measuring...");
    update_state();
}

// ---------------------------------------------------------------- dung UI

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_opa_t opa, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    if (opa != LV_OPA_COVER) {
        lv_obj_set_style_text_opa(l, opa, 0);
    }
    return l;
}

static lv_obj_t *kv_row(lv_obj_t *card, const char *key)
{
    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(row, LV_PCT(100), ROW_H);
    lv_obj_t *k = label(row, &font_vi_14, LV_OPA_70, key);
    lv_obj_align(k, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *v = label(row, &font_vi_14, LV_OPA_COVER, "--");
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
    return v;
}

static void content_deleted_cb(lv_event_t *e)
{
    if (s_ui.content == lv_event_get_target(e)) {
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

static void cleaner_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    lv_obj_add_event_cb(content, content_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(content, 10, 0);
    lv_obj_set_style_pad_top(content, 2, 0);
    lv_obj_set_style_pad_row(content, 10, 0);

    lv_obj_t *card = lv_obj_create(content);
    lv_obj_remove_style_all(card);
    theme_apply_glass(card);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_pad_hor(card, 12, 0);
    lv_obj_set_style_pad_ver(card, 6, 0);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_ui.v_int = kv_row(card, "Free RAM");
    s_ui.v_ps = kv_row(card, "Free PSRAM");
    s_ui.v_data = kv_row(card, "Phone storage");
    s_ui.v_sd = kv_row(card, "SD Card");

    // Nut tron + vong quay (cung o, vong quay de len vien nut)
    lv_obj_t *slot = lv_obj_create(content);
    lv_obj_remove_style_all(slot);
    lv_obj_remove_flag(slot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(slot, BTN_SZ + 12, BTN_SZ + 12);

    s_ui.btn = lv_obj_create(slot);
    lv_obj_remove_style_all(s_ui.btn);
    lv_obj_set_size(s_ui.btn, BTN_SZ, BTN_SZ);
    lv_obj_center(s_ui.btn);
    lv_obj_set_style_radius(s_ui.btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ui.btn, THEME_GREEN, 0);
    lv_obj_set_style_bg_opa(s_ui.btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_ui.btn, lv_color_hex(0x24A148), LV_STATE_PRESSED);
    lv_obj_add_flag(s_ui.btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_ui.btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(s_ui.btn, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_ui.btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(s_ui.btn, clean_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sym = label(s_ui.btn, &lv_font_montserrat_28, LV_OPA_COVER, LV_SYMBOL_TRASH);
    (void)sym;
    s_ui.btn_lbl = label(s_ui.btn, &font_vi_14, LV_OPA_COVER, "Clean up");

    s_ui.spinner = lv_spinner_create(slot);
    lv_spinner_set_anim_params(s_ui.spinner, 1000, 60);
    lv_obj_set_size(s_ui.spinner, BTN_SZ + 12, BTN_SZ + 12);
    lv_obj_center(s_ui.spinner);
    lv_obj_remove_flag(s_ui.spinner, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(s_ui.spinner, 4, 0);
    lv_obj_set_style_arc_width(s_ui.spinner, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s_ui.spinner, LV_OPA_TRANSP, 0);
    lv_obj_set_style_arc_color(s_ui.spinner, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_add_flag(s_ui.spinner, LV_OBJ_FLAG_HIDDEN);

    s_ui.status = label(content, &font_vi_14, LV_OPA_COVER, "");
    lv_obj_set_width(s_ui.status, LV_PCT(100));
    lv_label_set_long_mode(s_ui.status, LBL_WRAP);
    lv_obj_set_style_text_align(s_ui.status, LV_TEXT_ALIGN_CENTER, 0);

    show_ram();
    if (s_have_storage) {
        show_storage(&s_snap);
    }
    if (s_running && s_step_txt[0]) {
        lv_label_set_text(s_ui.status, s_step_txt);   // mo lai giua luc dang don
    }
    update_state();
    start_worker(false);   // so /data + SD (sdcard_info co the cham: khong lam trong task LVGL)
    s_ui.timer = lv_timer_create(tick_cb, POLL_MS, NULL);
}

static void cleaner_destroy(void)
{
    if (s_ui.timer) {
        lv_timer_delete(s_ui.timer);
    }
    // Task dang don van chay xong (ket qua bo qua neu app da dong: s_ui.content == NULL)
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_cleaner = {
    .name = "Cleaner",
    .icon = LV_SYMBOL_TRASH,
    .color = LV_COLOR_MAKE(0x30, 0xD1, 0x58),
    .create = cleaner_create,
    .destroy = cleaner_destroy,
};

