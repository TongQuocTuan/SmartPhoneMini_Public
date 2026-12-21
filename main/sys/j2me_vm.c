// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Port nano_j2me cho ES3C28P + task chay MIDlet. Xem j2me_vm.h.
//
// Bo nho: moi cap phat cua VM (heap Java, lop, anh, framebuffer) vao PSRAM qua port alloc,
// va tu choi neu PSRAM trong con duoi J2ME_RESERVE (256 KB) -> VM bao OutOfMemoryError thay vi
// lam doi he thong. Task VM co stack PSRAM: khong ghi flash/NVS/SPIFFS (RMS ghi len the nho).
#include "sys/j2me_vm.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "sys/j2me_net.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nj2me/nj.h"
#include "sys/audio.h"
#include "sys/j2me_keys.h"
#include "sys/sdcard.h"
#include "sys/sdstore.h"

static const char *TAG = "j2me";

// Diamond Rush (240x320) do tren mach: can heap Java ~2.2 MB (anh ARGB nam trong heap, GC khong
// don nen can khoang lien tuc o cuoi heap); ngoai heap dinh ~1.9 MB luc nap (lop, static, the
// giai ma PNG 307 KB). PSRAM chi con ~4.3 MB sau khi chep jar, nen reserve 1 MB cu khong vua.
// Heap 2.22 MB khi trong 4.29 MB: dinh luc nap con trong ~300 KB (> reserve).
#define J2ME_VM_OVERHEAD  (1760u * 1024u)        // lop, static, anh, framebuffer ngoai heap Java
#define J2ME_HEAP_MAX     (4u * 1024u * 1024u)
#define J2ME_HEAP_MIN     (768u * 1024u)
#define J2ME_JAR_MAX      (4u * 1024u * 1024u)
#define J2ME_TASK_STACK   (64 * 1024)                 // PSRAM; long chuoi goi Java<->native
// Muc 1: o muc IDLE task VM chia luot voi IDLE0 (hook idle cho toi tick sau) nen chi duoc ~50%
// CPU, game ~2 khung/s. IDLE/watchdog van chay nho vTaskDelay(1) moi J2ME_YIELD_MS trong
// input_poll. The nho cung muc 1 (chia luot), player 5, Wi-Fi va LVGL (4, core 1) uu tien hon.
#define J2ME_TASK_PRIO    1
#define J2ME_TASK_CORE    0
#define J2ME_YIELD_MS     50                      // nhuong CPU cho IDLE/sdcard it nhat moi 50 ms
#define J2ME_DEF_W        240
#define J2ME_DEF_H        320
#define DETECT_WINDOW_MS  4000                    // do vung ve trong 4 s dau (tinh tu khung co hinh)
#define DETECT_MIN_FRAMES 20                      // ...va it nhat 20 khung
#define DETECT_MAX_MS     12000                   // het han du chua du khung
#define DETECT_WATCH_EVERY 30                     // da cat: cu 30 khung kiem tra phan ngoai

// ---------------------------------------------------------------- ham thuan

void j2me_fit(int src_w, int src_h, int box_w, int box_h, int *out_w, int *out_h)
{
    if (src_w <= 0 || src_h <= 0 || box_w <= 0 || box_h <= 0) {
        *out_w = box_w > 0 ? box_w : 1;
        *out_h = box_h > 0 ? box_h : 1;
        return;
    }
    // So sanh box_w/src_w voi box_h/src_h bang so nguyen.
    int w, h;
    if ((int64_t)box_w * src_h <= (int64_t)box_h * src_w) {
        w = box_w;
        h = (int)((int64_t)src_h * box_w / src_w);
    } else {
        h = box_h;
        w = (int)((int64_t)src_w * box_h / src_h);
    }
    *out_w = w < 1 ? 1 : w;
    *out_h = h < 1 ? 1 : h;
}

bool j2me_parse_size(const char *s, int *w, int *h)
{
    if (!s) {
        return false;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    char *end;
    long a = strtol(s, &end, 10);
    if (end == s) {
        return false;
    }
    s = end;
    while (*s == ' ') {
        s++;
    }
    if (*s != ',' && *s != 'x' && *s != 'X' && *s != '*') {
        return false;
    }
    s++;
    while (*s == ' ') {
        s++;
    }
    long b = strtol(s, &end, 10);
    if (end == s) {
        return false;
    }
    if (a < 64 || a > 480 || b < 64 || b > 480) {
        return false;
    }
    *w = (int)a;
    *h = (int)b;
    return true;
}

bool j2me_map_point(int dx, int dy, int dst_w, int dst_h, int vx, int vy, int vw, int vh,
                    int *gx, int *gy)
{
    if (dst_w <= 0 || dst_h <= 0 || vw <= 0 || vh <= 0 || dx < 0 || dy < 0 || dx >= dst_w ||
        dy >= dst_h) {
        return false;
    }
    int x = (int)(((int64_t)(2 * dx + 1) * vw) / (2 * dst_w));
    int y = (int)(((int64_t)(2 * dy + 1) * vh) / (2 * dst_h));
    *gx = vx + (x < vw ? x : vw - 1);
    *gy = vy + (y < vh ? y : vh - 1);
    return true;
}

bool j2me_detect_crop(int x0, int y0, int x1, int y1, int cw, int ch, int *vw, int *vh)
{
    if (x1 <= x0 || y1 <= y0 || cw <= 0 || ch <= 0) {
        return false;
    }
    if (x0 > cw / 16 || y0 > ch / 16) {
        return false;   // khong bam goc tren-trai: game ve giua/khap man, khong cat
    }
    int ox, oy, ow, oh;
    if (!nj_detect_snap(0, 0, x1, y1, cw, ch, &ox, &oy, &ow, &oh)) {
        return false;
    }
    if ((ow >= cw && oh >= ch) || x1 > ow || y1 > oh) {
        return false;   // la ca man, hoac da ve ra ngoai man hinh khop
    }
    *vw = ow;
    *vh = oh;
    return true;
}

int j2me_key_to_nj(int code)
{
    if (code >= J2ME_KEY_NUM0 && code <= J2ME_KEY_NUM9) {
        return NJ_KEY_0 + (code - J2ME_KEY_NUM0);
    }
    switch (code) {
    case J2ME_KEY_STAR:  return NJ_KEY_STAR;
    case J2ME_KEY_POUND: return NJ_KEY_POUND;
    case J2ME_KEY_UP:    return NJ_KEY_UP;
    case J2ME_KEY_DOWN:  return NJ_KEY_DOWN;
    case J2ME_KEY_LEFT:  return NJ_KEY_LEFT;
    case J2ME_KEY_RIGHT: return NJ_KEY_RIGHT;
    case J2ME_KEY_FIRE:  return NJ_KEY_FIRE;
    case J2ME_KEY_LSK:   return NJ_KEY_SOFT_LEFT;
    case J2ME_KEY_RSK:   return NJ_KEY_SOFT_RIGHT;
    default:             return NJ_KEY_NONE;
    }
}

size_t j2me_heap_budget(size_t psram_free, size_t largest_block, size_t jar_size)
{
    size_t need = (size_t)J2ME_RESERVE + J2ME_VM_OVERHEAD + jar_size;
    if (psram_free <= need) {
        return 0;
    }
    size_t heap = psram_free - need;
    if (largest_block < 64u * 1024u) {
        return 0;
    }
    if (heap > largest_block - 64u * 1024u) {
        heap = largest_block - 64u * 1024u;
    }
    if (heap > J2ME_HEAP_MAX) {
        heap = J2ME_HEAP_MAX;
    }
    heap &= ~(size_t)15u;
    return heap < J2ME_HEAP_MIN ? 0 : heap;
}

// ---- doc file .class (chi tim pointerPressed(II)V) ----

static bool cls_u2(const uint8_t *b, size_t n, size_t *o, uint32_t *v)
{
    if (*o + 2 > n) {
        return false;
    }
    *v = ((uint32_t)b[*o] << 8) | b[*o + 1];
    *o += 2;
    return true;
}

static bool cls_u4(const uint8_t *b, size_t n, size_t *o, uint32_t *v)
{
    if (*o + 4 > n) {
        return false;
    }
    *v = ((uint32_t)b[*o] << 24) | ((uint32_t)b[*o + 1] << 16) | ((uint32_t)b[*o + 2] << 8) | b[*o + 3];
    *o += 4;
    return true;
}

static bool cls_skip_attrs(const uint8_t *b, size_t n, size_t *o)
{
    uint32_t cnt, len, t;
    if (!cls_u2(b, n, o, &cnt)) {
        return false;
    }
    while (cnt--) {
        if (!cls_u2(b, n, o, &t) || !cls_u4(b, n, o, &len) || len > n - *o) {
            return false;
        }
        *o += len;
    }
    return true;
}

int j2me_class_pointer_body(const uint8_t *b, size_t n)
{
    size_t o = 8;
    uint32_t cp, v;
    if (!b || n < 10 || b[0] != 0xCA || b[1] != 0xFE || b[2] != 0xBA || b[3] != 0xBE || !cls_u2(b, n, &o, &cp)) {
        return -1;
    }
    uint32_t i_name = 0, i_desc = 0, i_code = 0;   // chi so Utf8 "pointerPressed", "(II)V", "Code"
    for (uint32_t i = 1; i < cp; i++) {
        if (o >= n) {
            return -1;
        }
        uint8_t tag = b[o++];
        size_t skip;
        switch (tag) {
        case 1: {   // Utf8
            uint32_t l;
            if (!cls_u2(b, n, &o, &l) || l > n - o) {
                return -1;
            }
            if (l == 14 && memcmp(b + o, "pointerPressed", 14) == 0) {
                i_name = i;
            } else if (l == 5 && memcmp(b + o, "(II)V", 5) == 0) {
                i_desc = i;
            } else if (l == 4 && memcmp(b + o, "Code", 4) == 0) {
                i_code = i;
            }
            skip = l;
            break;
        }
        case 7: case 8: case 16: case 19: case 20: skip = 2; break;
        case 15: skip = 3; break;
        case 3: case 4: case 9: case 10: case 11: case 12: case 17: case 18: skip = 4; break;
        case 5: case 6: skip = 8; i++; break;   // long/double chiem hai o
        default: return -1;
        }
        if (skip > n - o) {
            return -1;
        }
        o += skip;
    }
    if (!i_name || !i_desc) {
        return -1;   // lop nay khong dinh nghia pointerPressed(int,int)
    }
    uint32_t cnt;
    o += 6;   // access, this, super
    if (!cls_u2(b, n, &o, &cnt) || cnt * 2u > n - o) {
        return -1;
    }
    o += cnt * 2u;   // interfaces
    if (!cls_u2(b, n, &o, &cnt)) {
        return -1;
    }
    while (cnt--) {   // fields
        if (o + 6 > n) {
            return -1;
        }
        o += 6;
        if (!cls_skip_attrs(b, n, &o)) {
            return -1;
        }
    }
    if (!cls_u2(b, n, &o, &cnt)) {
        return -1;
    }
    while (cnt--) {   // methods
        uint32_t acc, nm, ds, ac;
        if (!cls_u2(b, n, &o, &acc) || !cls_u2(b, n, &o, &nm) || !cls_u2(b, n, &o, &ds) || !cls_u2(b, n, &o, &ac)) {
            return -1;
        }
        bool hit = nm == i_name && ds == i_desc;
        int code = 0;   // abstract/native: khong co Code
        while (ac--) {
            uint32_t an, len;
            if (!cls_u2(b, n, &o, &an) || !cls_u4(b, n, &o, &len) || len > n - o) {
                return -1;
            }
            if (hit && an == i_code && i_code && len >= 8) {
                size_t c = o + 4;   // bo max_stack, max_locals
                if (cls_u4(b, n, &c, &v)) {
                    code = (int)(v > 0x7FFFFFFF ? 0x7FFFFFFF : v);
                }
            }
            o += len;
        }
        if (hit) {
            return code;
        }
    }
    return -1;
}

// ---------------------------------------------------------------- trang thai

typedef struct {
    // Cau hinh lan chay
    char jar_path[160];
    char rms_dir[48];
    uint32_t game_id;
    int area_w, area_h;

    // Port
    nj_vm *vm;
    int game_w, game_h;
    uint16_t *fb;              // framebuffer cua game (VM ve vao)
    int64_t last_block_us;     // lan cuoi task VM nhuong CPU
    bool stop_sent;
    int open_files;            // file RMS dang mo (giu sdcard_io_begin)

    // Bo dem dich (thu/phong), doi truoc/sau duoi s_mtx
    uint16_t *dst[2];
    size_t dst_bytes;          // dung luong moi bo dem
    int dst_w, dst_h;
    int view_x, view_y, view_w, view_h;   // vung cua framebuffer duoc hien (mac dinh: ca man)

    // Tu do kich thuoc (chi task VM doc/ghi; view_* doi duoi s_mtx)
    bool det_on;               // dang do (game khong khai kich thuoc trong manifest)
    bool det_force;            // lan present toi phai kiem tra phan ngoai (xem p_present_argb)
    uint32_t argb_n;           // so khung da hien thang tu canvas ARGB
    bool det_cropped;          // dang cat, canh chung game ve ra ngoai
    int64_t det_start_us;      // khung co hinh dau tien
    int64_t det_first_us;      // lan present dau tien
    int det_frames;
    int det_x0, det_y0, det_x1, det_y1;   // hop bao diem khac 0 (x1, y1 khong tinh)
    int front;                 // chi so bo dem UI dang hien
    bool fresh;                // back co khung moi chua doi
    bool ui_attached;
    bool vm_alive;

    // Bo cuc (task VM quyet dinh sau khi doc jar; UI doc qua j2me_vm_layout, duoi s_mtx)
    bool lay_ready;
    bool lay_full;             // game cam ung: toan man, an ban phim
    bool lay_land;             // ... va man ngang (xoay man hinh)
    int kp_w, kp_h;            // vung game khi co ban phim (tham so start)
    size_t jar_len;

    // Ket qua
    j2me_end_t end;
    char msg[96];
} vm_state_t;

static EXT_RAM_BSS_ATTR vm_state_t s_st;
static SemaphoreHandle_t s_mtx;            // tao mot lan, khong xoa
static volatile bool s_busy;               // task con song
static volatile bool s_done;               // nj_run da tra ve
static volatile bool s_stop_req;
static bool s_host_oom;                    // p_alloc tu choi trong lan chay nay (chi log lan dau)

static void free_dst_locked(void)
{
    if (!s_st.ui_attached && !s_st.vm_alive) {
        heap_caps_free(s_st.dst[0]);
        heap_caps_free(s_st.dst[1]);
        s_st.dst[0] = s_st.dst[1] = NULL;
    }
}

// ---------------------------------------------------------------- nj_port

static nj_u4 p_millis(void *ud)
{
    (void)ud;
    return (nj_u4)(esp_timer_get_time() / 1000);
}

// Thong ke luong cua nano_j2me (nj_thread.c, ESP_PLATFORM)
extern volatile unsigned nj_dbg_threads_live, nj_dbg_threads_peak;
extern volatile unsigned nj_dbg_stack_hwm, nj_dbg_frames_hwm;

static void *p_alloc(void *ud, nj_size n)
{
    (void)ud;
    if (n == 0) {
        n = 1;
    }
    size_t free_now = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (free_now < (size_t)n || free_now - (size_t)n < J2ME_RESERVE) {
        if (!s_host_oom) {
            ESP_LOGW(TAG, "host alloc %u B failed (psram free %u, largest %u, threads %u, http %d)",
                     (unsigned)n, (unsigned)free_now,
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
                     nj_dbg_threads_live, j2me_net_http_live());
        }
        s_host_oom = true;
        return NULL;   // giu >= J2ME_RESERVE PSRAM cho he thong; VM bao OutOfMemoryError
    }
    return heap_caps_aligned_alloc(NJ_OBJ_ALIGN, (size_t)n, MALLOC_CAP_SPIRAM);
}

static void canvas_wait(void);

static void p_free(void *ud, void *p)
{
    (void)ud;
    canvas_wait();   // bo dem Canvas co the dang duoc chep tren core 1
    heap_caps_free(p);
}

static void mark_blocked(void)
{
    s_st.last_block_us = esp_timer_get_time();
}

static volatile uint64_t s_vm_idle_us;   // thoi gian task VM ngu (game cho / khong co luong chay)

static void p_idle(void *ud)
{
    (void)ud;
    int64_t t0 = esp_timer_get_time();
    vTaskDelay(1);
    mark_blocked();
    s_vm_idle_us += (uint64_t)(s_st.last_block_us - t0);
    // paint() dai goi tu C (pump_resume) khong qua p_input_poll: nut X van dung duoc VM
    if (s_stop_req && s_st.vm && !s_st.stop_sent) {
        s_st.stop_sent = true;
        nj_vm_stop_reason(s_st.vm, 0, "stopped by the phone");
    }
}

static void p_sleep_ms(void *ud, nj_u4 ms)
{
    (void)ud;
    int64_t t0 = esp_timer_get_time();
    TickType_t t = pdMS_TO_TICKS(ms);
    vTaskDelay(t ? t : 1);
    mark_blocked();
    s_vm_idle_us += (uint64_t)(s_st.last_block_us - t0);
}

static void p_log(void *ud, int level, const char *msg)
{
    (void)ud;
    if (!msg) {
        return;
    }
    switch (level) {
    case 0:
        ESP_LOGE(TAG, "%s", msg);
        // Loi dau tien thuong la nguyen nhan goc (vd. "startApp() threw ...").
        if (!s_stop_req && !s_st.msg[0]) {
            strlcpy(s_st.msg, msg, sizeof(s_st.msg));
        }
        break;
    case 1:  ESP_LOGW(TAG, "%s", msg); break;
    default: break;
    }
}

static int p_now(void *ud, nj_datetime *out)
{
    (void)ud;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    time_t t = tv.tv_sec;
    struct tm lt, gt;
    localtime_r(&t, &lt);
    if (lt.tm_year + 1900 < 2024) {
        return 0;   // chua co gio that (chua dong bo SNTP)
    }
    gmtime_r(&t, &gt);
    out->year = lt.tm_year + 1900;
    out->month = lt.tm_mon;
    out->day = lt.tm_mday;
    out->hour = lt.tm_hour;
    out->minute = lt.tm_min;
    out->second = lt.tm_sec;
    out->millis = (nj_s4)(tv.tv_usec / 1000);
    out->weekday = lt.tm_wday;
    // Lech mui gio (phut): so sanh gio dia phuong va UTC cua cung thoi diem.
    int dmin = (lt.tm_hour - gt.tm_hour) * 60 + (lt.tm_min - gt.tm_min);
    int dday = lt.tm_yday - gt.tm_yday;
    if (dday > 1 || dday < -1) {
        dday = dday > 0 ? -1 : 1;   // qua nam
    }
    out->tz_offset = dmin + dday * 1440;
    return 1;
}

static int p_display_init(void *ud, int *w, int *h, int *stride, void **px)
{
    (void)ud;
    if (!s_st.fb) {
        size_t bytes = (size_t)s_st.game_w * s_st.game_h * 2u;
        s_st.fb = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM);
        if (!s_st.fb) {
            ESP_LOGE(TAG, "no memory for the framebuffer (%u bytes)", (unsigned)bytes);
            return -1;
        }
    }
    *w = s_st.game_w;
    *h = s_st.game_h;
    *stride = s_st.game_w * 2;
    *px = s_st.fb;
    return NJ_PIXFMT_RGB565;
}

// Hop bao diem anh khac den (0x0000) trong fb: vung game chua ve giu nguyen 0 (calloc).
static bool fb_bbox(int *x0, int *y0, int *x1, int *y1)
{
    const int w = s_st.game_w, h = s_st.game_h;
    int bx0 = w, by0 = h, bx1 = 0, by1 = 0;
    for (int y = 0; y < h; y++) {
        const uint16_t *row = s_st.fb + (size_t)y * w;
        int l = 0;
        while (l < w && row[l] == 0) {
            l++;
        }
        if (l == w) {
            continue;
        }
        int r = w - 1;
        while (row[r] == 0) {
            r--;
        }
        if (l < bx0) bx0 = l;
        if (r + 1 > bx1) bx1 = r + 1;
        if (y < by0) by0 = y;
        by1 = y + 1;
    }
    if (bx1 == 0) {
        return false;
    }
    *x0 = bx0;
    *y0 = by0;
    *x1 = bx1;
    *y1 = by1;
    return true;
}

// Co diem khac 0 ngoai (0, 0, vw, vh)?
static bool fb_outside(int vw, int vh)
{
    const int w = s_st.game_w, h = s_st.game_h;
    for (int y = 0; y < h; y++) {
        const uint16_t *row = s_st.fb + (size_t)y * w;
        for (int x = (y < vh ? vw : 0); x < w; x++) {
            if (row[x]) {
                return true;
            }
        }
    }
    return false;
}

static void set_view(int vx, int vy, int vw, int vh)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_st.view_x = vx;
    s_st.view_y = vy;
    s_st.view_w = vw;
    s_st.view_h = vh;
    j2me_fit(vw, vh, s_st.area_w, s_st.area_h, &s_st.dst_w, &s_st.dst_h);
    s_st.fresh = false;
    xSemaphoreGive(s_mtx);
}

// Goi o dau moi present (task VM).
static void detect_step(void)
{
    if (s_st.det_cropped) {
        bool due = ++s_st.det_frames % DETECT_WATCH_EVERY == 0 || s_st.det_force;
        s_st.det_force = false;
        if (due && fb_outside(s_st.view_w, s_st.view_h)) {
            ESP_LOGI(TAG, "game drew outside %dx%d: showing the full %dx%d screen", s_st.view_w,
                     s_st.view_h, s_st.game_w, s_st.game_h);
            s_st.det_cropped = false;
            set_view(0, 0, s_st.game_w, s_st.game_h);
        }
        return;
    }
    if (!s_st.det_on) {
        return;
    }
    int64_t now = esp_timer_get_time();
    if (!s_st.det_first_us) {
        s_st.det_first_us = now;
    }
    int x0, y0, x1, y1;
    if (fb_bbox(&x0, &y0, &x1, &y1)) {
        if (!s_st.det_start_us) {
            s_st.det_start_us = now;
            s_st.det_x0 = x0;
            s_st.det_y0 = y0;
            s_st.det_x1 = x1;
            s_st.det_y1 = y1;
        } else {
            if (x0 < s_st.det_x0) s_st.det_x0 = x0;
            if (y0 < s_st.det_y0) s_st.det_y0 = y0;
            if (x1 > s_st.det_x1) s_st.det_x1 = x1;
            if (y1 > s_st.det_y1) s_st.det_y1 = y1;
        }
        s_st.det_frames++;
    }
    bool window_done = s_st.det_start_us && now - s_st.det_start_us >= DETECT_WINDOW_MS * 1000LL &&
                       s_st.det_frames >= DETECT_MIN_FRAMES;
    if (!window_done && now - s_st.det_first_us < DETECT_MAX_MS * 1000LL) {
        return;
    }
    s_st.det_on = false;
    int vw, vh;
    if (s_st.det_start_us &&
        j2me_detect_crop(s_st.det_x0, s_st.det_y0, s_st.det_x1, s_st.det_y1, s_st.game_w,
                         s_st.game_h, &vw, &vh)) {
        ESP_LOGI(TAG, "drawn area %d,%d-%d,%d: game looks like %dx%d, cropping", s_st.det_x0,
                 s_st.det_y0, s_st.det_x1, s_st.det_y1, vw, vh);
        s_st.det_cropped = true;
        s_st.det_frames = 0;
        set_view(0, 0, vw, vh);
    } else {
        ESP_LOGI(TAG, "drawn area %d,%d-%d,%d: keeping the full screen", s_st.det_x0, s_st.det_y0,
                 s_st.det_x1, s_st.det_y1);
    }
}

// Thong ke in khi VM dung: so khung + thoi gian present.
static volatile uint32_t s_vm_frames;
static volatile uint64_t s_vm_present_us;

static void p_present_(int x, int y, int w, int h);
static void p_present(void *ud, int x, int y, int w, int h)
{
    (void)ud;
    int64_t t0 = esp_timer_get_time();
    p_present_(x, y, w, h);
    s_vm_present_us += (uint64_t)(esp_timer_get_time() - t0);
    s_vm_frames++;
}

// Thu/phong ca khung (nearest) vao bo dem sau. Ca khung moi lan: hai bo dem luan phien nen
// cap nhat tung phan se de lai noi dung cu cua khung truoc nua.
static void p_present_(int x, int y, int w, int h)
{
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    if (!s_st.fb || !s_mtx) {
        return;
    }
    detect_step();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    uint16_t *back = s_st.dst[s_st.front ^ 1];
    if (back) {
        const int sw = s_st.game_w;
        const int vw = s_st.view_w, vh = s_st.view_h;
        const int dw = s_st.dst_w, dh = s_st.dst_h;
        const uint32_t xstep = ((uint32_t)vw << 16) / (uint32_t)dw;
        const uint32_t ystep = ((uint32_t)vh << 16) / (uint32_t)dh;
        const uint16_t *base = s_st.fb + (size_t)s_st.view_y * sw + s_st.view_x;
        if (dw == vw && dh == vh) {
            // 1:1 (game toan man 240x320, khong cat): chep tung dong, khong tinh toa do tung diem
            if (dw == sw) {
                memcpy(back, base, (size_t)dw * dh * 2u);
            } else {
                for (int dy = 0; dy < dh; dy++) {
                    memcpy(back + (size_t)dy * dw, base + (size_t)dy * sw, (size_t)dw * 2u);
                }
            }
            s_st.fresh = true;
            xSemaphoreGive(s_mtx);
            return;
        }
        uint32_t sy = ystep >> 1;
        for (int dy = 0; dy < dh; dy++, sy += ystep) {
            const uint16_t *srow = base + (size_t)(sy >> 16) * sw;
            uint16_t *drow = back + (size_t)dy * dw;
            uint32_t sx = xstep >> 1;
            for (int dx = 0; dx < dw; dx++, sx += xstep) {
                drow[dx] = srow[sx >> 16];
            }
        }
        s_st.fresh = true;
    }
    xSemaphoreGive(s_mtx);
}

// Chuyen 1 diem ARGB8888 sang RGB565.
static inline uint16_t argb_565(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xF800u) | ((c >> 5) & 0x07E0u) | ((c >> 3) & 0x001Fu));
}

// Hien Canvas thang tu bo dem ARGB cua no: doi mau va thu/phong mot luot vao bo dem sau, bo qua
// buoc VM doi ca khung sang fb RGB565 (~27 ms/khung o 240x320). fb khong duoc cap nhat nen
// tra 0 (VM di duong cu, cap nhat fb) khi dang do kich thuoc va cu 32 khung mot lan (de canh
// game ve ra ngoai vung cat, anh thumbnail dev).
static int p_present_argb(void *ud, const nj_u4 *px, int w, int h)
{
    (void)ud;
    if (!s_st.fb || !s_mtx || s_st.det_on || w != s_st.game_w || h != s_st.game_h) {
        return 0;
    }
    if ((++s_st.argb_n & 31u) == 0) {
        s_st.det_force = true;
        return 0;
    }
    int64_t t0 = esp_timer_get_time();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    uint16_t *back = s_st.dst[s_st.front ^ 1];
    if (back) {
        const int vw = s_st.view_w, vh = s_st.view_h;
        const int dw = s_st.dst_w, dh = s_st.dst_h;
        const uint32_t *base = (const uint32_t *)px + (size_t)s_st.view_y * w + s_st.view_x;
        if (dw == vw && dh == vh) {
            for (int dy = 0; dy < dh; dy++) {
                const uint32_t *s = base + (size_t)dy * w;
                uint32_t *d = (uint32_t *)(void *)(back + (size_t)dy * dw);
                int x = 0;
                if ((((uintptr_t)d) & 3u) == 0) {
                    for (; x + 1 < dw; x += 2) {
                        *d++ = (uint32_t)argb_565(s[x]) | ((uint32_t)argb_565(s[x + 1]) << 16);
                    }
                }
                for (; x < dw; x++) {
                    back[(size_t)dy * dw + x] = argb_565(s[x]);
                }
            }
        } else {
            const uint32_t xstep = ((uint32_t)vw << 16) / (uint32_t)dw;
            const uint32_t ystep = ((uint32_t)vh << 16) / (uint32_t)dh;
            uint32_t sy = ystep >> 1;
            for (int dy = 0; dy < dh; dy++, sy += ystep) {
                const uint32_t *srow = base + (size_t)(sy >> 16) * w;
                uint16_t *drow = back + (size_t)dy * dw;
                uint32_t sx = xstep >> 1;
                for (int dx = 0; dx < dw; dx++, sx += xstep) {
                    drow[dx] = argb_565(srow[sx >> 16]);
                }
            }
        }
        s_st.fresh = true;
    }
    xSemaphoreGive(s_mtx);
    s_vm_present_us += (uint64_t)(esp_timer_get_time() - t0);
    s_vm_frames++;
    return 1;
}

// Nhu p_present_argb cho Canvas co bo dem RGB565 (NJ_CANVAS_RGB565): 1:1 thi chep dong, khac thi
// thu/phong nearest; khong doi mau. Goi duoi s_mtx.
static void present565_copy_locked(const nj_u2 *px, int w)
{
    uint16_t *back = s_st.dst[s_st.front ^ 1];
    if (!back) {
        return;
    }
    const int vw = s_st.view_w, vh = s_st.view_h;
    const int dw = s_st.dst_w, dh = s_st.dst_h;
    const uint16_t *base = (const uint16_t *)px + (size_t)s_st.view_y * w + s_st.view_x;
    if (dw == vw && dh == vh) {
        if (dw == w) {
            memcpy(back, base, (size_t)dw * dh * 2u);
        } else {
            for (int dy = 0; dy < dh; dy++) {
                memcpy(back + (size_t)dy * dw, base + (size_t)dy * w, (size_t)dw * 2u);
            }
        }
    } else {
        const uint32_t xstep = ((uint32_t)vw << 16) / (uint32_t)dw;
        const uint32_t ystep = ((uint32_t)vh << 16) / (uint32_t)dh;
        uint32_t sy = ystep >> 1;
        for (int dy = 0; dy < dh; dy++, sy += ystep) {
            const uint16_t *srow = base + (size_t)(sy >> 16) * w;
            uint16_t *drow = back + (size_t)dy * dw;
            uint32_t sx = xstep >> 1;
            for (int dx = 0; dx < dw; dx++, sx += xstep) {
                drow[dx] = srow[sx >> 16];
            }
        }
    }
    s_st.fresh = true;
}

// Chep khung tren core 1 (task "j2me_cp"): VM tra ve ngay sau present va chay logic game trong
// luc chep; nano_j2me cho (NJ_CANVAS_SYNC: gfx_load, paint, present, compactor) truoc khi ve vao,
// di chuyen hay thay bo dem Canvas. nj_canvas_busy = bo dem dang chep (NULL = xong).
extern const void *volatile nj_canvas_busy;      // nano_j2me nj_thread.c
extern void (*volatile nj_canvas_wait_fn)(void);
static TaskHandle_t s_cp_task;
static SemaphoreHandle_t s_cp_done;
static const nj_u2 *volatile s_cp_px;
static volatile int s_cp_w;
static volatile bool s_cp_quit;

static void canvas_wait(void)
{
    while (nj_canvas_busy) {
        xSemaphoreTake(s_cp_done, pdMS_TO_TICKS(50));
    }
}

static void cp_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (s_cp_quit) {
            break;
        }
        if (!s_cp_px) {
            continue;
        }
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        present565_copy_locked(s_cp_px, s_cp_w);
        xSemaphoreGive(s_mtx);
        s_cp_px = NULL;
        __sync_synchronize();
        nj_canvas_busy = NULL;
        xSemaphoreGive(s_cp_done);
    }
    s_cp_task = NULL;
    __sync_synchronize();
    vTaskDeleteWithCaps(NULL);
}

// Game ket thuc (VM da huy, khong con chep): task + semaphore tra lai RAM; lan choi sau tao lai.
static void cp_task_stop(void)
{
    if (!s_cp_task) {
        return;
    }
    canvas_wait();
    nj_canvas_wait_fn = NULL;
    s_cp_quit = true;
    __sync_synchronize();
    xTaskNotifyGive(s_cp_task);
    for (int i = 0; i < 100 && s_cp_task; i++) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    if (s_cp_task) {
        ESP_LOGW(TAG, "j2me_cp did not exit");
        return;   // giu semaphore: task van co the dung no
    }
    vSemaphoreDeleteWithCaps(s_cp_done);   // task da ra khoi vong lap: khong con dung no
    s_cp_done = NULL;
}

static void cp_task_start(void)
{
    s_cp_quit = false;   // ca khi task cu chua kip thoat (cp_task_stop qua han): no chay tiep
    if (s_cp_task) {
        return;
    }
    if (!s_cp_done) {
        s_cp_done = xSemaphoreCreateBinaryWithCaps(MALLOC_CAP_SPIRAM);
    }
    if (!s_cp_done) {
        return;
    }
    // Stack PSRAM: task chi chep PSRAM -> PSRAM, khong dung flash/NVS
    if (xTaskCreatePinnedToCoreWithCaps(cp_task, "j2me_cp", 2048, NULL, 5, &s_cp_task, 1,
                                        MALLOC_CAP_SPIRAM) != pdPASS) {
        s_cp_task = NULL;
        return;
    }
    nj_canvas_wait_fn = canvas_wait;
}

static int p_present_565(void *ud, const nj_u2 *px, int w, int h)
{
    (void)ud;
    canvas_wait();
    if (!s_st.fb || !s_mtx || s_st.det_on || w != s_st.game_w || h != s_st.game_h) {
        return 0;
    }
    if ((++s_st.argb_n & 31u) == 0) {
        s_st.det_force = true;
        return 0;
    }
    int64_t t0 = esp_timer_get_time();
    if (s_cp_task) {
        xSemaphoreTake(s_cp_done, 0);   // bo tin "xong" cu
        s_cp_px = px;
        s_cp_w = w;
        nj_canvas_busy = px;
        __sync_synchronize();
        xTaskNotifyGive(s_cp_task);
    } else {
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        present565_copy_locked(px, w);
        xSemaphoreGive(s_mtx);
    }
    s_vm_present_us += (uint64_t)(esp_timer_get_time() - t0);
    s_vm_frames++;
    return 1;
}

// ---------------------------------------------------------------- nhap chu goc (IME)
// VM -> p_text_input (task VM, moi khung): chi chep khi trang thai doi. UI -> j2me_vm_ime_submit:
// de 1 lenh "thay toan bo" cho; p_input_poll gui NJ_EV_TEXT_REPLACE (sequence tang dan).

static portMUX_TYPE s_ime_mux = portMUX_INITIALIZER_UNLOCKED;
static EXT_RAM_BSS_ATTR j2me_ime_t s_ime;          // bao ve boi s_ime_mux
static uint32_t s_ime_gen;
static uint32_t s_ime_sig;                         // chi task VM
static uint32_t s_ime_seq_sent;                    // bao ve boi s_ime_mux
static EXT_RAM_BSS_ATTR struct {
    bool pending;
    uint32_t session, seq;
    int len;
    uint16_t u16[J2ME_IME_TEXT];
} s_rep;                                           // bao ve boi s_ime_mux
static EXT_RAM_BSS_ATTR uint16_t s_rep_out[J2ME_IME_TEXT];   // task VM: hop le toi lan poll sau
static EXT_RAM_BSS_ATTR char s_ime_tmp[J2ME_IME_TEXT * 3];  // task VM

int j2me_utf8_to_utf16(const char *s, uint16_t *out, int cap)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < cap) {
        uint32_t c;
        if (*p < 0x80) {
            c = *p++;
        } else if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
            c = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F);
            p += 2;
        } else if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
            c = ((uint32_t)(*p & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            p += 3;
        } else if ((*p & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 &&
                   (p[3] & 0xC0) == 0x80) {
            c = ((uint32_t)(*p & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) |
                ((uint32_t)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
            p += 4;
        } else {
            p++;   // byte hong: bo
            continue;
        }
        if (c < 0x20 && c != '\n') {
            continue;   // VM tu choi ky tu dieu khien
        }
        if (c >= 0x10000) {
            if (n + 2 > cap) {
                break;
            }
            c -= 0x10000;
            out[n++] = (uint16_t)(0xD800 + (c >> 10));
            out[n++] = (uint16_t)(0xDC00 + (c & 0x3FF));
        } else {
            out[n++] = (uint16_t)c;
        }
    }
    return n;
}

int j2me_utf16_to_utf8(const uint16_t *s, int n, char *out, int cap)
{
    int o = 0;
    for (int i = 0; i < n; i++) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
            i++;
        }
        int need = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (o + need >= cap) {
            break;
        }
        if (need == 1) {
            out[o++] = (char)c;
        } else if (need == 2) {
            out[o++] = (char)(0xC0 | (c >> 6));
            out[o++] = (char)(0x80 | (c & 0x3F));
        } else if (need == 3) {
            out[o++] = (char)(0xE0 | (c >> 12));
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[o++] = (char)(0xF0 | (c >> 18));
            out[o++] = (char)(0x80 | ((c >> 12) & 0x3F));
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    if (cap > 0) {
        out[o < cap ? o : cap - 1] = 0;
    }
    return o;
}

static void p_text_input(void *ud, const nj_text_input_state *st)
{
    (void)ud;
    int len = st->active && st->text ? st->length : 0;
    if (len > J2ME_IME_TEXT) {
        len = J2ME_IME_TEXT;
    }
    uint32_t sig = 2166136261u;   // FNV-1a cua trang thai: goi moi khung, chi chep khi doi
#define MIX(v) (sig = (sig ^ (uint32_t)(v)) * 16777619u)
    MIX(st->active);
    MIX(st->multiline);
    MIX(st->constraints);
    MIX(st->session);
    MIX(st->sequence);
    MIX(st->max_length);
    MIX(len);
    for (int i = 0; i < len; i++) {
        MIX(st->text[i]);
    }
#undef MIX
    if (sig == s_ime_sig) {
        return;
    }
    s_ime_sig = sig;
    j2me_utf16_to_utf8(st->text, len, s_ime_tmp, sizeof(s_ime_tmp));
    portENTER_CRITICAL(&s_ime_mux);
    s_ime.active = st->active != 0;
    s_ime.multiline = st->multiline != 0;
    s_ime.constraints = st->constraints;
    s_ime.session = st->session;
    s_ime.sequence = st->sequence;
    s_ime.max_len = st->max_length;
    memcpy(s_ime.text, s_ime_tmp, sizeof(s_ime.text));
    s_ime_gen++;
    portEXIT_CRITICAL(&s_ime_mux);
}

uint32_t j2me_vm_ime_get(j2me_ime_t *out)
{
    portENTER_CRITICAL(&s_ime_mux);
    memcpy(out, &s_ime, sizeof(*out));
    uint32_t g = s_ime_gen;
    portEXIT_CRITICAL(&s_ime_mux);
    return g;
}

uint32_t j2me_vm_ime_submit(uint32_t session, const char *utf8)
{
    static EXT_RAM_BSS_ATTR uint16_t tmp[J2ME_IME_TEXT];
    int n = j2me_utf8_to_utf16(utf8, tmp, J2ME_IME_TEXT);   // chi goi tu task LVGL
    portENTER_CRITICAL(&s_ime_mux);
    if (n > s_ime.max_len && s_ime.max_len > 0) {
        n = s_ime.max_len;
    }
    uint32_t seq = (s_ime_seq_sent > s_ime.sequence ? s_ime_seq_sent : s_ime.sequence) + 1;
    s_ime_seq_sent = seq;
    s_rep.pending = true;
    s_rep.session = session;
    s_rep.seq = seq;
    s_rep.len = n;
    memcpy(s_rep.u16, tmp, (size_t)n * 2);
    portEXIT_CRITICAL(&s_ime_mux);
    return seq;
}

static void ime_reset(void)
{
    portENTER_CRITICAL(&s_ime_mux);
    memset(&s_ime, 0, sizeof(s_ime));
    s_rep.pending = false;
    s_ime_seq_sent = 0;
    s_ime_gen++;
    portEXIT_CRITICAL(&s_ime_mux);
    s_ime_sig = 0;
}

static int p_input_poll(void *ud, nj_event *ev)
{
    (void)ud;
    // Dau moi khung, tren chinh task VM: noi duy nhat duoc phep dung VM.
    if (s_stop_req && s_st.vm && !s_st.stop_sent) {
        s_st.stop_sent = true;
        nj_vm_stop_reason(s_st.vm, 0, "stopped by the phone");
    }
    if (esp_timer_get_time() - s_st.last_block_us > J2ME_YIELD_MS * 1000) {
        vTaskDelay(1);   // game ban lien tuc: de IDLE (watchdog) va task the nho chay
        mark_blocked();
    }
    if (s_rep.pending) {   // doc khong khoa: chi la goi y, kiem lai trong khoa
        bool got = false;
        portENTER_CRITICAL(&s_ime_mux);
        if (s_rep.pending) {
            s_rep.pending = false;
            memcpy(s_rep_out, s_rep.u16, (size_t)s_rep.len * 2);
            memset(ev, 0, sizeof(*ev));
            ev->type = NJ_EV_TEXT_REPLACE;
            ev->text_session = s_rep.session;
            ev->text_sequence = s_rep.seq;
            ev->text_utf16 = s_rep_out;
            ev->text_length = s_rep.len;
            ev->text_cursor = s_rep.len;
            got = true;
        }
        portEXIT_CRITICAL(&s_ime_mux);
        if (got) {
            return 1;
        }
    }
    j2me_key_event_t k;
    while (j2me_keys_pop(&k)) {
        if (k.kind != J2ME_EV_KEY) {
            memset(ev, 0, sizeof(*ev));
            ev->type = k.kind == J2ME_EV_PTR_DOWN ? NJ_EV_POINTER_DOWN
                       : k.kind == J2ME_EV_PTR_UP ? NJ_EV_POINTER_UP : NJ_EV_POINTER_MOVE;
            ev->x = k.x;
            ev->y = k.y;
            return 1;   // pointerPressed / pointerDragged / pointerReleased
        }
        int key = j2me_key_to_nj(k.code);
        if (key == NJ_KEY_NONE) {
            continue;
        }
        memset(ev, 0, sizeof(*ev));
        ev->type = k.pressed ? NJ_EV_KEY_DOWN : NJ_EV_KEY_UP;
        ev->key = (nj_u1)key;
        return 1;
    }
    return 0;
}

// fillRect mau dac (da cat): ghi 32 bit mot lan (2 diem RGB565) thay vi tung diem 16 bit.
static int p_fill_rect(void *ud, const nj_surface *s, int x, int y, int w, int h, nj_u4 c)
{
    (void)ud;
    if (s->bpp == 2) {
        uint32_t c2 = (c & 0xFFFFu) | (c << 16);
        for (int r = 0; r < h; r++) {
            uint16_t *p = (uint16_t *)((uint8_t *)s->pixels + (size_t)(y + r) * s->stride) + x;
            int n = w;
            if (((uintptr_t)p & 2u) && n) {
                *p++ = (uint16_t)c;
                n--;
            }
            uint32_t *q = (uint32_t *)p;
            for (; n >= 8; n -= 8, q += 4) {
                q[0] = c2;
                q[1] = c2;
                q[2] = c2;
                q[3] = c2;
            }
            for (; n >= 2; n -= 2) {
                *q++ = c2;
            }
            if (n) {
                *(uint16_t *)q = (uint16_t)c;
            }
        }
        return 1;
    }
    if (s->bpp == 4) {
        for (int r = 0; r < h; r++) {
            uint32_t *q = (uint32_t *)((uint8_t *)s->pixels + (size_t)(y + r) * s->stride) + x;
            for (int i = 0; i < w; i++) {
                q[i] = c;
            }
        }
        return 1;
    }
    return 0;
}

extern struct nj_vm *volatile nj_dbg_vm_ptr;   // nano_j2me nj_thread.c

static void p_install_codecs(void *ud, struct nj_vm *vm)
{
    (void)ud;
    s_st.vm = vm;   // chi de input_poll goi nj_vm_stop_reason tren task VM
    nj_dbg_vm_ptr = vm;
}

// ---- RMS tren the: /sdcard/j2me/<id>/<ten>.rms. Giu sdcard_io_begin tu open toi close
// (RMS mo-doc/ghi-dong trong cung mot lenh native) de the khong bi unmount giua chung.

static bool rms_path_ok(const char *name)
{
    size_t n = strlen(s_st.rms_dir);
    return name && strncmp(name, s_st.rms_dir, n) == 0 && strstr(name, "..") == NULL;
}

static void ensure_rms_dir(void)
{
    mkdir(SDCARD_ROOT "/j2me", 0777);
    mkdir(s_st.rms_dir, 0777);
}

static int p_file_open(void *ud, const char *name, const char *mode, nj_file *out)
{
    (void)ud;
    if (!rms_path_ok(name) || !sdcard_io_begin()) {
        return NJ_ERR;
    }
    bool wr = strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+');
    if (wr) {
        ensure_rms_dir();
    }
    FILE *f = fopen(name, mode);
    if (!f) {
        sdcard_io_end();
        return NJ_ERR;
    }
    out->handle = f;
    out->pos = 0;
    out->size = 0;
    if (fseek(f, 0, SEEK_END) == 0) {
        long sz = ftell(f);
        out->size = sz > 0 ? (nj_u4)sz : 0;
    }
    fseek(f, 0, SEEK_SET);
    s_st.open_files++;
    return NJ_OK;
}

static nj_s4 p_file_read(void *ud, nj_file *f, void *buf, nj_u4 n)
{
    (void)ud;
    size_t r = fread(buf, 1, n, (FILE *)f->handle);
    f->pos += (nj_u4)r;
    return (nj_s4)r;
}

static nj_s4 p_file_write(void *ud, nj_file *f, const void *buf, nj_u4 n)
{
    (void)ud;
    size_t r = fwrite(buf, 1, n, (FILE *)f->handle);
    f->pos += (nj_u4)r;
    if (f->pos > f->size) {
        f->size = f->pos;
    }
    return (nj_s4)r;
}

static int p_file_seek(void *ud, nj_file *f, nj_u4 pos)
{
    (void)ud;
    if (fseek((FILE *)f->handle, (long)pos, SEEK_SET) != 0) {
        return NJ_ERR;
    }
    f->pos = pos;
    return NJ_OK;
}

static void p_file_close(void *ud, nj_file *f)
{
    (void)ud;
    if (f->handle) {
        fclose((FILE *)f->handle);
        f->handle = NULL;
        s_st.open_files--;
        sdcard_io_end();
    }
}

static int p_file_remove(void *ud, const char *name)
{
    (void)ud;
    if (!rms_path_ok(name) || !sdcard_io_begin()) {
        return NJ_ERR;
    }
    int r = remove(name);
    sdcard_io_end();
    return r == 0 ? NJ_OK : NJ_ERR;
}

static int p_file_exists(void *ud, const char *name)
{
    (void)ud;
    if (!rms_path_ok(name) || !sdcard_io_begin()) {
        return 0;
    }
    struct stat st;
    int r = stat(name, &st) == 0;
    sdcard_io_end();
    return r;
}

static int p_dir_open(void *ud, const char *path, void **out)
{
    (void)ud;
    if (!rms_path_ok(path) || !sdcard_io_begin()) {
        return -1;
    }
    DIR *d = opendir(path);
    if (!d) {
        sdcard_io_end();
        return -1;
    }
    *out = d;
    return 0;
}

static int p_dir_next(void *ud, void *h, char *name, nj_size cap, int *is_dir)
{
    (void)ud;
    struct dirent *e = readdir((DIR *)h);
    if (!e) {
        return 0;
    }
    strlcpy(name, e->d_name, cap);
    *is_dir = e->d_type == DT_DIR;
    return 1;
}

static void p_dir_close(void *ud, void *h)
{
    (void)ud;
    closedir((DIR *)h);
    sdcard_io_end();
}

// ---------------------------------------------------------------- am thanh -> sys/audio
// nano_j2me co MOT thiet bi PCM (runtime tu chon Player nao duoc phat). VM ghi vao vong dem
// PSRAM (pcm_write khong chan); task "j2me_snd" rut ra va audio_write (chan) voi owner "j2me".
// Am luong: codec dung audio_get_volume() (sys/audio ap khi mo luong); muc cua tung Player
// (VolumeControl) do runtime nhan san vao mau.
// Bi gianh quyen (Music/bao thuc goi audio_acquire): snd_preempt_cb dung writer (lay io_mtx),
// audio_release("j2me") roi moi tra ve; sau do pcm_write van nhan va bo du lieu (game im lang)
// cho toi lan pcm_open ke tiep (acquire lai).

#define SND_OWNER        "j2me"
#define SND_CHUNK_FRAMES 1024
#define SND_IDLE_CLOSE_MS 1500                 // khong co du lieu -> tat ampli
#define SND_TASK_STACK   6144
#define SND_TASK_PRIO    4                      // duoi player (5), tren VM (0)

typedef struct {
    SemaphoreHandle_t ring_mtx;   // vong dem (VM <-> writer)
    SemaphoreHandle_t io_mtx;     // moi lenh audio_* cua j2me + co acquired/preempted
    TaskHandle_t task;
    volatile bool quit;
    volatile bool task_done;
    volatile bool preempted;
    bool acquired;                // duoi io_mtx
    bool dev_open;                // duoi io_mtx
    uint32_t dev_rate;
    uint8_t dev_ch;
    // vong dem (duoi ring_mtx), don vi: khung (frame)
    int16_t *ring;
    uint32_t cap, head, count;
    uint32_t rate;
    uint8_t ch;
    int16_t *chunk;               // bo dem chep ra cua writer
} snd_t;

static EXT_RAM_BSS_ATTR snd_t s_snd;

static void snd_preempt_cb(void *ctx)
{
    (void)ctx;
    s_snd.preempted = true;
    xSemaphoreTake(s_snd.io_mtx, portMAX_DELAY);   // cho lenh audio_write dang chay xong
    s_snd.dev_open = false;                        // audio_acquire tu dong luong cu
    s_snd.acquired = false;
    audio_release(SND_OWNER);
    xSemaphoreGive(s_snd.io_mtx);
    ESP_LOGI(TAG, "audio taken by another player: game is silent");
}

static uint32_t snd_take_chunk(uint32_t *rate, uint8_t *ch)
{
    xSemaphoreTake(s_snd.ring_mtx, portMAX_DELAY);
    uint32_t n = s_snd.count < SND_CHUNK_FRAMES ? s_snd.count : SND_CHUNK_FRAMES;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t f = (s_snd.head + i) % s_snd.cap;
        memcpy(&s_snd.chunk[i * s_snd.ch], &s_snd.ring[f * s_snd.ch], s_snd.ch * sizeof(int16_t));
    }
    if (n) {
        s_snd.head = (s_snd.head + n) % s_snd.cap;
        s_snd.count -= n;
    }
    *rate = s_snd.rate;
    *ch = s_snd.ch;
    xSemaphoreGive(s_snd.ring_mtx);
    return n;
}

static void snd_task(void *arg)
{
    (void)arg;
    int64_t last_data = esp_timer_get_time();
    while (!s_snd.quit) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        uint32_t rate;
        uint8_t ch;
        uint32_t n;
        while (!s_snd.quit && (n = snd_take_chunk(&rate, &ch)) > 0) {
            last_data = esp_timer_get_time();
            xSemaphoreTake(s_snd.io_mtx, portMAX_DELAY);
            if (!s_snd.preempted && s_snd.acquired) {
                if (!s_snd.dev_open || s_snd.dev_rate != rate || s_snd.dev_ch != ch) {
                    s_snd.dev_open = audio_open(SND_OWNER, rate, ch) == ESP_OK;
                    s_snd.dev_rate = rate;
                    s_snd.dev_ch = ch;
                }
                if (s_snd.dev_open) {
                    audio_write(SND_OWNER, s_snd.chunk, (size_t)n * ch * sizeof(int16_t), 1000);
                }
            }
            xSemaphoreGive(s_snd.io_mtx);
        }
        if (s_snd.dev_open && esp_timer_get_time() - last_data > SND_IDLE_CLOSE_MS * 1000LL) {
            xSemaphoreTake(s_snd.io_mtx, portMAX_DELAY);
            if (s_snd.dev_open && !s_snd.preempted) {
                audio_close(SND_OWNER);
            }
            s_snd.dev_open = false;
            xSemaphoreGive(s_snd.io_mtx);
        }
    }
    xSemaphoreTake(s_snd.io_mtx, portMAX_DELAY);
    if (!s_snd.preempted) {
        if (s_snd.dev_open) {
            audio_close(SND_OWNER);
        }
        if (s_snd.acquired) {
            audio_release(SND_OWNER);
        }
    }
    s_snd.dev_open = false;
    s_snd.acquired = false;
    xSemaphoreGive(s_snd.io_mtx);
    s_snd.task_done = true;
    vTaskDeleteWithCaps(NULL);   // stack PSRAM: chi ghi I2S, khong ghi flash
}

static int p_pcm_open(void *ud, int sample_rate, int channels)
{
    (void)ud;
    if (!audio_ready() || sample_rate < 4000 || sample_rate > 48000 || channels < 1 || channels > 2) {
        return -1;
    }
    if (!s_snd.ring_mtx) {
        s_snd.ring_mtx = xSemaphoreCreateMutexWithCaps(MALLOC_CAP_SPIRAM);
        s_snd.io_mtx = xSemaphoreCreateMutexWithCaps(MALLOC_CAP_SPIRAM);
        if (!s_snd.ring_mtx || !s_snd.io_mtx) {
            return -1;
        }
    }
    if (!s_snd.chunk) {
        s_snd.chunk = heap_caps_malloc(SND_CHUNK_FRAMES * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (!s_snd.chunk) {
            return -1;
        }
    }
    // Vong dem ~0,25 s: du em, khong lam tre am thanh qua nhieu.
    uint32_t cap = (uint32_t)sample_rate / 4;
    if (cap < 2048) {
        cap = 2048;
    }
    xSemaphoreTake(s_snd.ring_mtx, portMAX_DELAY);
    if (!s_snd.ring || s_snd.cap != cap || s_snd.ch != channels) {
        heap_caps_free(s_snd.ring);
        s_snd.ring = heap_caps_malloc((size_t)cap * channels * sizeof(int16_t), MALLOC_CAP_SPIRAM);
        s_snd.cap = s_snd.ring ? cap : 0;
    }
    s_snd.rate = (uint32_t)sample_rate;
    s_snd.ch = (uint8_t)channels;
    s_snd.head = 0;
    s_snd.count = 0;
    bool ok = s_snd.ring != NULL;
    xSemaphoreGive(s_snd.ring_mtx);
    if (!ok) {
        return -1;
    }

    if (!s_snd.acquired || s_snd.preempted) {
        bool got = audio_acquire(SND_OWNER, snd_preempt_cb, NULL);
        xSemaphoreTake(s_snd.io_mtx, portMAX_DELAY);
        s_snd.acquired = got;
        s_snd.preempted = !got;
        s_snd.dev_open = false;
        xSemaphoreGive(s_snd.io_mtx);
        if (!got) {
            return -1;
        }
    }
    if (!s_snd.task) {
        s_snd.quit = false;
        s_snd.task_done = false;
        if (xTaskCreatePinnedToCoreWithCaps(snd_task, "j2me_snd", SND_TASK_STACK, NULL, SND_TASK_PRIO,
                                            &s_snd.task, J2ME_TASK_CORE, MALLOC_CAP_SPIRAM) != pdPASS) {
            s_snd.task = NULL;
            return -1;
        }
    }
    return 0;
}

static int p_pcm_write(void *ud, const nj_s2 *samples, int frames)
{
    (void)ud;
    if (frames <= 0 || !s_snd.ring) {
        return 0;
    }
    if (s_snd.preempted || !s_snd.acquired) {
        return frames;   // khong co loa: nhan va bo, game chay tiep
    }
    xSemaphoreTake(s_snd.ring_mtx, portMAX_DELAY);
    uint32_t room = s_snd.cap - s_snd.count;
    uint32_t n = (uint32_t)frames < room ? (uint32_t)frames : room;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t f = (s_snd.head + s_snd.count + i) % s_snd.cap;
        memcpy(&s_snd.ring[f * s_snd.ch], &samples[i * s_snd.ch], s_snd.ch * sizeof(int16_t));
    }
    s_snd.count += n;
    xSemaphoreGive(s_snd.ring_mtx);
    if (n && s_snd.task) {
        xTaskNotifyGive(s_snd.task);
    }
    return (int)n;
}

static void p_pcm_close(void *ud)
{
    (void)ud;
    if (!s_snd.ring_mtx) {
        return;
    }
    xSemaphoreTake(s_snd.ring_mtx, portMAX_DELAY);   // bo phan chua phat (runtime giu vi tri)
    s_snd.head = 0;
    s_snd.count = 0;
    xSemaphoreGive(s_snd.ring_mtx);
}

static int p_pcm_free(void *ud)
{
    (void)ud;
    if (!s_snd.ring) {
        return 0;
    }
    if (s_snd.preempted || !s_snd.acquired) {
        return (int)s_snd.cap;
    }
    xSemaphoreTake(s_snd.ring_mtx, portMAX_DELAY);
    int f = (int)(s_snd.cap - s_snd.count);
    xSemaphoreGive(s_snd.ring_mtx);
    return f;
}

static int p_pcm_queued(void *ud)
{
    (void)ud;
    if (!s_snd.ring || s_snd.preempted) {
        return 0;
    }
    xSemaphoreTake(s_snd.ring_mtx, portMAX_DELAY);
    int q = (int)s_snd.count;
    xSemaphoreGive(s_snd.ring_mtx);
    return q;
}

// Cuoi lan chay (task VM): dung writer, tra quyen loa, giai phong vong dem.
static void snd_shutdown(void)
{
    if (s_snd.task) {
        s_snd.quit = true;
        xTaskNotifyGive(s_snd.task);
        for (int i = 0; i < 300 && !s_snd.task_done; i++) {   // toi da ~3 s (audio_write <= 1 s)
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if (!s_snd.task_done) {
            ESP_LOGE(TAG, "sound task did not stop; leaking its buffers");
            return;
        }
        s_snd.task = NULL;
    }
    if (s_snd.ring_mtx) {
        xSemaphoreTake(s_snd.ring_mtx, portMAX_DELAY);
    }
    heap_caps_free(s_snd.ring);
    heap_caps_free(s_snd.chunk);
    s_snd.ring = NULL;
    s_snd.chunk = NULL;
    s_snd.cap = s_snd.count = s_snd.head = 0;
    if (s_snd.ring_mtx) {
        xSemaphoreGive(s_snd.ring_mtx);
    }
    s_snd.acquired = false;
    s_snd.preempted = false;
}

// ---------------------------------------------------------------- task

static void set_error(const char *msg)
{
    s_st.end = J2ME_END_ERROR;
    strlcpy(s_st.msg, msg, sizeof(s_st.msg));
}

// Doc ca jar vao PSRAM. NULL + set_error neu loi.
// Jar doc theo yeu cau tu the (nj_zip_open_reader): chi thu muc zip nam trong RAM, khong ton
// ca file (Avatar 750 KB). Chi task VM dung; giu FILE mo, moi lan doc lay sdcard_io_begin.
static FILE *s_jf;
static uint32_t s_jf_gen;

static nj_status jar_read(void *ud, nj_u4 off, void *buf, nj_u4 n)
{
    (void)ud;
    if (!sdcard_io_begin()) {
        return NJ_ERR;
    }
    uint32_t g = sdcard_mount_gen();
    if (s_jf && s_jf_gen != g) {
        // The da unmount: FILE cu chet. Khong fclose (fd co the da cap cho file khac); chap nhan ro
        // FILE + bo dem cua no (vai tram byte) moi lan the bi rut khi game dang chay.
        s_jf = NULL;
    }
    if (!s_jf) {
        s_jf = fopen(s_st.jar_path, "rb");
        s_jf_gen = g;
    }
    nj_status st = NJ_ERR;
    if (s_jf && fseek(s_jf, (long)off, SEEK_SET) == 0 && fread(buf, 1, n, s_jf) == n) {
        st = NJ_OK;
    }
    sdcard_io_end();
    return st;
}

static void jar_close(void)
{
    if (s_jf && sdcard_io_begin()) {
        if (s_jf_gen == sdcard_mount_gen()) {
            fclose(s_jf);
        }
        sdcard_io_end();
    }
    s_jf = NULL;
}

// Mo jar (kiem tra co tren the, kich thuoc). Tra kich thuoc, 0 neu loi (da set_error).
static size_t open_jar(void)
{
    bool on_sd = strncmp(s_st.jar_path, SDCARD_ROOT "/", strlen(SDCARD_ROOT) + 1) == 0;
    if (!on_sd) {
        // Task co stack PSRAM: khong duoc doc/ghi flash noi (SPIFFS /data).
        set_error("The game must be on the SD card");
        return 0;
    }
    if (!sdcard_io_begin()) {
        set_error("No SD card");
        return 0;
    }
    long len = -1;
    s_jf = fopen(s_st.jar_path, "rb");
    s_jf_gen = sdcard_mount_gen();
    if (s_jf && fseek(s_jf, 0, SEEK_END) == 0) {
        len = ftell(s_jf);
    }
    sdcard_io_end();
    if (!s_jf) {
        set_error("The game file is missing");
        return 0;
    }
    if (len <= 0 || len > (long)J2ME_JAR_MAX) {
        set_error(len <= 0 ? "Cannot read the game file" : "The game file is too big (max 4 MB)");
        jar_close();
        return 0;
    }
    return (size_t)len;
}

static void *zip_alloc(void *ud, nj_size n)
{
    (void)ud;
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM);
}

// ---- bo cuc theo game:
//   /sdcard/j2me/<id>.lay = "<T|K> <jar_size>\n": do tu dong (cam ung / ban phim), chi dung khi
//     jar_size khop. Day la cache: Cleaner duoc xoa.
//   PhoneData/j2me/<id>.lay = "<t|k> <jar_size>\n": nguoi dung chon (giu ca khi jar doi). Cleaner
//     khong dong vao PhoneData. File cu o /sdcard/j2me co 't'/'k' van duoc doc (sdstore chuyen sang).

static void lay_path(char *p, size_t n, uint32_t game_id, bool user)
{
    if (user) {
        snprintf(p, n, "%s/%08lx.lay", sdstore_dir(SDS_J2ME), (unsigned long)game_id);
    } else {
        snprintf(p, n, SDCARD_ROOT "/j2me/%08lx.lay", (unsigned long)game_id);
    }
}

static int lay_read(const char *p, char *c, unsigned long *sz)
{
    FILE *f = fopen(p, "r");
    int got = f ? fscanf(f, " %c %lu", c, sz) : 0;
    if (f) {
        fclose(f);
    }
    return got;
}

// 1 = toan man (cam ung), 0 = ban phim, -1 = chua biet.
static int lay_load(size_t jar_len)
{
    char p[64], c = 0;
    unsigned long sz = 0;
    if (!sdcard_io_begin()) {
        return -1;
    }
    lay_path(p, sizeof(p), s_st.game_id, true);
    int got = lay_read(p, &c, &sz);
    if (!(got >= 1 && (c == 't' || c == 'k'))) {
        c = 0;
        sz = 0;
        lay_path(p, sizeof(p), s_st.game_id, false);
        got = lay_read(p, &c, &sz);
    }
    sdcard_io_end();
    if (got >= 1 && (c == 't' || c == 'k')) {
        ESP_LOGI(TAG, "layout: user choice %c", c);
        return c == 't';
    }
    if (got == 2 && (c == 'T' || c == 'K') && sz == (unsigned long)jar_len) {
        return c == 'T';
    }
    return -1;
}

static bool lay_write(uint32_t game_id, char c, size_t jar_len)
{
    char p[64], txt[24];
    bool user = c == 't' || c == 'k';
    int n = snprintf(txt, sizeof(txt), "%c %lu\n", c, (unsigned long)jar_len);
    bool ok = false;
    if (user) {
        // Lua chon cua nguoi dung: PhoneData (ghi nguyen tu)
        if (!sdstore_begin()) {
            return false;
        }
        lay_path(p, sizeof(p), game_id, true);
        ok = sdstore_write(p, txt, (size_t)n) == ESP_OK;
        if (ok) {
            lay_path(p, sizeof(p), game_id, false);
            char oc = 0;
            unsigned long osz = 0;
            if (lay_read(p, &oc, &osz) >= 1 && (oc == 't' || oc == 'k')) {
                remove(p);             // lua chon cu o cho cu: thua
            }
        }
        sdstore_end();
        return ok;
    }
    if (!sdcard_io_begin()) {
        return false;
    }
    lay_path(p, sizeof(p), game_id, false);
    mkdir(SDCARD_ROOT "/j2me", 0775);
    FILE *f = fopen(p, "w");
    ok = f && fputs(txt, f) >= 0;
    if (f && fclose(f) != 0) {
        ok = false;
    }
    sdcard_io_end();
    return ok;
}

static void lay_save(char c, size_t jar_len)
{
    lay_write(s_st.game_id, c, jar_len);
}

// Lop nao dinh nghia pointerPressed(int,int) co than that (khong phai stub rong / chi goi super)?
// Giai nen tung lop (toi da 256 KB); dung o lop dau tien tim thay. Chi chay lan dau moi game (.lay).
static bool scan_touch(nj_zip *z, const nj_zip_alloc *za)
{
    int64_t t0 = esp_timer_get_time();
    bool hit = false;
    int stubs = 0;
    for (int i = 0; i < nj_zip_count(z) && !hit; i++) {
        const nj_zip_entry *ce = nj_zip_entry_at(z, i);
        size_t nl = strlen(ce->name);
        if (nl < 7 || strcmp(ce->name + nl - 6, ".class") != 0 || ce->uncomp_size > 256u * 1024u) {
            continue;
        }
        nj_u4 cl = 0;
        uint8_t *cb = nj_zip_extract_alloc(z, ce, za, &cl);
        if (cb) {
            int code = j2me_class_pointer_body(cb, cl);
            if (code > J2ME_PTR_STUB_MAX) {
                hit = true;
                ESP_LOGI(TAG, "touch handler in %s (%d B of code)", ce->name, code);
            } else if (code >= 0) {
                stubs++;
            }
            p_free(NULL, cb);
        }
    }
    ESP_LOGI(TAG, "touch scan: %s, %d stub(s), %lld ms", hit ? "touch" : "keypad", stubs,
             (long long)((esp_timer_get_time() - t0) / 1000));
    return hit;
}

// Kich thuoc man hinh game: thuoc tinh manifest neu co, khong thi 240x320.
static void pick_screen(size_t len)
{
    s_st.game_w = J2ME_DEF_W;
    s_st.game_h = J2ME_DEF_H;
    s_st.det_on = true;
    nj_zip_alloc za = {zip_alloc, p_free, NULL};
    nj_zip *z = nj_zip_open_reader(jar_read, NULL, (nj_u4)len, &za);
    if (!z) {
        return;
    }
    const nj_zip_entry *e = nj_zip_find_ci(z, "META-INF/MANIFEST.MF");
    nj_u4 mlen = 0;
    char *mf = e ? nj_zip_extract_alloc(z, e, &za, &mlen) : NULL;
    int mf_touch = -1;   // thuoc tinh cam ung trong manifest: 1 co, 0 khong, -1 khong noi
    if (mf) {
        static const char *const attrs[] = {
            "Nokia-MIDlet-Original-Display-Size", "MIDlet-Screen-Size", "Display-Size",
        };
        char v[32];
        for (size_t i = 0; i < sizeof(attrs) / sizeof(attrs[0]); i++) {
            int w, h;
            if (nj_manifest_get(mf, mlen, attrs[i], v, sizeof(v)) == NJ_OK &&
                j2me_parse_size(v, &w, &h) &&
                ((w <= J2ME_DEF_W && h <= J2ME_DEF_H) || (w > h && w <= J2ME_DEF_H && h <= J2ME_DEF_W))) {
                s_st.game_w = w;
                s_st.game_h = h;
                s_st.det_on = false;   // manifest noi ro: khong can do
                break;
            }
        }
        static const char *const touch_attrs[] = {
            "MIDlet-Touch-Support", "Nokia-MIDlet-Touch-Support", "Nokia-MIDlet-Touch",
        };
        for (size_t i = 0; i < sizeof(touch_attrs) / sizeof(touch_attrs[0]) && mf_touch < 0; i++) {
            if (nj_manifest_get(mf, mlen, touch_attrs[i], v, sizeof(v)) == NJ_OK) {
                mf_touch = (strcasecmp(v, "true") == 0 || strcasecmp(v, "yes") == 0) ? 1
                           : (strcasecmp(v, "false") == 0 || strcasecmp(v, "no") == 0) ? 0 : -1;
            }
        }
        p_free(NULL, mf);
    }
    // Bo cuc: lua chon cua nguoi dung / ket qua do lan truoc (file .lay), roi manifest, roi do lop.
    s_st.lay_full = false;
    int lay = lay_load(len);
    if (lay < 0 && mf_touch >= 0) {
        lay = mf_touch;
        ESP_LOGI(TAG, "manifest says touch=%d", mf_touch);
    }
    if (lay < 0) {
        lay = scan_touch(z, &za) ? 1 : 0;
        lay_save(lay ? 'T' : 'K', len);
    }
    s_st.lay_full = lay == 1;
    nj_zip_close(z);
}

static void vm_task(void *arg)
{
    (void)arg;
    size_t psram0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t jar_len = open_jar();
    int rc = -1;

    if (jar_len) {
        s_st.jar_len = jar_len;
        pick_screen(jar_len);
        // Game cam ung: toan man hinh, khong ban phim; man ngang -> UI xoay man hinh.
        bool land = s_st.game_w > s_st.game_h;
        if (s_st.lay_full) {
            s_st.area_w = land ? J2ME_DEF_H : J2ME_DEF_W;
            s_st.area_h = land ? J2ME_DEF_W : J2ME_DEF_H;
        }
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        s_st.lay_land = s_st.lay_full && land;
        s_st.lay_ready = true;
        xSemaphoreGive(s_mtx);
        ESP_LOGI(TAG, "layout: %s%s", s_st.lay_full ? "touch, full screen" : "keypad",
                 s_st.lay_land ? ", landscape" : "");
        s_st.view_x = s_st.view_y = 0;
        s_st.view_w = s_st.game_w;
        s_st.view_h = s_st.game_h;
        j2me_fit(s_st.game_w, s_st.game_h, s_st.area_w, s_st.area_h, &s_st.dst_w, &s_st.dst_h);
        // Bo dem dich cho ca vung: kich thuoc khung doi khi tu do cat man hinh.
        size_t dbytes = (size_t)s_st.area_w * s_st.area_h * 2u;
        uint16_t *d0 = heap_caps_calloc(1, dbytes, MALLOC_CAP_SPIRAM);
        uint16_t *d1 = heap_caps_calloc(1, dbytes, MALLOC_CAP_SPIRAM);
        // Jar khong nam trong RAM, nhung phan ngoai heap Java (lop, hang so, anh giai nen) lon
        // dan theo jar: chua them 3/4 kich thuoc jar (Avatar 750 KB can ~2 MB ngoai heap).
        size_t heap = j2me_heap_budget(heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                                       heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), jar_len * 3 / 4);
        if (!d0 || !d1 || heap == 0) {
            heap_caps_free(d0);
            heap_caps_free(d1);
            set_error("Not enough memory to run the game");
        } else {
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            s_st.dst[0] = d0;
            s_st.dst[1] = d1;
            s_st.dst_bytes = dbytes;
            s_st.front = 0;
            s_st.fresh = false;
            xSemaphoreGive(s_mtx);

            ESP_LOGI(TAG, "jar %u bytes, screen %dx%d -> %dx%d, heap %u, psram free %u",
                     (unsigned)jar_len, s_st.game_w, s_st.game_h, s_st.dst_w, s_st.dst_h,
                     (unsigned)heap, (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

            nj_port port;
            memset(&port, 0, sizeof(port));
            port.name = "es3c28p";
            port.millis = p_millis;
            port.display_init = p_display_init;
            port.display_present = p_present;
            port.display_present_argb = p_present_argb;
            port.display_present_565 = p_present_565;
            port.input_poll = p_input_poll;
            port.text_input = p_text_input;   // TextBox/TextField -> ban phim ao (app_j2me)
            port.alloc = p_alloc;
            port.free = p_free;
            port.idle = p_idle;
            port.sleep_ms = p_sleep_ms;
            port.log = p_log;
            port.now = p_now;
            port.file_open = p_file_open;
            port.file_read = p_file_read;
            port.file_write = p_file_write;
            port.file_seek = p_file_seek;
            port.file_close = p_file_close;
            port.file_remove = p_file_remove;
            port.file_exists = p_file_exists;
            port.dir_open = p_dir_open;
            port.dir_next = p_dir_next;
            port.dir_close = p_dir_close;
            port.install_codecs = p_install_codecs;
            port.gfx_fill_rect = p_fill_rect;
            port.pcm_open = p_pcm_open;
            port.pcm_write = p_pcm_write;
            port.pcm_close = p_pcm_close;
            port.pcm_free = p_pcm_free;
            port.pcm_queued = p_pcm_queued;
            // Mang (sys/j2me_net.c): HttpConnection + SocketConnection qua Wi-Fi
            port.http_request = j2me_net_http;
            port.socket_connect = j2me_net_connect;
            port.socket_read = j2me_net_read;
            port.socket_write = j2me_net_write;
            port.socket_close = j2me_net_close;
            port.socket_available = j2me_net_available;
            port.width = s_st.game_w;
            port.height = s_st.game_h;
            port.fps_cap = 30;
            port.rms_dir = s_st.rms_dir;
            // fs_dir = NULL: khong cho MIDlet truy cap file tuy y (FileConnection).
            // Am thanh: PCM -> sys/audio (WAV + MIDI renderer). Khong co hook tone/bluetooth/
            // cam bien: Manager.playTone im lang.

            nj_run_opts opts;
            memset(&opts, 0, sizeof(opts));
            opts.jar_read = jar_read;
            opts.jar_size = (nj_u4)jar_len;
            opts.heap_bytes = heap;
            s_host_oom = false;
            nj_dbg_threads_live = nj_dbg_threads_peak = 0;
            nj_dbg_stack_hwm = nj_dbg_frames_hwm = 0;
            mark_blocked();
            int64_t t0 = esp_timer_get_time();
            extern unsigned long long nj_dbg_exec_cycles;   // nano_j2me nj_engine.c
            nj_dbg_exec_cycles = 0;
            extern unsigned long long nj_dbg_sec[6];   // nano_j2me nj_lib_midlet.c
            memset(nj_dbg_sec, 0, sizeof(nj_dbg_sec));
            uint64_t idle0 = s_vm_idle_us, pres0 = s_vm_present_us;
            uint32_t fr0 = s_vm_frames;
            rc = nj_run(&port, &opts);
            ESP_LOGI(TAG, "vm time: interpreter %llu ms, present %llu ms (%u frames, %u direct argb), sleep %llu ms, "
                     "wall %lld ms",
                     nj_dbg_exec_cycles / CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ / 1000,
                     (s_vm_present_us - pres0) / 1000, (unsigned)(s_vm_frames - fr0),
                     (unsigned)s_st.argb_n,
                     (s_vm_idle_us - idle0) / 1000,
                     (long long)((esp_timer_get_time() - t0) / 1000));
            {
                const unsigned mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000;
                ESP_LOGI(TAG, "frame loop ms: all %llu, input %llu, threads %llu, paint %llu, present %llu, pacer %llu",
                         nj_dbg_sec[0] / mhz, nj_dbg_sec[1] / mhz, nj_dbg_sec[2] / mhz, nj_dbg_sec[3] / mhz,
                         nj_dbg_sec[4] / mhz, nj_dbg_sec[5] / mhz);
            }
            ESP_LOGI(TAG, "nj_run returned %d after %lld ms; threads peak %u, deepest stack %u slots / %u frames",
                     rc, (long long)((esp_timer_get_time() - t0) / 1000), nj_dbg_threads_peak,
                     nj_dbg_stack_hwm, nj_dbg_frames_hwm);
            canvas_wait();
            nj_dbg_vm_ptr = NULL;
            s_st.vm = NULL;
            j2me_net_close_all();
            if (s_st.open_files != 0) {
                ESP_LOGW(TAG, "%d RMS file(s) left open", s_st.open_files);
            }

            if (s_stop_req) {
                s_st.end = J2ME_END_USER;
            } else if (rc == 0) {
                s_st.end = J2ME_END_EXIT;
            } else {
                s_st.end = J2ME_END_ERROR;
                if (!s_st.msg[0]) {
                    snprintf(s_st.msg, sizeof(s_st.msg), "The game stopped (code %d)", rc);
                }
            }
        }
        snd_shutdown();
        jar_close();
    }

    heap_caps_free(s_st.fb);
    s_st.fb = NULL;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_st.vm_alive = false;
    free_dst_locked();
    xSemaphoreGive(s_mtx);
    if (s_st.end == J2ME_END_NONE) {
        s_st.end = J2ME_END_ERROR;
    }
    ESP_LOGI(TAG, "ended (%d) %s; psram free %u -> %u", (int)s_st.end, s_st.msg,
             (unsigned)psram0, (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cp_task_stop();
    j2me_net_stop();
    s_done = true;
    s_busy = false;
    vTaskDeleteWithCaps(NULL);   // stack PSRAM: task chi ghi the nho (FAT/SDMMC), khong ghi flash
}

// ---------------------------------------------------------------- API (LVGL)

esp_err_t j2me_vm_start(const char *jar_path, uint32_t game_id, int area_w, int area_h)
{
    if (s_busy) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_mtx) {
        s_mtx = xSemaphoreCreateMutexWithCaps(MALLOC_CAP_SPIRAM);
        if (!s_mtx) {
            return ESP_ERR_NO_MEM;
        }
    }
    cp_task_start();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    // Bo dem cu (neu UI chua detach lan truoc) duoc giai phong o day.
    s_st.ui_attached = false;
    s_st.vm_alive = false;
    free_dst_locked();
    memset(&s_st, 0, sizeof(s_st));
    ime_reset();
    strlcpy(s_st.jar_path, jar_path, sizeof(s_st.jar_path));
    snprintf(s_st.rms_dir, sizeof(s_st.rms_dir), SDCARD_ROOT "/j2me/%08lx", (unsigned long)game_id);
    s_st.game_id = game_id;
    s_st.area_w = s_st.kp_w = area_w;
    s_st.area_h = s_st.kp_h = area_h;
    s_st.ui_attached = true;
    s_st.vm_alive = true;
    xSemaphoreGive(s_mtx);

    s_stop_req = false;
    j2me_net_abort(false);
    s_done = false;
    j2me_keys_reset();
    s_busy = true;
    if (xTaskCreatePinnedToCoreWithCaps(vm_task, "j2me_vm", J2ME_TASK_STACK, NULL, J2ME_TASK_PRIO,
                                        NULL, J2ME_TASK_CORE, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_busy = false;
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        s_st.ui_attached = false;
        s_st.vm_alive = false;
        xSemaphoreGive(s_mtx);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void j2me_vm_stop(void)
{
    if (s_busy) {
        s_stop_req = true;
        j2me_net_abort(true);   // cho mang (connect/HTTP/send) dang chan task VM tra ve ngay
    }
}

bool j2me_vm_busy(void)
{
    return s_busy;
}

bool j2me_vm_done(void)
{
    return s_done;
}

j2me_end_t j2me_vm_end_info(char *msg, size_t cap)
{
    if (!s_done) {
        if (msg && cap) {
            msg[0] = '\0';
        }
        return J2ME_END_NONE;
    }
    if (msg && cap) {
        strlcpy(msg, s_st.msg, cap);
    }
    return s_st.end;
}

bool j2me_vm_frame(const uint16_t **px, int *w, int *h)
{
    if (!s_mtx) {
        return false;
    }
    bool got = false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_st.ui_attached && s_st.fresh && s_st.dst[0] && s_st.dst[1]) {
        s_st.front ^= 1;
        s_st.fresh = false;
        *px = s_st.dst[s_st.front];
        *w = s_st.dst_w;
        *h = s_st.dst_h;
        got = true;
    }
    xSemaphoreGive(s_mtx);
    return got;
}

bool j2me_vm_layout(bool *full, bool *land)
{
    if (!s_mtx) {
        return false;
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool ok = s_st.lay_ready;
    *full = s_st.lay_full;
    *land = s_st.lay_land;
    xSemaphoreGive(s_mtx);
    return ok;
}

bool j2me_vm_map_point(int dx, int dy, int *gx, int *gy)
{
    if (!s_mtx) {
        return false;
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool ok = s_st.ui_attached && s_st.vm_alive &&
              j2me_map_point(dx, dy, s_st.dst_w, s_st.dst_h, s_st.view_x, s_st.view_y,
                             s_st.view_w, s_st.view_h, gx, gy);
    xSemaphoreGive(s_mtx);
    return ok;
}

bool j2me_vm_set_full(bool full, bool *land)
{
    if (!s_mtx) {
        return false;
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool ok = s_st.lay_ready && s_st.vm_alive && s_st.ui_attached;
    bool same = ok && s_st.lay_full == full;
    bool lnd = s_st.game_w > s_st.game_h;
    size_t need = (size_t)J2ME_DEF_W * J2ME_DEF_H * 2u;
    bool grow = ok && !same && full && s_st.dst_bytes < need;
    xSemaphoreGive(s_mtx);
    if (!ok) {
        return false;
    }
    if (same) {
        *land = s_st.lay_land;
        return true;
    }
    // Ban phim -> toan man: bo dem dich phai du ca man (cap ngoai khoa, giu J2ME_RESERVE)
    uint16_t *n0 = NULL, *n1 = NULL;
    if (grow) {
        size_t fr = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        if (fr > 2 * need && fr - 2 * need >= J2ME_RESERVE) {
            n0 = heap_caps_calloc(1, need, MALLOC_CAP_SPIRAM);
            n1 = heap_caps_calloc(1, need, MALLOC_CAP_SPIRAM);
        }
        if (!n0 || !n1) {
            heap_caps_free(n0);
            heap_caps_free(n1);
            ESP_LOGW(TAG, "no memory for the full-screen buffers");
            return false;
        }
    }
    uint16_t *o0 = NULL, *o1 = NULL;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    ok = s_st.lay_ready && s_st.vm_alive && s_st.ui_attached;
    if (ok) {
        if (grow) {
            o0 = s_st.dst[0];
            o1 = s_st.dst[1];
            s_st.dst[0] = n0;
            s_st.dst[1] = n1;
            s_st.dst_bytes = need;
            s_st.front = 0;
            n0 = n1 = NULL;
        }
        s_st.lay_full = full;
        s_st.lay_land = full && lnd;
        if (full) {
            s_st.area_w = lnd ? J2ME_DEF_H : J2ME_DEF_W;
            s_st.area_h = lnd ? J2ME_DEF_W : J2ME_DEF_H;
        } else {
            s_st.area_w = s_st.kp_w;
            s_st.area_h = s_st.kp_h;
        }
        j2me_fit(s_st.view_w, s_st.view_h, s_st.area_w, s_st.area_h, &s_st.dst_w, &s_st.dst_h);
        s_st.fresh = false;
        *land = s_st.lay_land;
    }
    uint32_t id = s_st.game_id;
    size_t jl = s_st.jar_len;
    xSemaphoreGive(s_mtx);
    heap_caps_free(o0);   // bo dem cu (UI da an canvas truoc khi goi)
    heap_caps_free(o1);
    heap_caps_free(n0);
    heap_caps_free(n1);
    if (ok) {
        ESP_LOGI(TAG, "layout switched to %s by the user", full ? "full screen" : "keypad");
        lay_write(id, full ? 't' : 'k', jl);
    }
    return ok;
}

void j2me_vm_detach(void)
{
    if (!s_mtx) {
        return;
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_st.ui_attached = false;
    free_dst_locked();
    xSemaphoreGive(s_mtx);
}

