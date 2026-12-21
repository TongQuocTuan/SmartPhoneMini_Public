// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Photos: duyet anh .jpg/.jpeg/.png/.bmp trong /sdcard/Pictures (khong co thi goc the, 1 cap).
//
// - Luoi thumbnail 3 cot (74x74, cat giua). Thumbnail tao LUOI: chi cac o dang hien (+1 hang) duoc
//   dua vao hang doi khi cuon xong; task nen (stack PSRAM, chi doc the) giai ma tung anh.
// - Cham anh -> trang toan man: vuot trai/phai doi anh, cham 2 lan phong 2x (keo de xem), cham 2 lan
//   nua ve 1x. "Set as wallpaper": giai ma lai 240x320 (cat giua), ghi /data/wallpaper.bin trong
//   task LVGL (stack RAM noi) roi dat lam hinh nen.
// - Ket qua tu task nen ve qua lv_async_call kem so the he (s_gen): app da dong/mo lai -> bo, free.
// - Moi bo dem anh o PSRAM; giai phong khi object anh bi xoa (LV_EVENT_DELETE), khong phai trong
//   destroy() (object con duoc ve trong anh chup chuyen canh).
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "apps/photo_dec.h"
#include "apps/photo_util.h"
#include "apps/photo_wall.h"
#include "sys/fsutil.h"
#include "sys/sdcard.h"
#include "sys/settings.h"
#include "ui/kit.h"
#include "ui/notify.h"
#include "ui/theme.h"

#if (LVGL_VERSION_MAJOR > 9) || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
#define LBL_DOTS  LV_LABEL_LONG_MODE_DOTS
#else
#define LBL_DOTS  LV_LABEL_LONG_DOT
#endif

#define PICS_DIR    SDCARD_ROOT "/Pictures"
#define MAX_PICS    200
#define PATH_LEN    256
#define THUMB       74
#define GAP         4
#define COLS        3
#define QUEUE_LEN   24
#define PREFETCH_ROWS 1
#define WORKER_STACK 6144
#define SWIPE_EDGE  24       // vuot bat dau o mep trai: de app_mgr xu ly "back"

#define PSRAM_CAPS  (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static const char *TAG = "photos";

// Co trong LVGL nhung khong nam o header cong khai.
void lv_image_cache_drop(const void *src);

typedef enum { TS_NONE, TS_QUEUED, TS_DONE, TS_FAIL } tstate_t;

typedef struct {
    char name[128];
    uint16_t *th;            // thumbnail THUMB x THUMB (PSRAM)
    lv_image_dsc_t dsc;
    lv_obj_t *img;
    uint8_t state;
} pic_t;

// Mot phien mo app. Giai phong khi content bi xoa (sau destroy + hieu ung dong).
typedef struct {
    pic_t *pics;
    int n;
} session_t;

typedef enum { J_THUMB, J_VIEW, J_WALL, J_QUIT } jkind_t;

typedef struct {
    jkind_t k;
    uint32_t gen;
    uint32_t seq;
    int idx;
    char path[PATH_LEN];
} job_t;

typedef struct {
    jkind_t k;
    uint32_t gen;
    uint32_t seq;
    int idx;
    pd_err_t err;
    uint16_t *px;
    uint32_t w, h;
} res_t;

// Anh dang xem: gan vao object anh, free khi object bi xoa
typedef struct {
    uint16_t *buf;
    lv_image_dsc_t dsc;
} vbuf_t;

static bool s_open;
static uint32_t s_gen;
static session_t *s_ses;
static QueueHandle_t s_q;
EXT_RAM_BSS_ATTR static char s_dir[PATH_LEN];       // PSRAM: RAM noi hiem
EXT_RAM_BSS_ATTR static char s_pending[PATH_LEN];   // photos_open_file: mo thang anh nay
static lv_timer_t *s_defer;          // mo trinh xem tre (tu Files) / quet thumbnail lan dau
static lv_timer_t *s_save_timer;     // ghi hinh nen sau khi "Saving..." da ve

static struct {
    lv_obj_t *content;
    lv_obj_t *grid;
    lv_obj_t *msg;
} s_ui;

static struct {
    lv_obj_t *page;
    lv_obj_t *img;
    vbuf_t *vb;
    lv_obj_t *wait;
    lv_obj_t *count;
    lv_obj_t *name;
    lv_obj_t *bar;
    lv_obj_t *wall_btn;
    lv_obj_t *status;
    int idx;
    uint32_t seq;
    bool zoom;
    bool loaded;
    int32_t ox, oy;          // do lech khi phong (tam anh so voi tam man)
    int32_t img_w, img_h;
    lv_point_t press;
    int32_t press_ox, press_oy;
    uint16_t *wall_px;       // ket qua cho ghi (PSRAM)
} s_v;

static void view_show(int idx);
static void request_visible(void);

// =====================================================================
// Task nen
// =====================================================================

static void res_apply(void *arg);

static void worker(void *arg)
{
    QueueHandle_t q = (QueueHandle_t)arg;
    job_t *j = heap_caps_malloc(sizeof(job_t), PSRAM_CAPS);
    while (j && xQueueReceive(q, j, portMAX_DELAY) == pdTRUE) {
        if (j->k == J_QUIT) {
            break;
        }
        res_t *r = heap_caps_calloc(1, sizeof(res_t), PSRAM_CAPS);
        if (!r) {
            continue;
        }
        r->k = j->k;
        r->gen = j->gen;
        r->seq = j->seq;
        r->idx = j->idx;
        if (j->k == J_THUMB) {
            r->err = photo_decode(j->path, THUMB, THUMB, PD_COVER, &r->px, &r->w, &r->h, NULL, NULL);
        } else if (j->k == J_VIEW) {
            r->err = photo_decode(j->path, THEME_SCREEN_W, THEME_SCREEN_H, PD_FIT, &r->px, &r->w, &r->h, NULL, NULL);
        } else {
            r->err = photo_decode(j->path, THEME_SCREEN_W, THEME_SCREEN_H, PD_COVER, &r->px, &r->w, &r->h, NULL, NULL);
        }
        bool posted = false;
        if (lvgl_port_lock(0)) {
            posted = lv_async_call(res_apply, r) == LV_RESULT_OK;
            lvgl_port_unlock();
        }
        if (!posted) {
            free(r->px);
            free(r);
        }
    }
    free(j);
    vQueueDeleteWithCaps(q);
    vTaskDeleteWithCaps(NULL);
}

static bool send_job(jkind_t k, int idx, uint32_t seq, bool front)
{
    if (!s_q || !s_ses || idx < 0 || idx >= s_ses->n) {
        return false;
    }
    job_t *j = heap_caps_malloc(sizeof(job_t), PSRAM_CAPS);
    if (!j) {
        return false;
    }
    j->k = k;
    j->gen = s_gen;
    j->seq = seq;
    j->idx = idx;
    bool ok = false;
    if (snprintf(j->path, sizeof(j->path), "%s/%s", s_dir, s_ses->pics[idx].name) < (int)sizeof(j->path)) {
        ok = (front ? xQueueSendToFront(s_q, j, 0) : xQueueSendToBack(s_q, j, 0)) == pdTRUE;
    }
    free(j);
    return ok;
}

// =====================================================================
// Thumbnail
// =====================================================================

static void thumb_apply(res_t *r)
{
    pic_t *p = &s_ses->pics[r->idx];
    if (r->err != PD_OK || !r->px || r->w != THUMB || r->h != THUMB) {
        p->state = TS_FAIL;
        free(r->px);
        if (p->img) {
            lv_obj_t *l = lv_label_create(lv_obj_get_parent(p->img));
            lv_label_set_text(l, r->err == PD_ERR_TOO_LARGE ? LV_SYMBOL_WARNING : LV_SYMBOL_CLOSE);
            lv_obj_set_style_text_opa(l, LV_OPA_60, 0);
            lv_obj_center(l);
        }
        return;
    }
    free(p->th);
    p->th = r->px;
    memset(&p->dsc, 0, sizeof(p->dsc));
    p->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    p->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    p->dsc.header.w = THUMB;
    p->dsc.header.h = THUMB;
    p->dsc.header.stride = THUMB * 2;
    p->dsc.data_size = THUMB * THUMB * 2;
    p->dsc.data = (const uint8_t *)p->th;
    p->state = TS_DONE;
    if (p->img) {
        lv_image_set_src(p->img, &p->dsc);
    }
}

static void request_visible(void)
{
    if (!s_open || !s_ses || !s_ui.grid || s_ses->n == 0) {
        return;
    }
    int32_t row_h = THUMB + GAP;
    int32_t sy = lv_obj_get_scroll_y(s_ui.content);
    int32_t h = lv_obj_get_height(s_ui.content);
    int32_t top = sy - lv_obj_get_y(s_ui.grid);
    int first = top < 0 ? 0 : (int)(top / row_h);
    int last = (int)((top + h) / row_h) + PREFETCH_ROWS;
    for (int r = first; r <= last; r++) {
        for (int c = 0; c < COLS; c++) {
            int i = r * COLS + c;
            if (i >= s_ses->n) {
                return;
            }
            pic_t *p = &s_ses->pics[i];
            if (p->state != TS_NONE) {
                continue;
            }
            if (!send_job(J_THUMB, i, 0, false)) {
                return;   // hang doi day: lan cuon sau thu tiep
            }
            p->state = TS_QUEUED;
        }
    }
}

static void scroll_end_cb(lv_event_t *e)
{
    (void)e;
    request_visible();
}

// =====================================================================
// Trinh xem
// =====================================================================

static void vbuf_delete_cb(lv_event_t *e)
{
    vbuf_t *vb = (vbuf_t *)lv_event_get_user_data(e);
    if (vb) {
        lv_image_cache_drop(&vb->dsc);
        free(vb->buf);
        free(vb);
    }
    if (s_v.img == lv_event_get_target(e)) {
        s_v.img = NULL;
        s_v.vb = NULL;
    }
}

static void view_apply_offset(void)
{
    if (!s_v.img) {
        return;
    }
    if (s_v.zoom) {
        int32_t mx = s_v.img_w > THEME_SCREEN_W / 2 ? s_v.img_w - THEME_SCREEN_W / 2 : 0;   // (2w - 240) / 2
        int32_t my = s_v.img_h > THEME_SCREEN_H / 2 ? s_v.img_h - THEME_SCREEN_H / 2 : 0;
        if (s_v.ox > mx) s_v.ox = mx;
        if (s_v.ox < -mx) s_v.ox = -mx;
        if (s_v.oy > my) s_v.oy = my;
        if (s_v.oy < -my) s_v.oy = -my;
    } else {
        s_v.ox = s_v.oy = 0;
    }
    lv_obj_align(s_v.img, LV_ALIGN_CENTER, s_v.ox, s_v.oy);
}

static void view_set_zoom(bool on, const lv_point_t *at)
{
    if (!s_v.img || !s_v.loaded) {
        return;
    }
    s_v.zoom = on;
    lv_image_set_scale(s_v.img, on ? 512 : 256);
    if (on && at) {
        // giu diem cham o cho cu: tam anh dich ra xa diem cham gap doi
        s_v.ox = (THEME_SCREEN_W / 2 - at->x);
        s_v.oy = (THEME_SCREEN_H / 2 - at->y);
    }
    view_apply_offset();
    if (on) {
        lv_obj_add_flag(s_v.bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_v.page, APP_MGR_NO_BACK_GESTURE);   // keo tu mep trai = xem anh
    } else {
        lv_obj_remove_flag(s_v.bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_v.page, APP_MGR_NO_BACK_GESTURE);
    }
}

static void view_apply(res_t *r)
{
    if (!s_v.page || r->seq != s_v.seq) {
        free(r->px);
        return;
    }
    if (s_v.wait) {
        lv_obj_add_flag(s_v.wait, LV_OBJ_FLAG_HIDDEN);
    }
    if (r->err != PD_OK || !r->px) {
        free(r->px);
        lv_label_set_text(s_v.status, photo_err_text(r->err));
        lv_obj_set_style_text_color(s_v.status, THEME_ORANGE, 0);
        return;
    }
    if (!s_v.img) {
        vbuf_t *vb = heap_caps_calloc(1, sizeof(vbuf_t), PSRAM_CAPS);
        if (!vb) {
            free(r->px);
            return;
        }
        s_v.vb = vb;
        s_v.img = lv_image_create(s_v.page);
        lv_obj_remove_flag(s_v.img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_v.img, vbuf_delete_cb, LV_EVENT_DELETE, vb);
        lv_obj_move_to_index(s_v.img, 0);
    } else {
        lv_image_cache_drop(&s_v.vb->dsc);
        free(s_v.vb->buf);
    }
    vbuf_t *vb = s_v.vb;
    vb->buf = r->px;
    memset(&vb->dsc, 0, sizeof(vb->dsc));
    vb->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    vb->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    vb->dsc.header.w = r->w;
    vb->dsc.header.h = r->h;
    vb->dsc.header.stride = r->w * 2;
    vb->dsc.data_size = r->w * r->h * 2;
    vb->dsc.data = (const uint8_t *)vb->buf;
    lv_image_set_src(s_v.img, &vb->dsc);
    lv_obj_set_size(s_v.img, (int32_t)r->w, (int32_t)r->h);
    lv_image_set_pivot(s_v.img, (int32_t)r->w / 2, (int32_t)r->h / 2);
    lv_image_set_scale(s_v.img, 256);
    lv_obj_remove_flag(s_v.img, LV_OBJ_FLAG_HIDDEN);
    s_v.img_w = (int32_t)r->w;
    s_v.img_h = (int32_t)r->h;
    s_v.loaded = true;
    s_v.zoom = false;
    view_apply_offset();
    lv_obj_remove_state(s_v.wall_btn, LV_STATE_DISABLED);
}

static void save_wall_tick(lv_timer_t *t)
{
    (void)t;
    s_save_timer = NULL;
    uint16_t *px = s_v.wall_px;
    s_v.wall_px = NULL;
    if (!px) {
        return;
    }
    bool ok = photo_wall_save(px);
    if (ok) {
        theme_set_wallpaper_pixels(px);
        settings_set_wallpaper(THEME_WALLPAPER_PHOTO);
        notify_post(LV_SYMBOL_IMAGE, "Wallpaper set");
    } else {
        notify_post(LV_SYMBOL_WARNING, "Could not save wallpaper");
    }
    free(px);
    if (s_v.page && s_v.status) {
        lv_label_set_text(s_v.status, ok ? "Wallpaper set" : "Save failed");
        lv_obj_set_style_text_color(s_v.status, ok ? THEME_GREEN : THEME_RED, 0);
        lv_obj_remove_state(s_v.wall_btn, LV_STATE_DISABLED);
    }
}

static void wall_apply(res_t *r)
{
    if (r->err != PD_OK || !r->px || r->w != THEME_SCREEN_W || r->h != THEME_SCREEN_H) {
        free(r->px);
        if (s_v.page) {
            lv_label_set_text(s_v.status, r->err != PD_OK ? photo_err_text(r->err) : "Failed");
            lv_obj_set_style_text_color(s_v.status, THEME_RED, 0);
            lv_obj_remove_state(s_v.wall_btn, LV_STATE_DISABLED);
        }
        return;
    }
    free(s_v.wall_px);
    s_v.wall_px = r->px;
    if (s_v.page) {
        lv_label_set_text(s_v.status, "Saving...");
        lv_obj_set_style_text_color(s_v.status, lv_color_white(), 0);
    }
    if (s_save_timer) {
        lv_timer_delete(s_save_timer);
    }
    // Ghi ~150 KB vao SPIFFS chan task LVGL ~1 s: de "Saving..." ve truoc
    s_save_timer = lv_timer_create(save_wall_tick, 60, NULL);
    lv_timer_set_repeat_count(s_save_timer, 1);
}

static void res_apply(void *arg)
{
    res_t *r = (res_t *)arg;
    if (!s_open || r->gen != s_gen || !s_ses || r->idx < 0 || r->idx >= s_ses->n) {
        free(r->px);
        free(r);
        return;
    }
    switch (r->k) {
    case J_THUMB: thumb_apply(r); break;
    case J_VIEW:  view_apply(r); break;
    case J_WALL:  wall_apply(r); break;
    default:      free(r->px); break;
    }
    free(r);
}

static void wall_btn_cb(lv_event_t *e)
{
    (void)e;
    if (!s_v.page || !s_v.loaded || lv_obj_has_state(s_v.wall_btn, LV_STATE_DISABLED)) {
        return;
    }
    if (send_job(J_WALL, s_v.idx, s_v.seq, true)) {
        lv_obj_add_state(s_v.wall_btn, LV_STATE_DISABLED);
        lv_label_set_text(s_v.status, "Preparing...");
        lv_obj_set_style_text_color(s_v.status, lv_color_white(), 0);
    }
}

static void page_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!s_v.page || !indev) {
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        lv_indev_get_point(indev, &s_v.press);
        s_v.press_ox = s_v.ox;
        s_v.press_oy = s_v.oy;
    } else if (code == LV_EVENT_PRESSING) {
        if (s_v.zoom) {
            lv_point_t p;
            lv_indev_get_point(indev, &p);
            s_v.ox = s_v.press_ox + (p.x - s_v.press.x);
            s_v.oy = s_v.press_oy + (p.y - s_v.press.y);
            view_apply_offset();
        }
    } else if (code == LV_EVENT_GESTURE) {
        if (s_v.zoom || !s_ses || s_v.press.x < SWIPE_EDGE) {
            return;
        }
        lv_dir_t d = lv_indev_get_gesture_dir(indev);
        if (d == LV_DIR_LEFT && s_v.idx + 1 < s_ses->n) {
            lv_indev_wait_release(indev);
            view_show(s_v.idx + 1);
        } else if (d == LV_DIR_RIGHT && s_v.idx > 0) {
            lv_indev_wait_release(indev);
            view_show(s_v.idx - 1);
        }
    } else if (code == LV_EVENT_DOUBLE_CLICKED) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        view_set_zoom(!s_v.zoom, &p);
    }
}

static void view_back_cb(lv_event_t *e)
{
    (void)e;
    app_mgr_back_page();
}

static void view_pop(void)
{
    // Trang sap bi xoa; object anh tu free bo dem trong LV_EVENT_DELETE
    if (s_save_timer) {
        lv_timer_delete(s_save_timer);
        s_save_timer = NULL;
    }
    free(s_v.wall_px);
    memset(&s_v, 0, sizeof(s_v));
}

static void view_show(int idx)
{
    if (!s_v.page || !s_ses || idx < 0 || idx >= s_ses->n) {
        return;
    }
    s_v.idx = idx;
    s_v.seq++;
    s_v.loaded = false;
    if (s_v.zoom) {
        view_set_zoom(false, NULL);
    }
    s_v.zoom = false;
    if (s_v.img) {
        lv_obj_add_flag(s_v.img, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_remove_flag(s_v.wait, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_v.bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_v.page, APP_MGR_NO_BACK_GESTURE);
    lv_obj_add_state(s_v.wall_btn, LV_STATE_DISABLED);
    lv_label_set_text_fmt(s_v.count, "%d / %d", idx + 1, s_ses->n);
    lv_label_set_text(s_v.name, s_ses->pics[idx].name);
    lv_label_set_text(s_v.status, "");
    if (!send_job(J_VIEW, idx, s_v.seq, true)) {
        lv_obj_add_flag(s_v.wait, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_v.status, "Busy, try again");
    }
}

static lv_obj_t *small_label(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_label_set_text(l, "");
    return l;
}

static void view_open(int idx)
{
    if (!s_open || !s_ses || idx < 0 || idx >= s_ses->n || s_v.page) {
        return;
    }
    lv_obj_t *page = app_mgr_push_fullscreen(view_pop);
    if (!page) {
        return;
    }
    memset(&s_v, 0, sizeof(s_v));
    s_v.page = page;
    lv_obj_add_flag(page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(page, page_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(page, page_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(page, page_event_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(page, page_event_cb, LV_EVENT_DOUBLE_CLICKED, NULL);

    lv_obj_t *sp = lv_spinner_create(page);
    lv_spinner_set_anim_params(sp, 1000, 270);
    lv_obj_set_size(sp, 40, 40);
    lv_obj_set_style_arc_width(sp, 4, 0);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_white(), 0);
    lv_obj_set_style_arc_opa(sp, LV_OPA_20, 0);
    lv_obj_set_style_arc_color(sp, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_remove_flag(sp, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(sp);
    s_v.wait = sp;

    // Thanh duoi: ten, so thu tu, nut hinh nen, trang thai
    lv_obj_t *bar = lv_obj_create(page);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, THEME_SCREEN_W, 92);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(bar, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_60, 0);
    lv_obj_set_style_pad_all(bar, 6, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_v.bar = bar;

    s_v.name = small_label(bar, &font_vi_14);
    lv_label_set_long_mode(s_v.name, LBL_DOTS);
    lv_obj_set_size(s_v.name, 170, 18);
    lv_obj_align(s_v.name, LV_ALIGN_TOP_LEFT, 0, 0);
    s_v.count = small_label(bar, &font_vi_12);
    lv_obj_set_style_text_opa(s_v.count, LV_OPA_70, 0);
    lv_obj_align(s_v.count, LV_ALIGN_TOP_RIGHT, 0, 2);

    s_v.wall_btn = kit_button(bar, LV_SYMBOL_IMAGE " Set as wallpaper", THEME_ACCENT);
    lv_obj_set_width(s_v.wall_btn, 200);
    lv_obj_align(s_v.wall_btn, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_add_event_cb(s_v.wall_btn, wall_btn_cb, LV_EVENT_CLICKED, NULL);

    s_v.status = small_label(bar, &font_vi_12);
    lv_obj_align(s_v.status, LV_ALIGN_BOTTOM_MID, 0, 0);

    // Nut quay lai (luon hien, ke ca khi phong to): trang toan man hinh khong co thanh tieu de
    lv_obj_t *back = lv_button_create(page);
    lv_obj_remove_style_all(back);
    lv_obj_set_size(back, 40, 40);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 8, 26);
    lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(back, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_50, 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_80, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(back, 10);
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(bl, lv_color_white(), 0);
    lv_obj_center(bl);
    lv_obj_add_event_cb(back, view_back_cb, LV_EVENT_CLICKED, NULL);

    view_show(idx);
}

// =====================================================================
// Luoi
// =====================================================================

static void tile_click_cb(lv_event_t *e)
{
    view_open((int)(intptr_t)lv_event_get_user_data(e));
}

static void session_free_cb(lv_event_t *e)
{
    session_t *ses = (session_t *)lv_event_get_user_data(e);
    if (ses) {
        if (ses->pics) {
            for (int i = 0; i < ses->n; i++) {
                if (ses->pics[i].th) {
                    lv_image_cache_drop(&ses->pics[i].dsc);
                    free(ses->pics[i].th);
                }
            }
            free(ses->pics);
        }
        free(ses);
    }
    if (s_ui.content == lv_event_get_target(e)) {
        memset(&s_ui, 0, sizeof(s_ui));
    }
    if (s_ses == ses) {
        s_ses = NULL;
    }
}

static void show_msg(const char *sym, const char *text)
{
    lv_obj_t *c = s_ui.content;
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *ic = lv_label_create(c);
    lv_label_set_text(ic, sym);
    lv_obj_set_style_text_font(ic, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_opa(ic, LV_OPA_60, 0);
    lv_obj_set_style_pad_top(ic, 50, 0);
    s_ui.msg = lv_label_create(c);
    lv_label_set_text(s_ui.msg, text);
    lv_obj_set_style_text_opa(s_ui.msg, LV_OPA_80, 0);
}

static int list_images(const char *dir, session_t *ses)
{
    fs_entry_t *e = NULL;
    int n = fs_list(dir, &e, 400);
    if (n < 0) {
        return -1;
    }
    int cnt = 0;
    for (int i = 0; i < n && cnt < MAX_PICS; i++) {
        if (!e[i].is_dir && img_type_of(e[i].name) != IMG_NONE) {
            cnt++;
        }
    }
    ses->pics = cnt ? heap_caps_calloc((size_t)cnt, sizeof(pic_t), PSRAM_CAPS) : NULL;
    ses->n = 0;
    if (cnt && !ses->pics) {
        free(e);
        return -1;
    }
    for (int i = 0; i < n && ses->n < cnt; i++) {
        if (!e[i].is_dir && img_type_of(e[i].name) != IMG_NONE) {
            snprintf(ses->pics[ses->n++].name, sizeof(ses->pics[0].name), "%s", e[i].name);
        }
    }
    free(e);
    return ses->n;
}

static void build_grid(void)
{
    lv_obj_t *c = s_ui.content;
    lv_obj_t *g = lv_obj_create(c);
    lv_obj_remove_style_all(g);
    lv_obj_set_size(g, THEME_SCREEN_W, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_hor(g, (THEME_SCREEN_W - COLS * THUMB - (COLS - 1) * GAP) / 2, 0);
    lv_obj_set_style_pad_ver(g, GAP, 0);
    lv_obj_set_style_pad_row(g, GAP, 0);
    lv_obj_set_style_pad_column(g, GAP, 0);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_ui.grid = g;
    for (int i = 0; i < s_ses->n; i++) {
        lv_obj_t *t = lv_obj_create(g);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, THUMB, THUMB);
        lv_obj_set_style_bg_color(t, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_10, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_40, LV_STATE_PRESSED);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, tile_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *im = lv_image_create(t);
        lv_obj_set_size(im, THUMB, THUMB);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(im);
        s_ses->pics[i].img = im;
    }
}

static void defer_tick(lv_timer_t *t)
{
    (void)t;
    s_defer = NULL;
    if (!s_open || !s_ses) {
        return;
    }
    request_visible();
    if (s_pending[0]) {
        const char *base = strrchr(s_pending, '/');
        base = base ? base + 1 : s_pending;
        int idx = -1;
        for (int i = 0; i < s_ses->n; i++) {
            if (strcmp(s_ses->pics[i].name, base) == 0) {
                idx = i;
                break;
            }
        }
        s_pending[0] = 0;
        if (idx >= 0) {
            view_open(idx);
        }
    }
}

static void photos_create(lv_obj_t *content)
{
    memset(&s_ui, 0, sizeof(s_ui));
    memset(&s_v, 0, sizeof(s_v));
    s_ui.content = content;
    s_gen++;
    s_open = true;
    s_ses = heap_caps_calloc(1, sizeof(session_t), PSRAM_CAPS);
    lv_obj_add_event_cb(content, session_free_cb, LV_EVENT_DELETE, s_ses);
    lv_obj_set_style_pad_all(content, 0, 0);
    if (!s_ses) {
        show_msg(LV_SYMBOL_WARNING, "Not enough memory");
        return;
    }

    int n = -1;
    if (sdcard_io_begin()) {
        if (s_pending[0]) {
            snprintf(s_dir, sizeof(s_dir), "%s", s_pending);
            fs_parent(s_dir);
            n = list_images(s_dir, s_ses);
        } else {
            snprintf(s_dir, sizeof(s_dir), "%s", PICS_DIR);
            n = list_images(s_dir, s_ses);
            if (n < 0) {              // chua co /Pictures: duyet goc the 1 cap
                snprintf(s_dir, sizeof(s_dir), "%s", SDCARD_ROOT);
                n = list_images(s_dir, s_ses);
            }
        }
        sdcard_io_end();
    } else {
        s_pending[0] = 0;
        show_msg(LV_SYMBOL_SD_CARD, "No SD card");
        return;
    }
    if (n <= 0) {
        s_pending[0] = 0;
        show_msg(LV_SYMBOL_IMAGE, n < 0 ? "Cannot read card" : "No pictures");
        return;
    }

    QueueHandle_t q = xQueueCreateWithCaps(QUEUE_LEN, sizeof(job_t), PSRAM_CAPS);
    if (!q) {
        show_msg(LV_SYMBOL_WARNING, "Not enough memory");
        return;
    }
    // Stack PSRAM: task chi doc the nho (khong ghi flash/NVS/SPIFFS)
    if (xTaskCreatePinnedToCoreWithCaps(worker, "photos", WORKER_STACK, q, 3, NULL, 0, PSRAM_CAPS) != pdPASS) {
        vQueueDeleteWithCaps(q);
        show_msg(LV_SYMBOL_WARNING, "Not enough memory");
        return;
    }
    s_q = q;

    build_grid();
    lv_obj_add_event_cb(content, scroll_end_cb, LV_EVENT_SCROLL_END, NULL);
    s_defer = lv_timer_create(defer_tick, 350, NULL);   // sau hieu ung mo app
    lv_timer_set_repeat_count(s_defer, 1);
}

static void photos_destroy(void)
{
    s_open = false;
    s_gen++;
    if (s_defer) {
        lv_timer_delete(s_defer);
        s_defer = NULL;
    }
    if (s_save_timer) {
        lv_timer_delete(s_save_timer);
        s_save_timer = NULL;
    }
    free(s_v.wall_px);
    if (s_q) {
        job_t *j = heap_caps_calloc(1, sizeof(job_t), PSRAM_CAPS);
        if (j) {
            j->k = J_QUIT;
            xQueueReset(s_q);    // bo viec cu -> chac chan con cho cho lenh thoat
            if (xQueueSendToFront(s_q, j, 0) != pdTRUE) {
                ESP_LOGW(TAG, "quit not queued");
            }
            free(j);
        }
        s_q = NULL;
    }
    s_pending[0] = 0;
    memset(&s_v, 0, sizeof(s_v));
    // s_ui / s_ses duoc xoa khi content bi xoa (session_free_cb)
}

static void switch_to_photos(void *arg)
{
    (void)arg;
    if (app_mgr_is_open()) {
        app_mgr_close();
    }
    app_mgr_open(&app_photos);
}

void photos_open_file(const char *path)
{
    if (!path || img_type_of(path) == IMG_NONE || strlen(path) >= sizeof(s_pending)) {
        return;
    }
    snprintf(s_pending, sizeof(s_pending), "%s", path);
    lv_async_call(switch_to_photos, NULL);
}

const app_desc_t app_photos = {
    .name = "Photos",
    .icon = LV_SYMBOL_IMAGE,
    .color = LV_COLOR_MAKE(0xFF, 0x37, 0x5F),
    .create = photos_create,
    .destroy = photos_destroy,
};
