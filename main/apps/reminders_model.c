// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/reminders_model.h"

#include <ctype.h>
#include <stdint.h>
#include <string.h>
#include "nvs.h"

#define NS   "rem"
#define KEY  "items"
#define REC  (1 + REM_TEXT)

static rem_item_t s_items[REM_MAX];
static int s_n;

void rem_load(void)
{
    s_n = 0;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    static uint8_t buf[1 + REM_MAX * REC];
    size_t len = sizeof(buf);
    if (nvs_get_blob(h, KEY, buf, &len) == ESP_OK && len >= 1) {
        int n = buf[0];
        if (n > REM_MAX || len < (size_t)(1 + n * REC)) {
            n = 0;
        }
        for (int i = 0; i < n; i++) {
            const uint8_t *r = buf + 1 + i * REC;
            s_items[i].done = r[0] != 0;
            memcpy(s_items[i].text, r + 1, REM_TEXT);
            s_items[i].text[REM_TEXT - 1] = '\0';
        }
        s_n = n;
    }
    nvs_close(h);
}

void rem_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    static uint8_t buf[1 + REM_MAX * REC];
    buf[0] = (uint8_t)s_n;
    for (int i = 0; i < s_n; i++) {
        uint8_t *r = buf + 1 + i * REC;
        r[0] = s_items[i].done;
        memcpy(r + 1, s_items[i].text, REM_TEXT);
    }
    nvs_set_blob(h, KEY, buf, 1 + s_n * REC);
    nvs_commit(h);
    nvs_close(h);
}

int rem_count(void)
{
    return s_n;
}

rem_item_t *rem_get(int i)
{
    return (i >= 0 && i < s_n) ? &s_items[i] : NULL;
}

bool rem_add(const char *text)
{
    if (!text || s_n >= REM_MAX) {
        return false;
    }
    while (*text && isspace((unsigned char)*text)) {
        text++;
    }
    if (!*text) {
        return false;
    }
    rem_item_t *it = &s_items[s_n];
    memset(it, 0, sizeof(*it));
    strncpy(it->text, text, REM_TEXT - 1);
    size_t l = strlen(it->text);
    while (l > 0 && isspace((unsigned char)it->text[l - 1])) {
        it->text[--l] = '\0';
    }
    s_n++;
    rem_save();
    return true;
}

void rem_toggle(int i)
{
    if (i >= 0 && i < s_n) {
        s_items[i].done = !s_items[i].done;
        rem_save();
    }
}

int rem_clear_done(void)
{
    int w = 0;
    for (int r = 0; r < s_n; r++) {
        if (!s_items[r].done) {
            if (w != r) {
                s_items[w] = s_items[r];
            }
            w++;
        }
    }
    int removed = s_n - w;
    s_n = w;
    if (removed) {
        rem_save();
    }
    return removed;
}
