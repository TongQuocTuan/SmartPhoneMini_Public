// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Tu danh thuc: xem wakeword.h. srmodels.bin (wn9_hiesp, wn9_alexa, wn9_jarvis_tts) duoc CMake dong goi va
// nhung vao rodata; srmodel_load doc thang tu flash (khong chep), WakeNet tu chep he so sang PSRAM khi create.
// Moi model mot bo nhan dang; cung khoi 512 mau dua qua ca ba.
// Dong: destroy + esp_srmodel_deinit (dat lai danh sach tinh cua esp-sr) -> RAM ve nhu truoc.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   // strcasestr
#endif
#include "sys/wakeword.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "model_path.h"
#include "sdkconfig.h"

static const char *TAG = "ww";

extern const uint8_t srmodels_start[] asm("_binary_srmodels_bin_start");

#define RESET_MS     1500
#define STRICT_DELTA 0.12f   // them vao nguong khi dang phat tra loi
#define MAX_WN       3

// tu khoa tim model trong srmodels.bin -> ten gui may chu
static const struct {
    const char *key;
    const char *word;
} k_words[MAX_WN] = {
    {"jarvis", "Jarvis"},
    {"alexa", "Alexa"},
    {"hiesp", "Hi ESP"},
};

typedef struct {
    const esp_wn_iface_t *iface;
    model_iface_data_t *data;
    const char *word;
    float base;
} wn_t;

struct ww {
    srmodel_list_t *models;
    wn_t wn[MAX_WN];
    int nwn;
    int chunk;
    int mute;   // so khoi con bo qua ket qua (thay clean(): wn9 clean() bi LoadProhibited)
    int n;
    int64_t us;
    char words[48];
};

ww_t *ww_open(void)
{
    ww_t *w = heap_caps_calloc(1, sizeof(*w), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!w) {
        return NULL;
    }
    // WakeNet cap phat nhieu khoi nho (< SPIRAM_MALLOC_ALWAYSINTERNAL) -> mac dinh vao RAM noi.
    // Tam ha nguong ve 0 luc tao de chung vao PSRAM.
    size_t in0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t ps0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    heap_caps_malloc_extmem_enable(0);
    w->models = srmodel_load(srmodels_start);
    for (int i = 0; i < MAX_WN && w->models; i++) {
        char *name = esp_srmodel_filter(w->models, ESP_WN_PREFIX, k_words[i].key);
        const esp_wn_iface_t *iface = name ? esp_wn_handle_from_name(name) : NULL;
        model_iface_data_t *data = iface ? iface->create(name, DET_MODE_95) : NULL;
        if (!data) {
            ESP_LOGW(TAG, "cannot create wakenet '%s' (%s)", k_words[i].key, name ? name : "no model");
            continue;
        }
        int chunk = iface->get_samp_chunksize(data);
        if (w->chunk && chunk != w->chunk) {   // moi bo phai cung kich thuoc khoi
            ESP_LOGW(TAG, "%s: chunk %d != %d, skipped", name, chunk, w->chunk);
            iface->destroy(data);
            continue;
        }
        w->chunk = chunk;
        wn_t *n = &w->wn[w->nwn++];
        n->iface = iface;
        n->data = data;
        n->word = k_words[i].word;
        n->base = iface->get_det_threshold(data, 1);
        ESP_LOGI(TAG, "%s ready: chunk %d, rate %d, threshold %.3f", name, chunk, iface->get_samp_rate(data),
                 n->base);
        size_t len = strlen(w->words);
        snprintf(w->words + len, sizeof(w->words) - len, "%s%s", len ? ", " : "", n->word);
    }
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    ESP_LOGI(TAG, "%d wake words, used internal %d B, psram %d B", w->nwn,
             (int)(in0 - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             (int)(ps0 - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    if (!w->nwn) {
        ww_close(w);
        return NULL;
    }
    return w;
}

int ww_chunk(const ww_t *w)
{
    return w->chunk;
}

const char *ww_words(const ww_t *w)
{
    return w->words;
}

const char *ww_detect(ww_t *w, int16_t *samples)
{
    int64_t t0 = esp_timer_get_time();
    const char *hit = NULL;
    for (int i = 0; i < w->nwn; i++) {
        // detect co the doi samples? khong: wn9 chi doc. Van chay ca ba de trang thai lien tuc.
        if (w->wn[i].iface->detect(w->wn[i].data, samples) == WAKENET_DETECTED) {
            ESP_LOGI(TAG, "model %d '%s' fired%s", i, w->wn[i].word, w->mute > 0 ? " (muted)" : "");
            hit = hit ? hit : w->wn[i].word;
        }
    }
    w->us += esp_timer_get_time() - t0;
    if (++w->n == 500) {   // ~16 s: thoi gian trung binh moi khoi 32 ms (ca ba model)
        ESP_LOGI(TAG, "detect avg %d us / %d ms chunk (%d models)", (int)(w->us / w->n), w->chunk / 16, w->nwn);
        w->us = 0;
        w->n = 0;
    }
    if (w->mute > 0) {
        w->mute--;
        return NULL;
    }
    return hit;
}

void ww_set_strict(ww_t *w, bool strict)
{
    for (int i = 0; i < w->nwn; i++) {
        float t = w->wn[i].base + (strict ? STRICT_DELTA : 0.0f);
        w->wn[i].iface->set_det_threshold(w->wn[i].data, t > 0.95f ? 0.95f : t, 1);
    }
}

void ww_reset(ww_t *w)
{
    // Van cho mau chay qua mang (xoa trang thai cu) nhung bo qua ket qua ~1.5 s
    w->mute = (RESET_MS * 16) / w->chunk;
}

void ww_close(ww_t *w)
{
    if (!w) {
        return;
    }
    for (int i = 0; i < w->nwn; i++) {
        w->wn[i].iface->destroy(w->wn[i].data);
    }
    if (w->models) {
        esp_srmodel_deinit(w->models);   // mmap_handle NULL: chi giai phong bang + dat lai con tro tinh cua esp-sr
    }
    heap_caps_free(w);
}

float ww_gain_db(ww_t *w)
{
    return w->nwn ? w->wn[0].iface->get_vol_gain(w->wn[0].data, -10.0f) : 0.0f;
}

bool ww_mentions(const char *text)
{
    static const char *const names[] = {"jarvis", "javis", "alexa", "esp"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcasestr(text, names[i])) {
            return true;
        }
    }
    return false;
}
