// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Kho ghi chu: the SD truoc, NVS du phong, chuyen nen. Xem notes_store.h / sys/sdstore.h.
#include "apps/notes_store.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "nvs.h"
#include "sys/sdstore.h"

static const char *TAG = "notes_store";

#define KEY_CIDS "cids"            // goi y: slot dang co tren the (dung khi the vang mat)

static const char *ns(void)
{
    return "notes";
}

static void slot_key(int slot, char key[4])
{
    key[0] = 'n';
    key[1] = (char)('0' + slot);
    key[2] = '\0';
}

static void card_path(int slot, char *p, size_t n)
{
    snprintf(p, n, "%s/n%d.txt", sdstore_dir(SDS_NOTES), slot);
}

static bool valid(int slot)
{
    return slot >= 0 && slot < NOTES_MAX;
}

// ---------------------------------------------------------------- NVS

static uint16_t nvs_mask(void)
{
    uint16_t m = 0;
    nvs_handle_t h;
    if (nvs_open(ns(), NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    for (int i = 0; i < NOTES_MAX; i++) {
        char key[4];
        size_t len = 0;
        slot_key(i, key);
        if (nvs_get_str(h, key, NULL, &len) == ESP_OK) {
            m |= (uint16_t)(1u << i);
        }
    }
    nvs_close(h);
    return m;
}

static bool nvs_load(int slot, char *buf, size_t cap)
{
    nvs_handle_t h;
    buf[0] = '\0';
    if (nvs_open(ns(), NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    char key[4];
    slot_key(slot, key);
    size_t len = cap;
    esp_err_t err = nvs_get_str(h, key, buf, &len);
    nvs_close(h);
    if (err != ESP_OK) {
        buf[0] = '\0';
        return false;
    }
    return true;
}

static bool nvs_store(int slot, const char *text)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns(), NVS_READWRITE, &h);
    if (err == ESP_OK) {
        char key[4];
        slot_key(slot, key);
        err = nvs_set_str(h, key, text);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs save n%d: %s", slot, esp_err_to_name(err));
    }
    return err == ESP_OK;
}

static bool nvs_erase(int slot)
{
    nvs_handle_t h;
    if (nvs_open(ns(), NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    char key[4];
    slot_key(slot, key);
    esp_err_t err = nvs_erase_key(h, key);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    } else if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs erase n%d: %s", slot, esp_err_to_name(err));
    }
    return err == ESP_OK;
}

static uint16_t hint_get(void)
{
    uint16_t m = 0;
    nvs_handle_t h;
    if (nvs_open(ns(), NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u16(h, KEY_CIDS, &m);
        nvs_close(h);
    }
    return m;
}

static void hint_set(uint16_t m)
{
    if (hint_get() == m) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open(ns(), NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u16(h, KEY_CIDS, m);
        nvs_commit(h);
        nvs_close(h);
    }
}

// ---------------------------------------------------------------- the (trong sdstore_begin)

static uint16_t card_mask(void)
{
    return (uint16_t)sdstore_scan(sdstore_dir(SDS_NOTES), "n", ".txt", NOTES_MAX);
}

static bool card_load(int slot, char *buf, size_t cap)
{
    char p[96];
    card_path(slot, p, sizeof(p));
    buf[0] = '\0';
    if (!sdstore_recover(p)) {
        return false;
    }
    FILE *f = fopen(p, "rb");
    if (!f) {
        return false;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    bool ok = !ferror(f);
    fclose(f);
    buf[ok ? n : 0] = '\0';
    return ok;
}

// ---------------------------------------------------------------- API

uint16_t notes_store_list(void)
{
    sdstore_lock();
    uint16_t m = nvs_mask();
    if (sdstore_begin()) {
        uint16_t c = card_mask();
        sdstore_end();
        hint_set(c);
        m |= c;
    }
    sdstore_unlock();
    return m;
}

bool notes_store_load(int slot, char *buf, size_t cap)
{
    if (!valid(slot) || cap < 2) {
        return false;
    }
    sdstore_lock();
    bool ok = false;
    if (sdstore_begin()) {
        ok = card_load(slot, buf, cap);
        sdstore_end();
    }
    if (!ok) {
        ok = nvs_load(slot, buf, cap);
    }
    sdstore_unlock();
    return ok;
}

bool notes_store_save(int slot, const char *text, bool *on_card)
{
    if (on_card) {
        *on_card = false;
    }
    if (!valid(slot)) {
        return false;
    }
    size_t len = strnlen(text, NOTE_BYTES - 1);
    sdstore_lock();
    bool ok = false;
    if (sdstore_begin()) {
        char p[96];
        card_path(slot, p, sizeof(p));
        ok = sdstore_write(p, text, len) == ESP_OK;
        uint16_t c = ok ? card_mask() : 0;
        sdstore_end();
        if (ok) {
            hint_set(c);
            nvs_erase(slot);           // ban cu noi bo (neu co): ban tren the da kiem
            if (on_card) {
                *on_card = true;
            }
        } else {
            ESP_LOGW(TAG, "card save n%d failed, saving internally", slot);
        }
    }
    if (!ok) {
        static char tmp[NOTE_BYTES];   // trong khoa sdstore_lock; .bss PSRAM
        memcpy(tmp, text, len);
        tmp[len] = '\0';
        ok = nvs_store(slot, tmp);
    }
    sdstore_unlock();
    return ok;
}

bool notes_store_delete(int slot)
{
    if (!valid(slot)) {
        return false;
    }
    sdstore_lock();
    bool ok = nvs_erase(slot);
    if (sdstore_begin()) {
        char p[96];
        card_path(slot, p, sizeof(p));
        sdstore_remove(p);
        uint16_t c = card_mask();
        ok = ok && (c & (1u << slot)) == 0;
        sdstore_end();
        hint_set(c);
    }
    sdstore_unlock();
    return ok;
}

int notes_store_free_slot(uint16_t busy)
{
    sdstore_lock();
    uint16_t used = busy | nvs_mask();
    if (sdstore_begin()) {
        used |= card_mask();
        sdstore_end();
    } else {
        used |= hint_get();            // khong co the: tranh slot dang nam tren the
    }
    sdstore_unlock();
    for (int i = 0; i < NOTES_MAX; i++) {
        if (!(used & (1u << i))) {
            return i;
        }
    }
    return -1;
}

// Chuyen 1 slot noi bo. Trong khoa + sdstore_begin. Tra true neu ban noi bo da duoc xoa.
static bool migrate_one(int slot, char *a, char *b)
{
    if (!nvs_load(slot, a, NOTE_BYTES)) {
        return false;
    }
    uint16_t cm = card_mask();
    int target = slot;
    if (cm & (1u << slot)) {
        // Slot da co tren the (mat dien giua chep va xoa, hoac the khac): giong het -> chi xoa noi bo
        if (card_load(slot, b, NOTE_BYTES) && strcmp(a, b) == 0) {
            return nvs_erase(slot);
        }
        uint16_t used = cm | nvs_mask();
        target = -1;
        for (int i = 0; i < NOTES_MAX && target < 0; i++) {
            if (!(used & (1u << i))) {
                target = i;
            }
        }
        if (target < 0) {
            ESP_LOGW(TAG, "n%d: slot taken on card and no free slot, keeping it internal", slot);
            return false;
        }
        ESP_LOGW(TAG, "n%d: slot taken on card, moving to n%d", slot, target);
    }
    char p[96];
    card_path(target, p, sizeof(p));
    // sdstore_write doc lai va so sanh truoc khi doi ten; doc lai lan nua cho chac roi moi xoa NVS
    if (sdstore_write(p, a, strlen(a)) != ESP_OK || !card_load(target, b, NOTE_BYTES) || strcmp(a, b) != 0) {
        ESP_LOGW(TAG, "n%d: copy to card failed", slot);
        return false;
    }
    hint_set(card_mask());
    return nvs_erase(slot);
}

int notes_store_migrate(int *left, int *found)
{
    static char a[NOTE_BYTES], b[NOTE_BYTES];   // .bss PSRAM
    int moved = 0;
    sdstore_lock();
    uint16_t m = nvs_mask();
    sdstore_unlock();
    if (found) {
        *found = 0;
        for (int i = 0; i < NOTES_MAX; i++) {
            *found += (m >> i) & 1;
        }
    }
    for (int i = 0; i < NOTES_MAX; i++) {
        if (!(m & (1u << i))) {
            continue;
        }
        sdstore_lock();
        if (sdstore_begin()) {
            if (migrate_one(i, a, b)) {
                moved++;
            }
            sdstore_end();
        }
        sdstore_unlock();
    }
    sdstore_lock();
    int n = 0;
    m = nvs_mask();
    for (int i = 0; i < NOTES_MAX; i++) {
        n += (m >> i) & 1;
    }
    sdstore_unlock();
    if (left) {
        *left = n;
    }
    if (moved) {
        ESP_LOGI(TAG, "moved %d note(s) to the card", moved);
    }
    return moved;
}
