// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// App YouTube (kieu YouTube tren TV): tab Trang chu / Am nhac / Tin tuc / Da xem / Tim, danh sach
// video kem anh thu nho, bam hang -> trinh phat ngang (apps/yt_player.c). Video lay tu YouTubeServer
// tren may tinh cung Wi-Fi (sys/ytclient.h).
//
// Luong:
//   - Task LVGL so huu moi trang thai giao dien + bo nho dem (danh sach tung tab, anh thu nho).
//   - 1 task "yt_wk" (core 0, stack PSRAM) lay yeu cau tu hang doi: tai danh sach (yt_feed /
//     yt_search) hoac 1 anh thu nho (yt_thumb vao bo dem moi cap). Ket qua gui ve task LVGL bang
//     lv_async_call; task LVGL nhan quyen so huu bo dem. Task khong bao gio cham object LVGL hay
//     bo dem cua phien.
//   - `gen` tang moi lan doi tab / tim moi: yeu cau cu bi bo, ket qua cu khong ve len man hinh.
//   - Phien (ses_t) giai phong khi content bi xoa (sau anh chup hieu ung dong app), nen anh thu nho
//     con hop le trong luc chup.
//   - Lich su "Da xem": /sdcard/YouTube/history.json (mang {id,title,channel,dur}), khong co the
//     thi chi giu trong RAM.
#include "apps/apps.h"
#include "apps/yt_player.h"
#include "ui/font_vi.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "cJSON.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sys/sdcard.h"
#include "sys/wifi_mgr.h"
#include "sys/ytclient.h"
#include "ui/i18n.h"
#include "ui/kit.h"
#include "ui/theme.h"

#if (LVGL_VERSION_MAJOR > 9) || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
#define LBL_DOTS  LV_LABEL_LONG_MODE_DOTS
#define LBL_WRAP  LV_LABEL_LONG_MODE_WRAP
#else
#define LBL_DOTS  LV_LABEL_LONG_DOT
#define LBL_WRAP  LV_LABEL_LONG_WRAP
#endif

// Co trong LVGL nhung khong nam o header cong khai.
void lv_image_cache_drop(const void *src);

static const char *TAG = "youtube";

#define PSRAM_CAPS    (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define YT_RED        lv_color_hex(0xFF0033)
#define HIST_DIR      SDCARD_ROOT "/YouTube"
#define HIST_PATH     HIST_DIR "/history.json"
#define HIST_FILE_MAX (128 * 1024)

#define LIST_MAX      30        // so video moi tab / tim kiem
#define HIST_MAX      50        // lich su "Da xem"
#define ROWS_MAX      50        // max(LIST_MAX, HIST_MAX)
#define CACHE_N       80        // anh thu nho giu trong phien (> ROWS_MAX: luon co cho de day)
#define THUMB_BYTES   (YT_THUMB_W * YT_THUMB_H * 2)
#define QLEN          64        // >= ROWS_MAX + 1 yeu cau danh sach
#define ARG_LEN       256       // tu khoa tim (UTF-8) hoac id video
#define DISCOVER_MS   3000
#define WK_STACK      6144
#define WK_PRIO       3
#define WAIT_EXIT_MS  1000

#define STRIP_H       36
#define SEARCH_H      40
#define SEARCH_BTN_W  56
#define KB_H          144
#define ROW_H         80
#define ROW_PAD       4
#define ROW_GAP       6
#define LIST_PAD      6

enum { TAB_HOME, TAB_MUSIC, TAB_NEWS, TAB_HIST, TAB_SEARCH, NTAB };

static const char *const k_tab_label[NTAB] = {
    "Trang chủ", "Âm nhạc", "Tin tức", "Đã xem", "Tìm kiếm",
};
static const char *const k_feed[NTAB] = {"home", "music", "news", NULL, NULL};

// ---------------------------------------------------------------- task nen

typedef enum { RQ_LIST, RQ_THUMB } rq_kind_t;

typedef struct {
    uint8_t kind;               // rq_kind_t
    uint8_t tab;
    bool forget;                // RQ_LIST: quen may tinh cu, tim lai
    uint32_t gen;
    char arg[ARG_LEN];          // RQ_LIST tab Tim: tu khoa; RQ_THUMB: id
} rq_t;

enum { WK_RUN, WK_EXITED, WK_ORPHAN };

typedef struct {
    QueueHandle_t q;
    volatile bool stop;
    volatile uint32_t gen;      // task LVGL ghi, task nen doc
    volatile int state;         // WK_*: ai den sau thi giai phong wk_t
    uint32_t ses;               // id phien so huu
} wk_t;

enum { ERR_NONE, ERR_SERVER, ERR_MEM };

typedef struct {
    uint32_t ses, gen;
    int tab;
    int err;
    int n;
    yt_item_t *items;           // PSRAM, LIST_MAX muc; task LVGL nhan quyen so huu
} list_res_t;

typedef struct {
    uint32_t ses;
    char id[16];
    uint16_t *px;               // PSRAM THUMB_BYTES; task LVGL nhan quyen so huu
} thumb_res_t;

// ---------------------------------------------------------------- phien (task LVGL)

typedef struct {
    char id[16];
    uint16_t *px;               // NULL: o trong
    lv_image_dsc_t dsc;
    uint32_t use;               // dau thoi gian dung gan nhat (= stamp: dang hien, khong duoc bo)
} thumb_t;

typedef struct {
    uint32_t id;
    yt_item_t *items[NTAB];     // tab Da xem dung s_hist
    int n[NTAB];
    bool loaded[NTAB];
    thumb_t *cache;             // CACHE_N muc
    uint32_t stamp;             // tang moi lan dung lai danh sach
    const yt_item_t *view;      // danh sach dang hien (dung cho yt_player_open)
    int view_n;
    int nrows;
    lv_obj_t *img[ROWS_MAX];
    bool done[ROWS_MAX];        // hang da co anh thu nho
    char query[ARG_LEN];
} ses_t;

static struct {
    lv_obj_t *content;
    lv_obj_t *strip;
    lv_obj_t *tabbtn[NTAB];
    lv_obj_t *search;           // thanh tim (textarea)
    lv_obj_t *sbtn;             // nut "Tim" canh o tim
    lv_obj_t *kb;
    lv_obj_t *list;
    lv_obj_t *state;            // khung thong bao giua man
    lv_obj_t *spinner;
    lv_obj_t *msg;
    lv_obj_t *retry;
    lv_obj_t *ipbtn;            // "Nhap IP may tinh" (khac mang con: broadcast khong toi)
    lv_obj_t *ip_ta;            // o nhap IP tren trang con
    int32_t h;                  // chieu cao content
    int tab;
} s_ui;

static ses_t *s_ses;            // NULL khi app dong
static wk_t *s_wk;
static uint32_t s_ses_id;

// Lich su: giu qua cac lan mo app (anh cua file tren the, hoac chi RAM khi khong co the)
EXT_RAM_BSS_ATTR static yt_item_t s_hist[HIST_MAX];
static int s_hist_n;
static bool s_hist_loaded;

// ---------------------------------------------------------------- tien ich

static void fmt_dur(char *buf, size_t n, uint32_t s)
{
    if (s >= 3600) {
        snprintf(buf, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    } else {
        snprintf(buf, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    }
}

static bool wifi_ok(void)
{
    return wifi_mgr_get_state() == WIFI_MGR_CONNECTED;
}

// ---------------------------------------------------------------- task nen

// Gui ket qua sang task LVGL. Khong cho khoa LVGL vo han: destroy() (dang giu khoa) cho task thoat.
static bool post(wk_t *w, lv_async_cb_t cb, void *arg)
{
    while (!w->stop) {
        if (lvgl_port_lock(50)) {
            bool ok = lv_async_call(cb, arg) == LV_RESULT_OK;
            lvgl_port_unlock();
            return ok;
        }
    }
    return false;
}

static void on_list(void *arg);
static void on_thumb(void *arg);

static void do_list(wk_t *w, const rq_t *rq)
{
    list_res_t *r = heap_caps_calloc(1, sizeof(*r), PSRAM_CAPS);
    if (!r) {
        return;
    }
    r->ses = w->ses;
    r->gen = rq->gen;
    r->tab = rq->tab;
    if (rq->forget) {
        yt_forget_server();
    }
    char host[48];
    if (!yt_discover(host, sizeof(host), DISCOVER_MS)) {
        r->err = ERR_SERVER;
    } else if (!(r->items = heap_caps_calloc(LIST_MAX, sizeof(yt_item_t), PSRAM_CAPS))) {
        r->err = ERR_MEM;
    } else {
        int n = rq->tab == TAB_SEARCH ? yt_search(rq->arg, r->items, LIST_MAX)
                                      : yt_feed(k_feed[rq->tab], r->items, LIST_MAX);
        if (n < 0) {
            ESP_LOGW(TAG, "list tab %d failed (%d), server %s", rq->tab, n, host);
            yt_forget_server();   // lan sau tim lai may tinh
            r->err = ERR_SERVER;
        } else {
            r->n = n > LIST_MAX ? LIST_MAX : n;
        }
    }
    if (r->err != ERR_NONE) {
        free(r->items);
        r->items = NULL;
    }
    if (!post(w, on_list, r)) {
        free(r->items);
        free(r);
    }
}

static void do_thumb(wk_t *w, const rq_t *rq)
{
    // canh 16 byte: bo giai ma ghi thang vao, khong can bo dem trung gian
    uint16_t *px = heap_caps_aligned_alloc(16, THUMB_BYTES, PSRAM_CAPS);
    if (!px) {
        return;
    }
    if (!yt_thumb(rq->arg, px) || w->stop) {
        free(px);
        return;
    }
    thumb_res_t *r = heap_caps_calloc(1, sizeof(*r), PSRAM_CAPS);
    if (!r) {
        free(px);
        return;
    }
    r->ses = w->ses;
    strlcpy(r->id, rq->arg, sizeof(r->id));
    r->px = px;
    if (!post(w, on_thumb, r)) {
        free(r->px);
        free(r);
    }
}

static void wk_free(wk_t *w)
{
    if (w->q) {
        vQueueDeleteWithCaps(w->q);
    }
    free(w);
}

static void worker(void *arg)
{
    wk_t *w = (wk_t *)arg;
    rq_t rq;
    while (!w->stop) {
        if (xQueueReceive(w->q, &rq, pdMS_TO_TICKS(100)) != pdTRUE) {
            continue;
        }
        if (w->stop) {
            break;
        }
        if (rq.gen != w->gen) {
            continue;   // tab / tim kiem da doi
        }
        if (rq.kind == RQ_LIST) {
            do_list(w, &rq);
        } else {
            do_thumb(w, &rq);
        }
    }
    yt_jpeg_drop();   // cap trong wk_start
    if (__atomic_exchange_n(&w->state, WK_EXITED, __ATOMIC_SEQ_CST) == WK_ORPHAN) {
        wk_free(w);   // destroy() da het cho: task tu don
    }
    vTaskDeleteWithCaps(NULL);
}

static wk_t *wk_start(uint32_t ses)
{
    wk_t *w = heap_caps_calloc(1, sizeof(*w), PSRAM_CAPS);
    if (!w) {
        return NULL;
    }
    w->ses = ses;
    w->state = WK_RUN;
    w->q = xQueueCreateWithCaps(QLEN, sizeof(rq_t), PSRAM_CAPS);
    if (!w->q) {
        free(w);
        return NULL;
    }
    yt_jpeg_hold();   // worker tra lai khi thoat
    if (xTaskCreatePinnedToCoreWithCaps(worker, "yt_wk", WK_STACK, w, WK_PRIO, NULL, 0, PSRAM_CAPS) != pdPASS) {
        yt_jpeg_drop();
        wk_free(w);
        return NULL;
    }
    return w;
}

// Goi trong task LVGL (dang giu khoa): bao dung, cho toi WAIT_EXIT_MS; qua han thi task tu giai phong.
static void wk_stop(wk_t *w)
{
    if (!w) {
        return;
    }
    w->stop = true;
    for (int i = 0; i < WAIT_EXIT_MS / 10 && w->state == WK_RUN; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (__atomic_exchange_n(&w->state, WK_ORPHAN, __ATOMIC_SEQ_CST) == WK_EXITED) {
        wk_free(w);
    } else {
        ESP_LOGW(TAG, "worker still busy (network), it will clean up itself");
    }
}

// Bo moi yeu cau cu (doi tab / tim moi).
static void bump_gen(void)
{
    if (s_wk) {
        s_wk->gen++;
        xQueueReset(s_wk->q);
    }
}

static bool enqueue(rq_kind_t kind, int tab, bool forget, const char *arg)
{
    if (!s_wk) {
        return false;
    }
    rq_t rq = {.kind = (uint8_t)kind, .tab = (uint8_t)tab, .forget = forget, .gen = s_wk->gen};
    snprintf(rq.arg, sizeof(rq.arg), "%s", arg ? arg : "");
    return xQueueSend(s_wk->q, &rq, 0) == pdTRUE;
}

// ---------------------------------------------------------------- bo nho dem anh thu nho

static thumb_t *cache_find(ses_t *s, const char *id)
{
    for (int i = 0; i < CACHE_N; i++) {
        if (s->cache[i].px && strcmp(s->cache[i].id, id) == 0) {
            return &s->cache[i];
        }
    }
    return NULL;
}

static void cache_drop(thumb_t *t)
{
    if (t->px) {
        lv_image_cache_drop(&t->dsc);
        free(t->px);
        t->px = NULL;
    }
}

// Nhan px (quyen so huu). Tra muc chua anh, hoac NULL (da giai phong px).
static thumb_t *cache_put(ses_t *s, const char *id, uint16_t *px)
{
    thumb_t *t = cache_find(s, id);
    if (t) {
        free(px);   // da co (2 yeu cau cung id)
        return t;
    }
    // o trong, neu khong thi muc cu nhat khong dang hien
    for (int i = 0; i < CACHE_N; i++) {
        thumb_t *c = &s->cache[i];
        if (!c->px) {
            t = c;
            break;
        }
        if (c->use != s->stamp && (!t || c->use < t->use)) {
            t = c;
        }
    }
    if (!t) {
        free(px);
        return NULL;
    }
    cache_drop(t);
    memset(t, 0, sizeof(*t));
    snprintf(t->id, sizeof(t->id), "%s", id);
    t->px = px;
    t->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    t->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    t->dsc.header.w = YT_THUMB_W;
    t->dsc.header.h = YT_THUMB_H;
    t->dsc.header.stride = YT_THUMB_W * 2;
    t->dsc.data_size = THUMB_BYTES;
    t->dsc.data = (const uint8_t *)px;
    return t;
}

static void ses_free(ses_t *s)
{
    if (!s) {
        return;
    }
    for (int i = 0; i < NTAB; i++) {
        free(s->items[i]);
    }
    if (s->cache) {
        for (int i = 0; i < CACHE_N; i++) {
            cache_drop(&s->cache[i]);
        }
        free(s->cache);
    }
    free(s);
}

// ---------------------------------------------------------------- lich su "Da xem"

static void hist_push_back(const yt_item_t *it)
{
    if (s_hist_n >= HIST_MAX || !it->id[0]) {
        return;
    }
    for (int i = 0; i < s_hist_n; i++) {
        if (strcmp(s_hist[i].id, it->id) == 0) {
            return;
        }
    }
    s_hist[s_hist_n++] = *it;
}

// Doc file lich su (1 lan khi co the), gop sau cac muc da co trong RAM.
static void hist_load(void)
{
    if (s_hist_loaded || !sdcard_present() || !sdcard_io_begin()) {
        return;
    }
    s_hist_loaded = true;
    char *buf = NULL;
    long len = 0;
    FILE *f = fopen(HIST_PATH, "rb");
    if (f) {
        if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && len <= HIST_FILE_MAX &&
            fseek(f, 0, SEEK_SET) == 0 && (buf = heap_caps_malloc((size_t)len + 1, PSRAM_CAPS)) != NULL) {
            if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
                free(buf);
                buf = NULL;
            }
        }
        fclose(f);
    }
    sdcard_io_end();
    if (!buf) {
        return;
    }
    buf[len] = '\0';
    cJSON *root = cJSON_ParseWithLength(buf, (size_t)len);
    free(buf);
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return;
    }
    const cJSON *e;
    cJSON_ArrayForEach(e, root) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(e, "id");
        const cJSON *ti = cJSON_GetObjectItemCaseSensitive(e, "title");
        const cJSON *ch = cJSON_GetObjectItemCaseSensitive(e, "channel");
        const cJSON *du = cJSON_GetObjectItemCaseSensitive(e, "dur");
        if (!cJSON_IsString(id)) {
            continue;
        }
        yt_item_t it = {0};
        snprintf(it.id, sizeof(it.id), "%s", id->valuestring);
        snprintf(it.title, sizeof(it.title), "%s", cJSON_IsString(ti) ? ti->valuestring : "");
        snprintf(it.channel, sizeof(it.channel), "%s", cJSON_IsString(ch) ? ch->valuestring : "");
        it.dur_s = cJSON_IsNumber(du) && du->valuedouble > 0 ? (uint32_t)du->valuedouble : 0;
        hist_push_back(&it);
    }
    cJSON_Delete(root);
}

static void hist_save(void)
{
    if (!sdcard_present()) {
        return;   // khong co the: chi giu trong RAM
    }
    cJSON *root = cJSON_CreateArray();
    if (!root) {
        return;
    }
    for (int i = 0; i < s_hist_n; i++) {
        cJSON *o = cJSON_CreateObject();
        if (!o) {
            break;
        }
        cJSON_AddStringToObject(o, "id", s_hist[i].id);
        cJSON_AddStringToObject(o, "title", s_hist[i].title);
        cJSON_AddStringToObject(o, "channel", s_hist[i].channel);
        cJSON_AddNumberToObject(o, "dur", (double)s_hist[i].dur_s);
        cJSON_AddItemToArray(root, o);
    }
    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!txt) {
        return;
    }
    if (sdcard_io_begin()) {
        if (mkdir(HIST_DIR, 0775) != 0 && errno != EEXIST) {
            ESP_LOGW(TAG, "mkdir %s failed (%d)", HIST_DIR, errno);
        }
        FILE *f = fopen(HIST_PATH, "wb");
        if (f) {
            size_t n = strlen(txt);
            if (fwrite(txt, 1, n, f) != n) {
                ESP_LOGW(TAG, "history write failed");
            }
            fclose(f);
        }
        sdcard_io_end();
    }
    cJSON_free(txt);
}

static void render(const yt_item_t *items, int n);

// yt_player goi khi bat dau phat 1 muc (task LVGL)
static void played_cb(const yt_item_t *it)
{
    if (!it || !it->id[0]) {
        return;
    }
    hist_load();   // truoc khi ghi de file
    yt_item_t copy = *it;   // `it` co the tro vao s_hist
    int at = s_hist_n < HIST_MAX ? s_hist_n : HIST_MAX - 1;
    for (int i = 0; i < s_hist_n; i++) {
        if (strcmp(s_hist[i].id, copy.id) == 0) {
            at = i;
            break;
        }
    }
    memmove(&s_hist[1], &s_hist[0], (size_t)at * sizeof(yt_item_t));
    s_hist[0] = copy;
    if (at == s_hist_n) {
        s_hist_n++;
    }
    hist_save();
    if (s_ses && s_ui.list && s_ui.tab == TAB_HIST) {
        render(s_hist, s_hist_n);
    }
}

// ---------------------------------------------------------------- giao dien

typedef enum { ST_NONE, ST_LOADING, ST_MSG } st_kind_t;

static void set_state(st_kind_t k, const char *text, bool retry)
{
    if (!s_ui.state) {
        return;
    }
    if (k == ST_NONE) {
        lv_obj_add_flag(s_ui.state, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(s_ui.state, LV_OBJ_FLAG_HIDDEN);
    if (k == ST_LOADING) {
        lv_obj_remove_flag(s_ui.spinner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_ui.msg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_add_flag(s_ui.spinner, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_ui.msg, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_ui.msg, text ? text : "");
    if (retry) {
        lv_obj_remove_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ui.retry, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_ui.ipbtn) {
        if (retry && s_ui.tab != TAB_HIST) {
            lv_obj_remove_flag(s_ui.ipbtn, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_ui.ipbtn, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

// ---------------------------------------------------------------- IP may tinh (luu tren the)

#define SERVER_PATH HIST_DIR "/server.txt"

static void server_load(void)
{
    char ip[32] = "";
    if (sdcard_present() && sdcard_io_begin()) {
        FILE *f = fopen(SERVER_PATH, "r");
        if (f) {
            if (!fgets(ip, sizeof(ip), f)) {
                ip[0] = 0;
            }
            fclose(f);
        }
        sdcard_io_end();
    }
    ip[strcspn(ip, "\r\n ")] = 0;
    if (ip[0]) {
        yt_set_manual_host(ip);
    }
}

static void server_save(const char *ip)
{
    if (!sdcard_present() || !sdcard_io_begin()) {
        return;
    }
    if (mkdir(HIST_DIR, 0775) != 0 && errno != EEXIST) {
        ESP_LOGW(TAG, "mkdir %s failed (%d)", HIST_DIR, errno);
    }
    FILE *f = fopen(SERVER_PATH, "w");
    if (f) {
        fprintf(f, "%s\n", ip);
        fclose(f);
    }
    sdcard_io_end();
}

static void retry_cb(lv_event_t *e);

static void ip_ok_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_READY && lv_event_get_code(e) != LV_EVENT_CLICKED) {
        return;
    }
    if (!s_ui.ip_ta) {
        return;
    }
    char ip[32];
    snprintf(ip, sizeof(ip), "%s", lv_textarea_get_text(s_ui.ip_ta));
    ip[strcspn(ip, " ")] = 0;
    yt_set_manual_host(ip);
    server_save(ip);
    s_ui.ip_ta = NULL;
    app_mgr_pop_page();
    retry_cb(NULL);
}

static void ip_page_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *pg = app_mgr_push_page("IP máy tính");
    if (!pg) {
        return;
    }
    lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(pg, 10, 0);
    lv_obj_set_style_pad_row(pg, 8, 0);
    lv_obj_t *l = lv_label_create(pg);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LBL_WRAP);
    lv_obj_set_style_text_font(l, &font_vi_12, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_label_set_text(l, "Xem IP trong cửa sổ START.bat trên máy tính\n(dòng \"running on ...\")");
    s_ui.ip_ta = lv_textarea_create(pg);
    lv_textarea_set_one_line(s_ui.ip_ta, true);
    lv_textarea_set_accepted_chars(s_ui.ip_ta, "0123456789.");
    lv_textarea_set_max_length(s_ui.ip_ta, 15);
    lv_textarea_set_placeholder_text(s_ui.ip_ta, "192.168.1.100");
    lv_textarea_set_text(s_ui.ip_ta, yt_manual_host());
    lv_obj_set_width(s_ui.ip_ta, lv_pct(100));
    lv_obj_add_event_cb(s_ui.ip_ta, ip_ok_cb, LV_EVENT_READY, NULL);
    lv_obj_t *b = kit_button(pg, "Kết nối", YT_RED);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &font_vi_14, 0);
    lv_obj_add_event_cb(b, ip_ok_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *kb = lv_keyboard_create(lv_obj_get_parent(pg) ? pg : pg);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_NUMBER);
    lv_keyboard_set_textarea(kb, s_ui.ip_ta);
    lv_obj_set_size(kb, lv_pct(100), 150);
    kit_style_keyboard(kb);
}

static void clear_rows(void)
{
    if (s_ui.list) {
        lv_obj_clean(s_ui.list);
        lv_obj_scroll_to_y(s_ui.list, 0, LV_ANIM_OFF);
    }
    if (s_ses) {
        s_ses->nrows = 0;
        s_ses->view = NULL;
        s_ses->view_n = 0;
        memset(s_ses->img, 0, sizeof(s_ses->img));
        memset(s_ses->done, 0, sizeof(s_ses->done));
    }
}

static void row_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ses_t *s = s_ses;
    if (!s || !s->view || idx < 0 || idx >= s->view_n) {
        return;
    }
    lv_obj_t *ta = s_ui.search;
    if (s_ui.kb && !lv_obj_has_flag(s_ui.kb, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_ui.kb, LV_OBJ_FLAG_HIDDEN);
        if (ta) {
            lv_obj_remove_state(ta, LV_STATE_FOCUSED);
        }
    }
    yt_player_open(s->view, s->view_n, idx);
}

static lv_obj_t *make_row(lv_obj_t *parent, const yt_item_t *it, int idx, lv_obj_t **img_out)
{
    int32_t lh = lv_font_get_line_height(&font_vi_12);
    int32_t inner_w = THEME_SCREEN_W - 2 * LIST_PAD - 2 * ROW_PAD;
    int32_t tx = YT_THUMB_W + 6;
    int32_t tw = inner_w - tx;
    int32_t lines = (YT_THUMB_H - lh) / lh;
    if (lines > 3) {
        lines = 3;
    }
    if (lines < 1) {
        lines = 1;
    }

    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    theme_apply_glass(row);
    lv_obj_set_style_radius(row, 10, 0);
    lv_obj_set_style_pad_all(row, ROW_PAD, 0);
    lv_obj_set_style_bg_opa(row, 110, LV_STATE_PRESSED);
    lv_obj_set_size(row, lv_pct(100), ROW_H);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);

    // o xam cho toi khi co anh thu nho
    lv_obj_t *box = lv_obj_create(row);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, YT_THUMB_W, YT_THUMB_H);
    lv_obj_set_pos(box, 0, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x303030), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *img = lv_image_create(box);
    lv_obj_set_size(img, YT_THUMB_W, YT_THUMB_H);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    *img_out = img;

    lv_obj_t *t = lv_label_create(row);
    lv_obj_set_style_text_font(t, &font_vi_12, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_label_set_long_mode(t, LBL_DOTS);
    lv_obj_set_size(t, tw, lines * lh);
    lv_obj_set_pos(t, tx, 0);
    i18n_label_raw(t, it->title[0] ? it->title : it->id);

    char meta[96], d[16];
    if (it->dur_s) {
        fmt_dur(d, sizeof(d), it->dur_s);
        snprintf(meta, sizeof(meta), "%s - %s", d, it->channel);
    } else {
        snprintf(meta, sizeof(meta), "%s", it->channel);
    }
    lv_obj_t *m = lv_label_create(row);
    lv_obj_set_style_text_font(m, &font_vi_12, 0);
    lv_obj_set_style_text_color(m, lv_color_hex(0xAAAAAA), 0);
    lv_label_set_long_mode(m, LBL_DOTS);
    lv_obj_set_size(m, tw, lh);
    lv_obj_set_pos(m, tx, YT_THUMB_H - lh);
    i18n_label_raw(m, meta);
    return row;
}

// Dung lai danh sach `items` (tro vao bo nho cua phien hoac s_hist), xin anh thu nho con thieu.
static void render(const yt_item_t *items, int n)
{
    ses_t *s = s_ses;
    if (!s || !s_ui.list) {
        return;
    }
    clear_rows();
    if (n > ROWS_MAX) {
        n = ROWS_MAX;
    }
    s->stamp++;
    s->view = items;
    s->view_n = n;
    if (n <= 0) {
        bool feed = s_ui.tab != TAB_HIST && s_ui.tab != TAB_SEARCH;
        set_state(ST_MSG, "Không có video", feed);
        return;
    }
    set_state(ST_NONE, NULL, false);
    for (int i = 0; i < n; i++) {
        make_row(s_ui.list, &items[i], i, &s->img[i]);
        s->nrows = i + 1;
        thumb_t *t = cache_find(s, items[i].id);
        if (t) {
            t->use = s->stamp;
            lv_image_set_src(s->img[i], &t->dsc);
            s->done[i] = true;
        } else {
            // id trung trong cung danh sach: chi xin 1 lan
            bool dup = false;
            for (int j = 0; j < i && !dup; j++) {
                dup = strcmp(items[j].id, items[i].id) == 0;
            }
            if (!dup && !enqueue(RQ_THUMB, s_ui.tab, false, items[i].id)) {
                ESP_LOGW(TAG, "thumb queue full");
            }
        }
    }
}

static const char *const k_no_server =
    "Không thấy máy tính\nBật YouTubeServer/START.bat trên máy tính.\nKhác mạng Wi-Fi? Bấm Nhập IP máy tính.";

static void request_list(int tab, bool forget)
{
    ses_t *s = s_ses;
    if (!s) {
        return;
    }
    clear_rows();
    if (!wifi_ok()) {
        set_state(ST_MSG, "Chưa kết nối Wi-Fi", true);
        return;
    }
    if (!enqueue(RQ_LIST, tab, forget, tab == TAB_SEARCH ? s->query : NULL)) {
        set_state(ST_MSG, s_wk ? "Bận, thử lại sau" : "Hết bộ nhớ", true);
        return;
    }
    set_state(ST_LOADING, NULL, false);
}

static void on_list(void *arg)
{
    list_res_t *r = (list_res_t *)arg;
    ses_t *s = s_ses;
    bool valid = s && s_wk && r->ses == s->id && r->tab >= 0 && r->tab < NTAB && r->tab != TAB_HIST;
    bool cur = valid && r->gen == s_wk->gen && r->tab == s_ui.tab;
    // ket qua tab khac van giu lai (feed chua co) de quay lai la co ngay
    if (valid && r->err == ERR_NONE && (cur || (r->tab != TAB_SEARCH && !s->loaded[r->tab]))) {
        free(s->items[r->tab]);
        s->items[r->tab] = r->items;
        s->n[r->tab] = r->n;
        s->loaded[r->tab] = true;
        r->items = NULL;
    }
    if (cur) {
        if (r->err == ERR_SERVER) {
            set_state(ST_MSG, k_no_server, true);
        } else if (r->err == ERR_MEM) {
            set_state(ST_MSG, "Hết bộ nhớ", true);
        } else {
            render(s->items[r->tab], s->n[r->tab]);
        }
    }
    free(r->items);
    free(r);
}

static void on_thumb(void *arg)
{
    thumb_res_t *r = (thumb_res_t *)arg;
    ses_t *s = s_ses;
    if (!s || r->ses != s->id) {
        free(r->px);
        free(r);
        return;
    }
    thumb_t *t = cache_put(s, r->id, r->px);
    r->px = NULL;
    if (t && s->view) {
        for (int i = 0; i < s->nrows; i++) {
            if (!s->done[i] && s->img[i] && strcmp(s->view[i].id, r->id) == 0) {
                lv_image_set_src(s->img[i], &t->dsc);
                s->done[i] = true;
                t->use = s->stamp;
            }
        }
    }
    free(r);
}

static void style_tabs(void)
{
    for (int i = 0; i < NTAB; i++) {
        lv_obj_t *b = s_ui.tabbtn[i];
        if (!b) {
            continue;
        }
        bool on = i == s_ui.tab;
        lv_obj_set_style_bg_color(b, on ? YT_RED : lv_color_white(), 0);
        lv_obj_set_style_bg_opa(b, on ? LV_OPA_COVER : 40, 0);
    }
}

static void kb_show(bool on)
{
    if (!s_ui.kb || !s_ui.search) {
        return;
    }
    if (on) {
        lv_obj_remove_flag(s_ui.kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_state(s_ui.search, LV_STATE_FOCUSED);
        lv_obj_move_foreground(s_ui.kb);
    } else {
        lv_obj_add_flag(s_ui.kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_state(s_ui.search, LV_STATE_FOCUSED);
    }
}

static void show_tab(int tab)
{
    ses_t *s = s_ses;
    if (!s || tab < 0 || tab >= NTAB) {
        return;
    }
    s_ui.tab = tab;
    style_tabs();
    bool srch = tab == TAB_SEARCH;
    int32_t y = STRIP_H + (srch ? SEARCH_H + 4 : 0);
    if (srch) {
        lv_obj_remove_flag(s_ui.search, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ui.sbtn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ui.search, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_ui.sbtn, LV_OBJ_FLAG_HIDDEN);
        kb_show(false);
    }
    lv_obj_set_pos(s_ui.list, 0, y);
    lv_obj_set_size(s_ui.list, THEME_SCREEN_W, s_ui.h - y);
    lv_obj_set_pos(s_ui.state, 0, y);
    lv_obj_set_size(s_ui.state, THEME_SCREEN_W, s_ui.h - y);

    bump_gen();
    if (tab == TAB_HIST) {
        hist_load();
        render(s_hist, s_hist_n);
    } else if (s->loaded[tab]) {
        render(s->items[tab], s->n[tab]);
    } else if (srch && !s->query[0]) {
        clear_rows();
        set_state(ST_NONE, NULL, false);   // huong dan nam trong o tim (placeholder), khong de duoi ban phim
        kb_show(true);
    } else {
        request_list(tab, false);
    }
}

static void tab_cb(lv_event_t *e)
{
    int tab = (int)(intptr_t)lv_event_get_user_data(e);
    if (tab == s_ui.tab && tab == TAB_SEARCH) {
        kb_show(true);
        return;
    }
    show_tab(tab);
}

static void retry_cb(lv_event_t *e)
{
    (void)e;
    ses_t *s = s_ses;
    if (!s) {
        return;
    }
    int tab = s_ui.tab;
    if (tab == TAB_HIST) {
        render(s_hist, s_hist_n);
        return;
    }
    bump_gen();
    s->loaded[tab] = false;
    request_list(tab, true);
}

static void do_search(const char *q)
{
    ses_t *s = s_ses;
    if (!s || !q) {
        return;
    }
    while (*q == ' ') {
        q++;
    }
    if (!*q) {
        return;
    }
    snprintf(s->query, sizeof(s->query), "%s", q);
    size_t n = strlen(s->query);
    while (n > 0 && s->query[n - 1] == ' ') {
        s->query[--n] = '\0';
    }
    free(s->items[TAB_SEARCH]);
    s->items[TAB_SEARCH] = NULL;
    s->n[TAB_SEARCH] = 0;
    s->loaded[TAB_SEARCH] = false;
    if (s_ui.tab != TAB_SEARCH) {
        show_tab(TAB_SEARCH);   // tu gui yeu cau tim (query da dat, chua co ket qua)
    } else {
        bump_gen();
        request_list(TAB_SEARCH, false);
    }
    kb_show(false);
}

static void ta_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) {
        kb_show(true);
    } else if (code == LV_EVENT_READY) {
        do_search(lv_textarea_get_text(s_ui.search));
    }
}

static void sbtn_cb(lv_event_t *e)
{
    (void)e;
    if (s_ui.search) {
        do_search(lv_textarea_get_text(s_ui.search));
    }
}

static void kb_cb(lv_event_t *e)
{
    (void)e;
    kb_show(false);   // LV_EVENT_CANCEL
}

static lv_obj_t *make_tab_btn(lv_obj_t *parent, int i)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(b, 12, 0);
    lv_obj_set_style_bg_color(b, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b, 40, 0);
    lv_obj_set_style_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_size(b, LV_SIZE_CONTENT, STRIP_H - 8);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_add_event_cb(b, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &font_vi_14, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_label_set_text(l, k_tab_label[i]);
    lv_obj_center(l);
    return b;
}

static void build_ui(lv_obj_t *content)
{
    // thanh tab cuon ngang
    s_ui.strip = lv_obj_create(content);
    lv_obj_remove_style_all(s_ui.strip);
    lv_obj_set_size(s_ui.strip, THEME_SCREEN_W, STRIP_H);
    lv_obj_set_pos(s_ui.strip, 0, 0);
    lv_obj_set_style_pad_hor(s_ui.strip, 6, 0);
    lv_obj_set_style_pad_column(s_ui.strip, 6, 0);
    lv_obj_set_flex_flow(s_ui.strip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_ui.strip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(s_ui.strip, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(s_ui.strip, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_ui.strip, LV_OBJ_FLAG_SCROLL_ELASTIC);
    for (int i = 0; i < TAB_SEARCH; i++) {
        s_ui.tabbtn[i] = make_tab_btn(s_ui.strip, i);
    }
    // Tim kiem: nut kinh lup tren thanh tieu de (goc phai). LVGL khong co LV_SYMBOL_SEARCH: ve bang
    // 1 vong tron vien + 1 thanh xoay 45 do.
    lv_obj_t *sb = kit_title_button(content, "", lv_color_white(), tab_cb, (void *)(intptr_t)TAB_SEARCH);
    s_ui.tabbtn[TAB_SEARCH] = sb;
    lv_obj_t *ring = lv_obj_create(sb);
    lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring, 14, 14);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_border_color(ring, lv_color_white(), 0);
    lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(ring, LV_ALIGN_CENTER, -2, -2);
    lv_obj_t *hdl = lv_obj_create(sb);
    lv_obj_remove_style_all(hdl);
    lv_obj_set_size(hdl, 3, 8);
    lv_obj_set_style_radius(hdl, 1, 0);
    lv_obj_set_style_bg_color(hdl, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(hdl, LV_OPA_COVER, 0);
    lv_obj_set_style_transform_pivot_x(hdl, 1, 0);
    lv_obj_set_style_transform_pivot_y(hdl, 0, 0);
    lv_obj_set_style_transform_rotation(hdl, -450, 0);
    lv_obj_remove_flag(hdl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(hdl, LV_ALIGN_CENTER, 4, 4);

    // o tim kiem (chi tab Tim)
    lv_obj_t *ta = lv_textarea_create(content);
    s_ui.search = ta;
    lv_obj_remove_style_all(ta);
    theme_apply_glass(ta);
    lv_obj_set_style_radius(ta, 14, 0);
    lv_obj_set_style_pad_hor(ta, 12, 0);
    lv_obj_set_style_pad_ver(ta, 10, 0);
    lv_obj_set_style_text_font(ta, &font_vi_14, 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_text_opa(ta, LV_OPA_50, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_color(ta, lv_color_white(), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(ta, THEME_ACCENT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, 80);
    lv_textarea_set_placeholder_text(ta, "Nhập tên video...");
    lv_obj_set_size(ta, THEME_SCREEN_W - 16 - SEARCH_BTN_W - 6, SEARCH_H);
    lv_obj_set_pos(ta, 8, STRIP_H);
    s_ui.sbtn = kit_button(content, "Tìm", YT_RED);
    lv_obj_set_style_text_font(lv_obj_get_child(s_ui.sbtn, 0), &font_vi_14, 0);
    lv_obj_set_size(s_ui.sbtn, SEARCH_BTN_W, SEARCH_H);
    lv_obj_set_pos(s_ui.sbtn, THEME_SCREEN_W - 8 - SEARCH_BTN_W, STRIP_H);
    lv_obj_add_event_cb(s_ui.sbtn, sbtn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_ui.sbtn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_READY, NULL);
    lv_obj_add_flag(ta, LV_OBJ_FLAG_HIDDEN);

    // danh sach
    s_ui.list = lv_obj_create(content);
    lv_obj_remove_style_all(s_ui.list);
    lv_obj_set_pos(s_ui.list, 0, STRIP_H);
    lv_obj_set_size(s_ui.list, THEME_SCREEN_W, s_ui.h - STRIP_H);
    lv_obj_set_style_pad_hor(s_ui.list, LIST_PAD, 0);
    lv_obj_set_style_pad_ver(s_ui.list, 4, 0);
    lv_obj_set_style_pad_row(s_ui.list, ROW_GAP, 0);
    lv_obj_set_flex_flow(s_ui.list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_ui.list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_ui.list, LV_SCROLLBAR_MODE_ACTIVE);

    // thong bao / dang tai / thu lai
    s_ui.state = lv_obj_create(content);
    lv_obj_remove_style_all(s_ui.state);
    lv_obj_set_pos(s_ui.state, 0, STRIP_H);
    lv_obj_set_size(s_ui.state, THEME_SCREEN_W, s_ui.h - STRIP_H);
    lv_obj_set_flex_flow(s_ui.state, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_ui.state, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_ui.state, 12, 0);
    lv_obj_remove_flag(s_ui.state, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_ui.state, LV_OBJ_FLAG_HIDDEN);

    s_ui.spinner = lv_spinner_create(s_ui.state);
    lv_obj_set_size(s_ui.spinner, 40, 40);
    lv_obj_set_style_arc_width(s_ui.spinner, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_ui.spinner, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_ui.spinner, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_ui.spinner, 50, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_ui.spinner, YT_RED, LV_PART_INDICATOR);

    s_ui.msg = lv_label_create(s_ui.state);
    lv_obj_set_width(s_ui.msg, THEME_SCREEN_W - 24);
    lv_label_set_long_mode(s_ui.msg, LBL_WRAP);
    lv_obj_set_style_text_align(s_ui.msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_ui.msg, &font_vi_14, 0);
    lv_obj_set_style_text_color(s_ui.msg, lv_color_white(), 0);
    lv_label_set_text(s_ui.msg, "");

    s_ui.retry = kit_button(s_ui.state, "Thử lại", YT_RED);
    lv_obj_set_style_text_font(lv_obj_get_child(s_ui.retry, 0), &font_vi_14, 0);
    lv_obj_add_event_cb(s_ui.retry, retry_cb, LV_EVENT_CLICKED, NULL);
    s_ui.ipbtn = kit_button(s_ui.state, "Nhập IP máy tính", lv_color_hex(0x555555));
    lv_obj_set_style_text_font(lv_obj_get_child(s_ui.ipbtn, 0), &font_vi_14, 0);
    lv_obj_add_event_cb(s_ui.ipbtn, ip_page_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_ui.ipbtn, LV_OBJ_FLAG_HIDDEN);

    // ban phim (Telex qua kit_style_keyboard)
    s_ui.kb = lv_keyboard_create(content);
    lv_keyboard_set_mode(s_ui.kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(s_ui.kb, true);
    lv_keyboard_set_textarea(s_ui.kb, ta);
    lv_obj_set_size(s_ui.kb, THEME_SCREEN_W, KB_H);
    lv_obj_align(s_ui.kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    kit_style_keyboard(s_ui.kb);
    lv_obj_set_style_bg_color(s_ui.kb, lv_color_hex(0x111111), 0);
    lv_obj_set_style_bg_opa(s_ui.kb, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_ui.kb, kb_cb, LV_EVENT_CANCEL, NULL);
    lv_obj_add_flag(s_ui.kb, LV_OBJ_FLAG_HIDDEN);
}

// ---------------------------------------------------------------- create / destroy

static void content_deleted_cb(lv_event_t *e)
{
    ses_t *s = (ses_t *)lv_event_get_user_data(e);
    if (s_ses == s) {
        s_ses = NULL;
    }
    ses_free(s);   // object da het hien: giai phong anh thu nho
    if (s_ui.content == lv_event_get_target(e)) {
        memset(&s_ui, 0, sizeof(s_ui));
    }
}

static void youtube_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.content = content;
    if (!yt_manual_host()[0]) {
        server_load();
    }
    s_ui.tab = TAB_HOME;

    ses_t *s = heap_caps_calloc(1, sizeof(ses_t), PSRAM_CAPS);
    if (s) {
        s->cache = heap_caps_calloc(CACHE_N, sizeof(thumb_t), PSRAM_CAPS);
        if (!s->cache) {
            free(s);
            s = NULL;
        }
    }
    if (s) {
        s->id = ++s_ses_id;
    }
    s_ses = s;
    lv_obj_add_event_cb(content, content_deleted_cb, LV_EVENT_DELETE, s);

    lv_obj_set_style_pad_all(content, 0, 0);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_text_font(content, &font_vi_14, 0);
    lv_obj_update_layout(content);
    s_ui.h = lv_obj_get_content_height(content);
    if (s_ui.h < STRIP_H + ROW_H) {
        s_ui.h = 256;
    }

    if (!s) {
        lv_obj_t *l = lv_label_create(content);
        lv_label_set_text(l, "Hết bộ nhớ");
        lv_obj_center(l);
        return;
    }
    build_ui(content);
    s_wk = wk_start(s->id);
    yt_player_set_played_cb(played_cb);
    show_tab(TAB_HOME);
}

static void youtube_destroy(void)
{
    yt_player_set_played_cb(NULL);
    wk_t *w = s_wk;
    s_wk = NULL;
    wk_stop(w);   // sau day task khong gui gi moi; ket qua dang cho thi bi bo (s_ses == NULL)
    // ses_t (anh thu nho) giai phong khi content bi xoa: anh chup hieu ung dong van can no.
    s_ses = NULL;
    memset(&s_ui, 0, sizeof(s_ui));
}

const app_desc_t app_youtube = {
    .name = "YouTube",
    .icon = LV_SYMBOL_PLAY,
    .color = LV_COLOR_MAKE(0xFF, 0x00, 0x33),
    .create = youtube_create,
    .destroy = youtube_destroy,
};
