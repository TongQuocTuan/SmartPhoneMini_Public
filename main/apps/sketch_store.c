// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/sketch_store.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "nvs.h"
#include "sys/sdstore.h"
#include "sys/storage.h"

static const char *TAG = "sketch_store";

#define NVS_KEY  "ids"             // chi muc ban ve noi bo (/data)
#define KEY_CIDS "cids"            // goi y: id dang co tren the (dung khi the vang mat)

static const char *nvs_ns(void)
{
    return "sketch";
}

static void int_path(int id, char *buf, size_t n)
{
    snprintf(buf, n, STORAGE_ROOT "/sk%d.bin", id);
}

static void card_path(int id, char *buf, size_t n)
{
    snprintf(buf, n, "%s/sk%d.bin", sdstore_dir(SDS_SKETCH), id);
}

static bool valid(int id)
{
    return id >= 0 && id < SKETCH_MAX;
}

// Danh sach id noi bo: mat na bit trong NVS (readdir tren SPIFFS ~9 MB mat ~290 ms).
static uint8_t nvs_u8(const char *key)
{
    uint8_t m = 0;
    nvs_handle_t h;
    if (nvs_open(nvs_ns(), NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, key, &m);
        nvs_close(h);
    }
    return m;
}

static void nvs_set(const char *key, uint8_t m)
{
    if (nvs_u8(key) == m) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open(nvs_ns(), NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, key, m);
    nvs_commit(h);
    nvs_close(h);
}

static uint8_t index_get(void)
{
    return storage_ready() ? nvs_u8(NVS_KEY) : 0;
}

static void index_set(int id, bool on)
{
    uint8_t m = nvs_u8(NVS_KEY);
    nvs_set(NVS_KEY, on ? (uint8_t)(m | (1u << id)) : (uint8_t)(m & ~(1u << id)));
}

// Trong sdstore_begin
static uint8_t card_mask(void)
{
    return (uint8_t)sdstore_scan(sdstore_dir(SDS_SKETCH), "sk", ".bin", SKETCH_MAX);
}

bool sketch_can_save(void)
{
    return storage_ready() || sdcard_present();
}

int sketch_list(int *ids, int max)
{
    sdstore_lock();
    uint8_t in = index_get(), cm = 0;
    if (sdstore_begin()) {
        cm = card_mask();
        sdstore_end();
        nvs_set(KEY_CIDS, cm);
    }
    sdstore_unlock();
    int n = 0;
    for (int id = 0; id < SKETCH_MAX && n < max; id++) {
        if (cm & (1u << id)) {
            ids[n++] = id;
        }
    }
    for (int id = 0; id < SKETCH_MAX && n < max; id++) {
        if ((in & (1u << id)) && !(cm & (1u << id))) {
            ids[n++] = id;
        }
    }
    return n;
}

static esp_err_t save_internal(int id, const uint16_t *px)
{
    if (!storage_ready()) {
        return ESP_ERR_INVALID_STATE;
    }
    char p[32];
    int_path(id, p, sizeof(p));
    size_t w = 0;
    for (int attempt = 0; attempt < 2 && w != SKETCH_BYTES; attempt++) {
        if (attempt == 1) {
            storage_reclaim(SKETCH_BYTES * 2);   /* ENOSPC on a near-empty SPIFFS */
        }
        FILE *f = fopen(p, "wb");
        if (!f) {
            continue;
        }
        w = fwrite(px, 1, SKETCH_BYTES, f);
        if (fclose(f) != 0) {
            w = 0;
        }
    }
    if (w != SKETCH_BYTES) {
        remove(p);
        return ESP_FAIL;
    }
    index_set(id, true);
    return ESP_OK;
}

static void remove_internal(int id)
{
    if (!storage_ready()) {
        return;
    }
    char p[32];
    int_path(id, p, sizeof(p));
    index_set(id, false);
    remove(p);
}

esp_err_t sketch_save(int id, const uint16_t *px)
{
    if (!valid(id)) {
        return ESP_ERR_INVALID_ARG;
    }
    sdstore_lock();
    esp_err_t err = ESP_FAIL;
    if (sdstore_begin()) {
        char p[64];
        card_path(id, p, sizeof(p));
        err = sdstore_write(p, px, SKETCH_BYTES);
        uint8_t cm = err == ESP_OK ? card_mask() : 0;
        sdstore_end();
        if (err == ESP_OK) {
            nvs_set(KEY_CIDS, cm);
            if (index_get() & (1u << id)) {
                remove_internal(id);   // ban tren the da kiem -> bo ban noi bo cu
            }
        } else {
            ESP_LOGW(TAG, "card save sk%d failed, saving internally", id);
        }
    }
    if (err != ESP_OK) {
        err = save_internal(id, px);
    }
    sdstore_unlock();
    return err;
}

static esp_err_t load_file(const char *p, uint16_t *px)
{
    struct stat st;
    if (stat(p, &st) != 0) {
        return ESP_ERR_NOT_FOUND;
    }
    if (st.st_size != SKETCH_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    FILE *f = fopen(p, "rb");
    if (!f) {
        return ESP_FAIL;
    }
    size_t r = fread(px, 1, SKETCH_BYTES, f);
    fclose(f);
    return r == SKETCH_BYTES ? ESP_OK : ESP_FAIL;
}

esp_err_t sketch_load(int id, uint16_t *px)
{
    if (!valid(id)) {
        return ESP_ERR_INVALID_ARG;
    }
    sdstore_lock();
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (sdstore_begin()) {
        char p[64];
        card_path(id, p, sizeof(p));
        if (sdstore_recover(p)) {
            err = load_file(p, px);
        }
        sdstore_end();
    }
    if (err == ESP_ERR_NOT_FOUND || (err != ESP_OK && (index_get() & (1u << id)))) {
        if (storage_ready()) {
            char p[32];
            int_path(id, p, sizeof(p));
            err = load_file(p, px);
        } else if (err == ESP_ERR_NOT_FOUND) {
            err = ESP_ERR_INVALID_STATE;
        }
    }
    sdstore_unlock();
    return err;
}

esp_err_t sketch_delete(int id)
{
    if (!valid(id)) {
        return ESP_ERR_INVALID_ARG;
    }
    sdstore_lock();
    bool had = false;
    if (storage_ready()) {
        char p[32];
        int_path(id, p, sizeof(p));
        had = (index_get() & (1u << id)) != 0;
        index_set(id, false);
        had |= remove(p) == 0;
    }
    if (sdstore_begin()) {
        char p[64];
        card_path(id, p, sizeof(p));
        had |= sdstore_recover(p);
        sdstore_remove(p);
        uint8_t cm = card_mask();
        sdstore_end();
        nvs_set(KEY_CIDS, cm);
    }
    sdstore_unlock();
    return had ? ESP_OK : ESP_ERR_NOT_FOUND;
}

int sketch_new_id(void)
{
    if (!sketch_can_save()) {
        return -1;
    }
    sdstore_lock();
    uint8_t used = index_get();
    if (sdstore_begin()) {
        used |= card_mask();
        sdstore_end();
    } else {
        used |= nvs_u8(KEY_CIDS);      // khong co the: tranh id dang nam tren the
    }
    sdstore_unlock();
    for (int id = 0; id < SKETCH_MAX; id++) {
        if (!(used & (1u << id))) {
            return id;
        }
    }
    return -1;
}

// Chuyen 1 id noi bo. Trong khoa + sdstore_begin. true neu ban noi bo da duoc xoa.
static bool migrate_one(int id)
{
    char ip[32], cp[64];
    int_path(id, ip, sizeof(ip));
    long sz = sdstore_size(ip);
    if (sz < 0) {
        index_set(id, false);          // chi muc cu tro vao file khong con
        return false;
    }
    if (sz != SKETCH_BYTES) {
        ESP_LOGW(TAG, "%s: bad size %ld, left in place", ip, sz);
        return false;
    }
    uint8_t cm = card_mask();
    int target = id;
    if (cm & (1u << id)) {
        card_path(id, cp, sizeof(cp));
        if (sdstore_same(ip, cp)) {    // mat dien giua chep va xoa lan truoc
            remove_internal(id);
            return true;
        }
        uint8_t used = cm | index_get();
        target = -1;
        for (int i = 0; i < SKETCH_MAX && target < 0; i++) {
            if (!(used & (1u << i))) {
                target = i;
            }
        }
        if (target < 0) {
            ESP_LOGW(TAG, "sk%d: id taken on card and no free id, keeping it internal", id);
            return false;
        }
        ESP_LOGW(TAG, "sk%d: id taken on card, moving to sk%d", id, target);
    }
    card_path(target, cp, sizeof(cp));
    // sdstore_copy so sanh tung byte voi ban goc truoc khi doi ten; so lai sau doi ten roi moi xoa
    if (sdstore_copy(ip, cp) != ESP_OK || !sdstore_same(ip, cp)) {
        ESP_LOGW(TAG, "sk%d: copy to card failed", id);
        return false;
    }
    nvs_set(KEY_CIDS, card_mask());
    remove_internal(id);
    return true;
}

int sketch_migrate(int *left, int *found)
{
    int moved = 0;
    if (found) *found = 0;
    if (!storage_ready()) {
        if (left) *left = 0;
        return 0;
    }
    // Chi muc NVS + file mo coi (vd khoi phuc tu ban sao luu cu: file co ma chi muc khong co)
    sdstore_lock();
    uint8_t m = index_get();
    for (int id = 0; id < SKETCH_MAX; id++) {
        char ip[32];
        int_path(id, ip, sizeof(ip));
        if (!(m & (1u << id)) && sdstore_size(ip) == SKETCH_BYTES) {
            index_set(id, true);
            m |= (uint8_t)(1u << id);
        }
    }
    sdstore_unlock();
    for (int id = 0; id < SKETCH_MAX && found; id++) {
        *found += (m >> id) & 1;
    }
    for (int id = 0; id < SKETCH_MAX; id++) {
        if (!(m & (1u << id))) {
            continue;
        }
        sdstore_lock();
        if (sdstore_begin()) {
            if (migrate_one(id)) {
                moved++;
            }
            sdstore_end();
        }
        sdstore_unlock();
    }
    sdstore_lock();
    uint8_t rest = index_get();
    sdstore_unlock();
    int n = 0;
    for (int id = 0; id < SKETCH_MAX; id++) {
        n += (rest >> id) & 1;
    }
    if (left) {
        *left = n;
    }
    if (moved) {
        ESP_LOGI(TAG, "moved %d sketch(es) to the card", moved);
    }
    return moved;
}
