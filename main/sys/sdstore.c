// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Noi luu noi dung nguoi dung: the SD (PhoneData) + du phong noi bo + chuyen nen. Xem sdstore.h.
#include "sys/sdstore.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "apps/notes_store.h"
#include "apps/sketch_store.h"
#include "sys/j2me_reg.h"

static const char *TAG = "sdstore";

#define CHUNK        4096
#define PATH_MAX_LEN 200
#define TASK_STACK   6144          // RAM NOI: task xoa ban noi bo (NVS / SPIFFS ghi flash)
#define MAX_WATCH    4

static uint32_t s_dirs_gen = UINT32_MAX;   // lan mount da tao thu muc

static volatile bool s_running, s_again;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static sdstore_stats_t s_last;

static void (*s_watch[MAX_WATCH])(void);

// ---------------------------------------------------------------- duong dan

const char *sdstore_dir(sdstore_kind_t k)
{
    static const char *const real[] = {SDSTORE_ROOT "/notes", SDSTORE_ROOT "/sketch", SDSTORE_ROOT "/j2me"};
    return real[k];
}

static bool mkdir_ok(const char *p)
{
    if (mkdir(p, 0775) == 0 || errno == EEXIST) {
        return true;
    }
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool ensure_dirs(void)
{
    bool ok = mkdir_ok(SDSTORE_ROOT);
    for (int k = SDS_NOTES; ok && k <= SDS_J2ME; k++) {
        ok = mkdir_ok(sdstore_dir((sdstore_kind_t)k));
    }
    return ok;
}

// fopen ghi tren the; thu muc PhoneData bi xoa giua chung (vd qua Files) -> tao lai roi thu lan nua.
static FILE *open_w(const char *p)
{
    FILE *f = fopen(p, "wb");
    if (!f && ensure_dirs()) {
        f = fopen(p, "wb");
    }
    return f;
}

bool sdstore_begin(void)
{
    if (!sdcard_io_begin()) {
        return false;
    }
    uint32_t gen = sdcard_mount_gen();
    if (gen != s_dirs_gen) {
        bool ok = ensure_dirs();
        if (!ok) {
            ESP_LOGW(TAG, "card not writable (mkdir %s failed)", SDSTORE_ROOT);
            sdcard_io_end();
            return false;
        }
        s_dirs_gen = gen;
    }
    return true;
}

void sdstore_end(void)
{
    sdcard_io_end();
}

// ---------------------------------------------------------------- file nguyen tu

static void with_ext(char *out, size_t n, const char *path, const char *ext)
{
    snprintf(out, n, "%s%s", path, ext);
}

static bool exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

long sdstore_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

// Trang thai co the gap sau mat dien (thu tu ghi: tmp day du -> f->bak -> tmp->f -> xoa bak):
//   f co mat            -> f dung; xoa tmp/bak sot
//   khong f, co bak+tmp -> tmp da day du (bak chi co sau khi tmp xong) -> tmp->f
//   khong f, chi bak    -> bak->f
//   khong f, chi tmp    -> tmp co the do dang -> xoa
bool sdstore_recover(const char *path)
{
    char t[PATH_MAX_LEN], b[PATH_MAX_LEN];
    with_ext(t, sizeof(t), path, ".tmp");
    with_ext(b, sizeof(b), path, ".bak");
    bool ht = exists(t), hb = exists(b);
    if (exists(path)) {
        if (ht) remove(t);
        if (hb) remove(b);
        return true;
    }
    if (hb) {
        if (ht && rename(t, path) == 0) {
            remove(b);
            return true;
        }
        if (rename(b, path) == 0) {
            if (ht) remove(t);
            return true;
        }
        return false;
    }
    if (ht) {
        remove(t);
    }
    return false;
}

void sdstore_remove(const char *path)
{
    char t[PATH_MAX_LEN];
    remove(path);
    with_ext(t, sizeof(t), path, ".tmp");
    remove(t);
    with_ext(t, sizeof(t), path, ".bak");
    remove(t);
}

// tmp (da kiem) -> path, giu ban cu duoi ten .bak toi khi xong.
static esp_err_t commit(const char *path, const char *t)
{
    char b[PATH_MAX_LEN];
    with_ext(b, sizeof(b), path, ".bak");
    bool had = exists(path);
    if (had) {
        remove(b);
        if (rename(path, b) != 0) {
            remove(t);
            return ESP_FAIL;
        }
    }
    if (rename(t, path) != 0) {
        if (had) {
            rename(b, path);
        }
        remove(t);
        return ESP_FAIL;
    }
    if (had) {
        remove(b);
    }
    return ESP_OK;
}

static bool readback_equal(const char *p, const void *data, size_t len)
{
    if (sdstore_size(p) != (long)len) {
        return false;
    }
    uint8_t *buf = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    FILE *f = fopen(p, "rb");
    bool ok = buf && f;
    size_t off = 0;
    while (ok && off < len) {
        size_t n = len - off < CHUNK ? len - off : CHUNK;
        ok = fread(buf, 1, n, f) == n && memcmp(buf, (const uint8_t *)data + off, n) == 0;
        off += n;
    }
    if (f) {
        fclose(f);
    }
    free(buf);
    return ok;
}

esp_err_t sdstore_write(const char *path, const void *data, size_t len)
{
    char t[PATH_MAX_LEN];
    sdstore_recover(path);
    with_ext(t, sizeof(t), path, ".tmp");
    FILE *f = open_w(t);
    if (!f) {
        return ESP_FAIL;
    }
    size_t w = len ? fwrite(data, 1, len, f) : 0;
    int c = fclose(f);
    if (w != len || c != 0 || !readback_equal(t, data, len)) {
        remove(t);
        return ESP_FAIL;
    }
    return commit(path, t);
}

bool sdstore_same(const char *a, const char *b)
{
    long sa = sdstore_size(a);
    if (sa < 0 || sa != sdstore_size(b)) {
        return false;
    }
    uint8_t *ba = heap_caps_malloc(2 * CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ba) {
        return false;
    }
    uint8_t *bb = ba + CHUNK;
    FILE *fa = fopen(a, "rb");
    FILE *fb = fopen(b, "rb");
    bool ok = fa && fb;
    long off = 0;
    while (ok && off < sa) {
        size_t n = (size_t)(sa - off < CHUNK ? sa - off : CHUNK);
        ok = fread(ba, 1, n, fa) == n && fread(bb, 1, n, fb) == n && memcmp(ba, bb, n) == 0;
        off += (long)n;
    }
    if (fa) fclose(fa);
    if (fb) fclose(fb);
    free(ba);
    return ok;
}

esp_err_t sdstore_copy(const char *src, const char *dst)
{
    char t[PATH_MAX_LEN];
    sdstore_recover(dst);
    with_ext(t, sizeof(t), dst, ".tmp");
    uint8_t *buf = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    FILE *fs = fopen(src, "rb");
    FILE *fd = (buf && fs) ? open_w(t) : NULL;
    bool ok = fd != NULL;
    while (ok) {
        size_t n = fread(buf, 1, CHUNK, fs);
        if (n == 0) {
            ok = !ferror(fs);
            break;
        }
        ok = fwrite(buf, 1, n, fd) == n;
    }
    if (fs) fclose(fs);
    if (fd && fclose(fd) != 0) ok = false;
    free(buf);
    if (!ok || !sdstore_same(src, t)) {
        remove(t);
        return ESP_FAIL;
    }
    return commit(dst, t);
}

// ---------------------------------------------------------------- bo cuc J2ME cu (/sdcard/j2me/*.lay)

static const char *legacy_lay_dir(void)
{
    return SDCARD_ROOT "/j2me";
}

// Lua chon cua nguoi dung ('t'/'k') trong /sdcard/j2me/<id>.lay -> PhoneData/j2me/<id>.lay.
// Tep do tu dong ('T'/'K') o lai cho (cache, Cleaner duoc xoa).
static int migrate_lays(void)
{
    int moved = 0;
    if (!sdstore_begin()) {
        return 0;
    }
    DIR *d = opendir(legacy_lay_dir());
    char names[8][32];
    int n = 0;
    if (d) {
        struct dirent *de;
        while (n < 8 && (de = readdir(d)) != NULL) {
            size_t l = strlen(de->d_name);
            if (de->d_type != DT_DIR && l > 4 && l < sizeof(names[0]) && strcasecmp(de->d_name + l - 4, ".lay") == 0) {
                char p[PATH_MAX_LEN];
                snprintf(p, sizeof(p), "%s/%s", legacy_lay_dir(), de->d_name);
                FILE *f = fopen(p, "r");
                int c = f ? fgetc(f) : EOF;
                if (f) fclose(f);
                if (c == 't' || c == 'k') {
                    snprintf(names[n++], sizeof(names[0]), "%s", de->d_name);
                }
            }
        }
        closedir(d);
    }
    for (int i = 0; i < n; i++) {
        char src[PATH_MAX_LEN], dst[PATH_MAX_LEN];
        snprintf(src, sizeof(src), "%s/%.31s", legacy_lay_dir(), names[i]);
        snprintf(dst, sizeof(dst), "%s/%.31s", sdstore_dir(SDS_J2ME), names[i]);
        // Da co lua chon moi o cho moi -> ban cu thua
        if (sdstore_recover(dst) || sdstore_copy(src, dst) == ESP_OK) {
            remove(src);
            moved++;
        }
    }
    sdstore_end();
    return moved;
}

// ---------------------------------------------------------------- chuyen nen

static void watchers_async(void *arg)
{
    (void)arg;
    void (*copy[MAX_WATCH])(void);
    memcpy(copy, s_watch, sizeof(copy));
    for (int i = 0; i < MAX_WATCH; i++) {
        if (copy[i]) {
            copy[i]();
        }
    }
}

static void run_once(sdstore_stats_t *st)
{
    memset(st, 0, sizeof(*st));
    st->card = sdcard_present();
    // Danh sach game tren the (lan dau thay the nay) -> nap truoc khi chuyen
    j2me_reg_card_sync();
    st->notes = notes_store_migrate(&st->notes_left, &st->notes_found);
    st->sketches = sketch_migrate(&st->sketches_left, &st->sketches_found);
    st->games = j2me_reg_migrate(&st->games_left, &st->games_found);
    st->lays = st->card ? migrate_lays() : 0;
    uint16_t nm = notes_store_list();
    for (int i = 0; i < NOTES_MAX; i++) {
        st->notes_listed += (nm >> i) & 1;
    }
    int ids[SKETCH_MAX];
    st->sketches_listed = sketch_list(ids, SKETCH_MAX);
    if (lvgl_port_lock(0)) {
        st->games_listed = j2me_reg_count();
        lvgl_port_unlock();
    }
}

static void mig_task(void *arg)
{
    (void)arg;
    sdstore_stats_t st;
    for (;;) {
        s_again = false;
        run_once(&st);
        ESP_LOGI(TAG, "migrate %s: found internal notes %d, sketches %d, games %d; moved notes %d, sketches %d, games %d, layouts %d; left internal: notes %d, sketches %d, games %d",
                 st.card ? "done" : "skipped (no card)", st.notes_found, st.sketches_found, st.games_found,
                 st.notes, st.sketches, st.games, st.lays, st.notes_left, st.sketches_left, st.games_left);
        ESP_LOGI(TAG, "listed now: notes %d, sketches %d, games %d", st.notes_listed, st.sketches_listed, st.games_listed);
        portENTER_CRITICAL(&s_mux);
        s_last = st;
        bool again = s_again;
        if (!again) {
            s_running = false;
        }
        portEXIT_CRITICAL(&s_mux);
        if (lvgl_port_lock(0)) {
            lv_async_call(watchers_async, NULL);
            lvgl_port_unlock();
        }
        if (!again) {
            break;
        }
    }
    vTaskDelete(NULL);
}

void sdstore_kick(void)
{
    portENTER_CRITICAL(&s_mux);
    if (s_running) {
        s_again = true;
        portEXIT_CRITICAL(&s_mux);
        return;
    }
    s_running = true;
    portEXIT_CRITICAL(&s_mux);
    // Stack RAM noi (mac dinh cua xTaskCreate): task xoa NVS / file SPIFFS (ghi flash tat cache)
    if (xTaskCreatePinnedToCore(mig_task, "sdstore", TASK_STACK, NULL, 2, NULL, 0) != pdPASS) {
        ESP_LOGW(TAG, "cannot start migration task");
        s_running = false;
    }
}

void sdstore_request(void)
{
    sdstore_kick();
}

bool sdstore_busy(void)
{
    return s_running;
}

void sdstore_last_stats(sdstore_stats_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_last;
    portEXIT_CRITICAL(&s_mux);
}

void sdstore_add_watcher(void (*cb)(void))
{
    for (int i = 0; i < MAX_WATCH; i++) {
        if (s_watch[i] == cb) {
            return;
        }
    }
    for (int i = 0; i < MAX_WATCH; i++) {
        if (!s_watch[i]) {
            s_watch[i] = cb;
            return;
        }
    }
}

void sdstore_remove_watcher(void (*cb)(void))
{
    for (int i = 0; i < MAX_WATCH; i++) {
        if (s_watch[i] == cb) {
            s_watch[i] = NULL;
        }
    }
}

static void on_card(bool present)
{
    // Ngu canh LVGL. Cam the: chuyen muc noi bo cho (va nap danh sach game tren the).
    // Rut the: cac app lam moi danh sach (muc tren the tam an).
    if (present) {
        sdstore_kick();
    } else {
        watchers_async(NULL);
    }
}

void sdstore_init(void)
{
    sdcard_add_listener(on_card);
    if (sdcard_present()) {
        sdstore_kick();
    }
}

// ---------------------------------------------------------------- khoa kho

static SemaphoreHandle_t s_lock;

void sdstore_lock(void)
{
    if (!s_lock) {
        SemaphoreHandle_t m = xSemaphoreCreateRecursiveMutex();
        portENTER_CRITICAL(&s_mux);
        if (!s_lock) {
            s_lock = m;
            m = NULL;
        }
        portEXIT_CRITICAL(&s_mux);
        if (m) {
            vSemaphoreDelete(m);
        }
    }
    xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
}

void sdstore_unlock(void)
{
    xSemaphoreGiveRecursive(s_lock);
}

// Liet ke dir: bit i = co "<pre><i><ext>" (hoac ban .bak/.tmp, da phuc hoi). Trong sdstore_begin.
uint32_t sdstore_scan(const char *dir, const char *pre, const char *ext, int max)
{
    uint32_t have = 0, fix = 0;
    size_t lp = strlen(pre), le = strlen(ext);
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *nm = de->d_name;
        if (strncasecmp(nm, pre, lp) != 0) {
            continue;
        }
        char *end = NULL;
        long id = strtol(nm + lp, &end, 10);
        if (end == nm + lp || id < 0 || id >= max || strncasecmp(end, ext, le) != 0) {
            continue;
        }
        if (end[le] == '\0') {
            have |= 1u << id;
        } else if (strcasecmp(end + le, ".tmp") == 0 || strcasecmp(end + le, ".bak") == 0) {
            fix |= 1u << id;
        }
    }
    closedir(d);
    for (int id = 0; id < max; id++) {
        if (fix & (1u << id)) {
            char p[PATH_MAX_LEN];
            snprintf(p, sizeof(p), "%s/%s%d%s", dir, pre, id, ext);
            if (sdstore_recover(p)) {
                have |= 1u << id;
            } else {
                have &= ~(1u << id);
            }
        }
    }
    return have;
}
