// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)

// Music: danh sach bai tu /sdcard/Music (quet de quy do sau <= 4, <= 500 bai, trong task nen stack PSRAM)
// + trang "Now Playing". Player la dich vu nen (sys/player): roi app thi nhac van phat.
//
// - Trang goc: danh sach (hoac thong bao khong the / khong co bai). Mo tu Files (music_open_file) thi
//   trang goc la Now Playing luon (khong co danh sach).
// - Now Playing cap nhat bang lv_timer 250 ms chi khi trang dang hien + listener player.
// - Ket qua quet ve qua lv_async_call kem so serial: app da dong / mo lai -> bo ket qua.
// - Nhac do hub cua ui/miniplayer cap nhat icon thanh trang thai / Control Center.
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "sys/fsutil.h"
#include "sys/media.h"
#include "apps/music_viz.h"
#include "sys/player.h"
#include "sys/sdcard.h"
#include "ui/kit.h"
#include "ui/miniplayer.h"
#include "ui/theme.h"

#define MAX_TRACKS  500
#define PATH_LEN    256
#define MAX_DEPTH   4
#define SIBLING_MAX 500
#define ROW_H       36
#define CONTENT_W   THEME_SCREEN_W
#define CONTENT_H   (THEME_SCREEN_H - THEME_STATUSBAR_H - 44)   // 256, nhu app_mgr
#define MARGIN      12
#define BUILD_BATCH 40

static const char *TAG = "music";

typedef struct {
    int n;
    bool truncated;
    uint32_t serial;
    char (*paths)[PATH_LEN];
} scan_t;

static bool s_open;
static volatile uint32_t s_serial;
static bool s_pending_np;            // music_open_file: trang goc la Now Playing
static bool s_root_np;               // trang goc dang la Now Playing
static lv_obj_t *s_root;             // content trang goc
static lv_obj_t *s_msg;              // nhan thong bao (khong the / khong co bai), NULL neu khong co
static scan_t *s_tracks;             // danh sach da quet (PSRAM)
static lv_obj_t **s_rows;            // nhan hang (PSRAM)
static int s_play_row = -1;
static int s_tap_idx = -1;
static lv_timer_t *s_build_timer;    // dung hang theo lo
static lv_obj_t *s_build_card;
static int s_build_idx;
static int64_t s_build_t0;
static uint32_t s_build_ms;

// Now Playing
static lv_timer_t *s_np_timer;
static lv_obj_t *s_np_title, *s_np_artist, *s_np_seek, *s_np_time, *s_np_play_lbl;
static lv_obj_t *s_np_shuf, *s_np_rep, *s_np_rep_lbl, *s_np_vol;
static uint32_t s_np_dur = UINT32_MAX;
static bool s_np_shown;
static int8_t s_c_err, s_c_shuf, s_c_rep;

static void np_build(lv_obj_t *content);
static void list_start(void);

// ---------- Tien ich ----------

static lv_obj_t *mk_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, lv_opa_t opa)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_opa(l, opa, 0);
    return l;
}

// Ten hien thi: ten file bo duoi (cung quy tac voi player_title khi khong co ID3).
static void base_title(const char *path, char *out, size_t n)
{
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    snprintf(out, n, "%s", b);
    char *dot = strrchr(out, '.');
    if (dot && dot != out) {
        *dot = '\0';
    }
}

static int cmp_track(const void *a, const void *b)
{
    const char *pa = strrchr((const char *)a, '/');
    const char *pb = strrchr((const char *)b, '/');
    return strcasecmp(pa ? pa + 1 : (const char *)a, pb ? pb + 1 : (const char *)b);
}

// ---------- Quet thu muc (task nen) ----------

static void scan_dir(scan_t *r, const char *dir, int depth)
{
    if (r->truncated || r->serial != s_serial) {
        return;   // da du (co bai bi bo) hoac app da dong / mo lai: bo
    }
    fs_entry_t *e = NULL;
    int n = -1;
    if (sdcard_io_begin()) {
        n = fs_list(dir, &e, 500);
        sdcard_io_end();
    }
    for (int i = 0; i < n && !r->truncated && r->serial == s_serial; i++) {
        char full[PATH_LEN];
        int l = snprintf(full, sizeof(full), "%s/%s", dir, e[i].name);
        if (l <= 0 || l >= (int)sizeof(full)) {
            continue;
        }
        if (e[i].is_dir) {
            if (depth < MAX_DEPTH) {
                scan_dir(r, full, depth + 1);
            }
        } else {
            media_kind_t k = media_kind_of(e[i].name);
            if (k == MEDIA_WAV || k == MEDIA_MP3) {
                if (r->n >= MAX_TRACKS) {
                    r->truncated = true;
                    break;
                }
                memcpy(r->paths[r->n++], full, (size_t)l + 1);
            }
        }
    }
    free(e);
}

static void scan_done(void *arg);

static void scan_task(void *arg)
{
    scan_t *r = arg;
    scan_dir(r, SDCARD_ROOT "/Music", 0);
    if (r->n > 1) {
        qsort(r->paths, (size_t)r->n, PATH_LEN, cmp_track);
    }
    bool posted = false;
    if (lvgl_port_lock(0)) {
        lv_async_call(scan_done, r);
        lvgl_port_unlock();
        posted = true;
    }
    if (!posted) {
        free(r->paths);
        free(r);
    }
    vTaskDeleteWithCaps(NULL);   // stack PSRAM: khong ghi flash
}

static void scan_free(scan_t *r)
{
    if (r) {
        free(r->paths);
        free(r);
    }
}

// ---------- Danh sach ----------

static void build_stop(void);

static void rows_free(void)
{
    build_stop();
    free(s_rows);
    s_rows = NULL;
    scan_free(s_tracks);
    s_tracks = NULL;
    s_play_row = -1;
}

static void row_text(int i, bool playing, char *buf, size_t n)
{
    char t[PATH_LEN];
    base_title(s_tracks->paths[i], t, sizeof(t));
    if (playing) {
        snprintf(buf, n, LV_SYMBOL_PLAY " %s", t);
    } else {
        snprintf(buf, n, "%s", t);
    }
}

// Hang dang phat: khop ten voi player_title (khong co ID3), neu khong thi hang nguoi dung vua cham.
static int playing_row(void)
{
    if (!s_tracks || player_state() == PLAYER_STOPPED) {
        return -1;
    }
    char pt[64], t[PATH_LEN];
    player_title(pt, sizeof(pt));
    for (int i = 0; i < s_tracks->n; i++) {
        base_title(s_tracks->paths[i], t, sizeof(t));
        if (strncmp(t, pt, sizeof(pt) - 1) == 0) {
            return i;
        }
    }
    return s_tap_idx;
}

static void rows_mark(void)
{
    if (!s_tracks || !s_rows) {
        return;
    }
    int want = playing_row();
    if (want == s_play_row) {
        return;
    }
    char buf[PATH_LEN + 8];
    if (s_play_row >= 0 && s_play_row < s_tracks->n) {
        row_text(s_play_row, false, buf, sizeof(buf));
        lv_label_set_text(s_rows[s_play_row], buf);
    }
    s_play_row = want;
    if (want >= 0 && want < s_tracks->n) {
        row_text(want, true, buf, sizeof(buf));
        lv_label_set_text(s_rows[want], buf);
    }
}

static void np_page_pop(void);
static void row_click_cb(lv_event_t *e);

static void build_stop(void)
{
    if (s_build_timer) {
        lv_timer_delete(s_build_timer);
        s_build_timer = NULL;
    }
    s_build_card = NULL;
}

static void build_tick(lv_timer_t *t)
{
    (void)t;
    if (!s_tracks || !s_rows || !s_build_card) {
        build_stop();
        return;
    }
    int end = s_build_idx + BUILD_BATCH;
    if (end > s_tracks->n) {
        end = s_tracks->n;
    }
    for (int i = s_build_idx; i < end; i++) {
        char buf[PATH_LEN + 8];
        row_text(i, false, buf, sizeof(buf));
        lv_obj_t *row = lv_label_create(s_build_card);   // 1 object / hang (toi da 500)
        lv_label_set_text(row, buf);
        lv_label_set_long_mode(row, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(row, LV_PCT(100), ROW_H);
        lv_obj_set_style_text_color(row, lv_color_white(), 0);
        lv_obj_set_style_pad_hor(row, 12, 0);
        lv_obj_set_style_pad_ver(row, 10, 0);
        lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_STATE_PRESSED);
        if (i > 0) {
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_color(row, lv_color_white(), 0);
            lv_obj_set_style_border_opa(row, LV_OPA_20, 0);
        }
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, row_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_rows[i] = row;
    }
    s_build_idx = end;
    if (end >= s_tracks->n) {
        s_build_ms = (uint32_t)((esp_timer_get_time() - s_build_t0) / 1000);
        ESP_LOGI(TAG, "list built: %d rows in %u ms (batches of %d)", s_tracks->n, (unsigned)s_build_ms, BUILD_BATCH);
        if (s_tracks->truncated) {
            lv_obj_t *l = mk_label(s_root, "Showing first 500", &font_vi_12, LV_OPA_60);
            lv_obj_set_style_pad_bottom(l, 8, 0);
        }
        build_stop();
        rows_mark();
    }
}

static void row_click_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_open || !s_tracks || idx < 0 || idx >= s_tracks->n) {
        return;
    }
    const char **ptrs = heap_caps_malloc(sizeof(char *) * (size_t)s_tracks->n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ptrs) {
        return;
    }
    for (int i = 0; i < s_tracks->n; i++) {
        ptrs[i] = s_tracks->paths[i];
    }
    s_tap_idx = idx;
    esp_err_t err = player_play_list(ptrs, s_tracks->n, idx);   // player copy danh sach
    free(ptrs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "play_list: %s", esp_err_to_name(err));
    }
    miniplayer_refresh();
    rows_mark();
    lv_obj_t *c = app_mgr_push_page_ex("Now Playing", np_page_pop);
    if (c) {
        np_build(c);
    }
}

static void now_playing_btn_cb(lv_event_t *e)
{
    (void)e;
    if (!s_open || s_np_shown || player_state() == PLAYER_STOPPED) {
        return;
    }
    lv_obj_t *c = app_mgr_push_page_ex("Now Playing", np_page_pop);
    if (c) {
        np_build(c);
    }
}

static void show_message(const char *txt)
{
    lv_obj_clean(s_root);
    s_msg = NULL;
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_t *l = mk_label(s_root, txt, &font_vi_14, LV_OPA_70);
    lv_obj_set_width(l, CONTENT_W - 2 * 20);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(l, 60, 0);
    s_msg = l;
}

static void build_list(void)
{
    build_stop();
    lv_obj_clean(s_root);
    s_msg = NULL;
    free(s_rows);
    s_rows = NULL;
    s_play_row = -1;
    if (!s_tracks || s_tracks->n == 0) {
        show_message("No music. Put .mp3 or .wav files in /Music on the SD card");
        return;
    }
    lv_obj_t *c = s_root;
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(c, 8, 0);
    lv_obj_set_style_pad_row(c, 8, 0);
    lv_obj_scroll_to_y(c, 0, LV_ANIM_OFF);

    s_rows = heap_caps_calloc((size_t)s_tracks->n, sizeof(lv_obj_t *), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_rows) {
        show_message("Out of memory");
        return;
    }
    s_build_card = kit_card(c);
    lv_obj_set_style_pad_all(s_build_card, 0, 0);
    lv_obj_set_style_clip_corner(s_build_card, true, 0);
    s_build_idx = 0;
    s_build_t0 = esp_timer_get_time();
    s_build_timer = lv_timer_create(build_tick, 1, NULL);   // 40 hang / khung de khong lam khung vo
}

static void scan_done(void *arg)
{
    scan_t *r = arg;
    if (!s_open || s_root_np || r->serial != s_serial) {
        scan_free(r);
        return;
    }
    if (!sdcard_present()) {
        scan_free(r);
        list_start();
        return;
    }
    scan_free(s_tracks);
    s_tracks = r;
    ESP_LOGI(TAG, "scan: %d tracks%s", r->n, r->truncated ? " (truncated)" : "");
    build_list();
}

static void list_start(void)
{
    rows_free();
    lv_obj_clean(s_root);
    s_msg = NULL;
    if (!sdcard_present()) {
        show_message("No SD card found");
        return;
    }
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *w = lv_obj_create(s_root);
    lv_obj_remove_style_all(w);
    lv_obj_set_size(w, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(w, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(w, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(w, 10, 0);
    lv_obj_set_style_pad_top(w, 60, 0);
    lv_obj_t *sp = lv_spinner_create(w);
    lv_spinner_set_anim_params(sp, 1000, 270);
    lv_obj_set_size(sp, 40, 40);
    lv_obj_set_style_arc_width(sp, 4, 0);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_white(), 0);
    lv_obj_set_style_arc_opa(sp, LV_OPA_20, 0);
    lv_obj_set_style_arc_color(sp, lv_color_white(), LV_PART_INDICATOR);
    mk_label(w, "Scanning...", &font_vi_14, LV_OPA_80);

    scan_t *r = heap_caps_calloc(1, sizeof(scan_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (r) {
        r->paths = heap_caps_malloc((size_t)MAX_TRACKS * PATH_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        r->serial = s_serial;
    }
    if (!r || !r->paths ||
        xTaskCreateWithCaps(scan_task, "music_scan", 6144, r, 3, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        if (r) {
            free(r->paths);
            free(r);
        }
        show_message("Cannot scan music");
    }
}

// ---------- Now Playing ----------

static void np_cleanup(void)
{
    if (s_np_timer) {
        lv_timer_delete(s_np_timer);
        s_np_timer = NULL;
    }
    s_np_title = s_np_artist = s_np_seek = s_np_time = s_np_play_lbl = NULL;
    s_np_shuf = s_np_rep = s_np_rep_lbl = s_np_vol = NULL;
    s_np_dur = UINT32_MAX;
    s_np_shown = false;
    s_c_err = s_c_shuf = s_c_rep = -1;
}

static void np_page_pop(void)
{
    np_cleanup();
}

static void np_refresh(void)
{
    if (!s_np_shown) {
        return;
    }
    player_state_t st = player_state();
    char t[64], a[48];
    player_title(t, sizeof(t));
    player_artist(a, sizeof(a));
    const char *err = player_last_error();
    if (st == PLAYER_STOPPED && t[0] == '\0') {
        strcpy(t, "Not playing");
    }
    if (strcmp(lv_label_get_text(s_np_title), t) != 0) {
        lv_label_set_text(s_np_title, t);
    }
    bool show_err = st == PLAYER_STOPPED && err && err[0];
    const char *sub = show_err ? err : a;
    if (strcmp(lv_label_get_text(s_np_artist), sub) != 0) {
        lv_label_set_text(s_np_artist, sub);
    }
    if (s_c_err != (int8_t)show_err) {
        s_c_err = (int8_t)show_err;
        lv_obj_set_style_text_color(s_np_artist, show_err ? THEME_RED : lv_color_white(), 0);
    }

    const char *sym = st == PLAYER_PLAYING ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY;
    if (strcmp(lv_label_get_text(s_np_play_lbl), sym) != 0) {
        lv_label_set_text(s_np_play_lbl, sym);
    }

    uint32_t dur = player_dur_ms(), pos = player_pos_ms();
    if (pos > dur && dur > 0) {
        pos = dur;
    }
    if (dur != s_np_dur) {
        s_np_dur = dur;
        lv_slider_set_range(s_np_seek, 0, dur > 0 ? (int32_t)dur : 1);
    }
    if (!lv_slider_is_dragged(s_np_seek)) {
        lv_slider_set_value(s_np_seek, (int32_t)pos, LV_ANIM_OFF);
    }
    char tm[32];
    snprintf(tm, sizeof(tm), "%u:%02u / %u:%02u", (unsigned)(pos / 60000), (unsigned)(pos / 1000 % 60),
             (unsigned)(dur / 60000), (unsigned)(dur / 1000 % 60));
    if (strcmp(lv_label_get_text(s_np_time), tm) != 0) {
        lv_label_set_text(s_np_time, tm);
    }

    bool sh = player_shuffle();
    if (s_c_shuf != (int8_t)sh) {
        s_c_shuf = (int8_t)sh;
        lv_obj_set_style_bg_color(s_np_shuf, sh ? THEME_ACCENT : lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_np_shuf, sh ? 200 : 64, 0);
    }
    uint8_t rp = player_repeat();
    static const char *const k_rep[3] = {LV_SYMBOL_LOOP " Off", LV_SYMBOL_LOOP " All", LV_SYMBOL_LOOP " One"};
    const char *rt = k_rep[rp > 2 ? 0 : rp];
    if (strcmp(lv_label_get_text(s_np_rep_lbl), rt) != 0) {
        lv_label_set_text(s_np_rep_lbl, rt);
    }
    if (s_c_rep != (int8_t)(rp != 0)) {
        s_c_rep = (int8_t)(rp != 0);
        lv_obj_set_style_bg_color(s_np_rep, rp ? THEME_ACCENT : lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_np_rep, rp ? 200 : 64, 0);
    }
    if (!lv_slider_is_dragged(s_np_vol)) {
        kit_volume_slider_sync(s_np_vol);
    }
}

static void np_timer_cb(lv_timer_t *t)
{
    (void)t;
    (void)player_take_dirty();   // bu thong bao bi roi: np_refresh doc lai toan bo trang thai
    np_refresh();
}

static void np_btn_cb(lv_event_t *e)
{
    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case 0: player_prev(); break;
    case 1: player_toggle(); break;
    case 2: player_next(); break;
    case 3: player_set_shuffle(!player_shuffle()); break;
    default: player_set_repeat((uint8_t)((player_repeat() + 1) % 3)); break;
    }
    miniplayer_refresh();
    np_refresh();
}

static void np_seek_cb(lv_event_t *e)
{
    (void)e;
    if (s_np_seek && player_state() != PLAYER_STOPPED) {
        player_seek((uint32_t)lv_slider_get_value(s_np_seek));
    }
}

static lv_obj_t *np_btn(lv_obj_t *parent, const char *sym, const lv_font_t *font, int32_t w, int32_t h, int32_t x,
                        int32_t y, int id, lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    theme_apply_glass_button(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, np_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    lv_obj_t *l = mk_label(b, sym, font, LV_OPA_COVER);
    lv_obj_center(l);
    if (lbl_out) {
        *lbl_out = l;
    }
    return b;
}

static void np_viz_cb(lv_event_t *e)
{
    (void)e;
    if (s_open && s_np_shown) {
        music_viz_open();
    }
}

static void np_build(lv_obj_t *content)
{
    np_cleanup();
    lv_obj_clean(content);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    const int32_t w = CONTENT_W - 2 * MARGIN;

    s_np_title = mk_label(content, "", &font_vi_20, LV_OPA_COVER);
    lv_obj_set_width(s_np_title, w);
    lv_label_set_long_mode(s_np_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_pos(s_np_title, MARGIN, 12);

    s_np_artist = mk_label(content, "", &font_vi_14, LV_OPA_70);
    lv_obj_set_width(s_np_artist, w);
    lv_label_set_long_mode(s_np_artist, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(s_np_artist, MARGIN, 42);

    s_np_seek = lv_slider_create(content);
    lv_obj_set_size(s_np_seek, w, 8);
    lv_obj_set_pos(s_np_seek, MARGIN, 76);
    lv_slider_set_range(s_np_seek, 0, 1);
    lv_obj_set_style_bg_color(s_np_seek, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_np_seek, 64, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_np_seek, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_np_seek, 230, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_np_seek, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_np_seek, 4, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s_np_seek, 10);
    lv_obj_add_event_cb(s_np_seek, np_seek_cb, LV_EVENT_RELEASED, NULL);

    s_np_time = mk_label(content, "0:00 / 0:00", &font_vi_14, LV_OPA_80);
    lv_obj_set_width(s_np_time, w);
    lv_obj_set_style_text_align(s_np_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_np_time, MARGIN, 94);

    // Hang Prev / Play / Next canh giua
    const int32_t sw = 52, pw = 60, gap = 18, by = 120;
    int32_t x0 = (CONTENT_W - (2 * sw + pw + 2 * gap)) / 2;
    np_btn(content, LV_SYMBOL_PREV, &font_vi_20, sw, sw, x0, by + (pw - sw) / 2, 0, NULL);
    np_btn(content, LV_SYMBOL_PLAY, &font_vi_28, pw, pw, x0 + sw + gap, by, 1, &s_np_play_lbl);
    np_btn(content, LV_SYMBOL_NEXT, &font_vi_20, sw, sw, x0 + sw + gap + pw + gap, by + (pw - sw) / 2, 2,
           NULL);

    // Shuffle / Repeat
    const int32_t hw = (w - 16) / 2, hy = 190;
    s_np_shuf = np_btn(content, LV_SYMBOL_SHUFFLE " Shuffle", &font_vi_14, hw, 34, MARGIN, hy, 3, NULL);
    s_np_rep = np_btn(content, LV_SYMBOL_LOOP " Off", &font_vi_14, hw, 34, MARGIN + hw + 16, hy, 4,
                      &s_np_rep_lbl);

    s_np_vol = kit_volume_slider(content, w);
    lv_obj_set_pos(s_np_vol, MARGIN, 222);

    kit_title_button(content, LV_SYMBOL_EYE_OPEN, lv_color_white(), np_viz_cb, NULL);   // visualizer

    s_np_shown = true;
    np_refresh();
    s_np_timer = lv_timer_create(np_timer_cb, 250, NULL);
}

// ---------- Listener ----------

static void on_player(void)
{
    if (!s_open) {
        return;
    }
    np_refresh();
    rows_mark();
}

static void on_card(bool present)
{
    (void)present;
    if (s_open && !s_root_np) {
        list_start();
    }
}

// ---------- Vong doi ----------

static void music_create(lv_obj_t *content)
{
    s_open = true;
    s_serial++;
    s_root = content;
    s_msg = NULL;
    s_tap_idx = -1;
    s_root_np = s_pending_np;
    s_pending_np = false;
    player_add_listener(on_player);
    if (s_root_np) {
        np_build(content);
    } else {
        kit_title_button(content, LV_SYMBOL_AUDIO, lv_color_white(), now_playing_btn_cb, NULL);
        sdcard_add_listener(on_card);
        list_start();
    }
}

static void music_destroy(void)
{
    s_open = false;
    s_serial++;                      // bo ket qua quet dang bay
    player_remove_listener(on_player);
    sdcard_remove_listener(on_card);
    np_cleanup();
    rows_free();
    s_root = NULL;
    s_msg = NULL;
    s_root_np = false;
}

const app_desc_t app_music = {
    .name = "Music",
    .icon = LV_SYMBOL_AUDIO,
    .color = LV_COLOR_MAKE(0xFF, 0x37, 0x5F),
    .create = music_create,
    .destroy = music_destroy,
};

// ---------- Mo tu Files ----------

static void switch_to_music(void *arg)
{
    (void)arg;
    s_pending_np = true;
    if (app_mgr_is_open()) {
        app_mgr_close();
    }
    app_mgr_open(&app_music);
}

void music_open_file(const char *path)
{
    if (!path || !path[0]) {
        return;
    }
    char dir[PATH_LEN];
    if (snprintf(dir, sizeof(dir), "%s", path) >= (int)sizeof(dir)) {
        return;
    }
    fs_parent(dir);
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    bool sd = strncmp(path, SDCARD_ROOT, strlen(SDCARD_ROOT)) == 0;

    char (*buf)[PATH_LEN] = heap_caps_malloc((size_t)SIBLING_MAX * PATH_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        return;
    }
    int cnt = 0, start = -1;
    fs_entry_t *e = NULL;
    int n = -1;
    if (!sd || sdcard_io_begin()) {
        n = fs_list(dir, &e, SIBLING_MAX);
        if (sd) {
            sdcard_io_end();
        }
    }
    if (n > 0) {
        fs_sort(e, n);
        for (int i = 0; i < n && cnt < SIBLING_MAX; i++) {
            media_kind_t k = media_kind_of(e[i].name);
            if (e[i].is_dir || (k != MEDIA_WAV && k != MEDIA_MP3)) {
                continue;
            }
            if (snprintf(buf[cnt], PATH_LEN, "%s/%s", dir, e[i].name) >= PATH_LEN) {
                continue;
            }
            if (strcmp(e[i].name, base) == 0) {
                start = cnt;
            }
            cnt++;
        }
    }
    free(e);
    if (start < 0) {   // khong thay trong thu muc (liet ke bi cat / loi): chi phat file nay
        cnt = 0;
        start = 0;
        snprintf(buf[0], PATH_LEN, "%s", path);
        cnt = 1;
    }
    const char **ptrs = heap_caps_malloc(sizeof(char *) * (size_t)cnt, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ptrs) {
        for (int i = 0; i < cnt; i++) {
            ptrs[i] = buf[i];
        }
        esp_err_t err = player_play_list(ptrs, cnt, start);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "play_list: %s", esp_err_to_name(err));
        }
        free(ptrs);
        miniplayer_refresh();
    }
    free(buf);

    // Doi app trong lv_async_call: ham nay thuong duoc goi tu click handler cua Files (app dang bi dong)
    lv_async_call(switch_to_music, NULL);
}

