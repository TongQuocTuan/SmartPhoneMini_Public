// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Danh sach game J2ME da cai: the SD (PhoneData/j2me) + du phong /data. Xem j2me_reg.h.
#include "sys/j2me_reg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "cJSON.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "sys/sdstore.h"
#include "sys/storage.h"

static const char *TAG = "j2me_reg";

#define ICON_BYTES (J2ME_ICON_SZ * J2ME_ICON_SZ * 2)
#define ICON_MAX_PNG (64 * 1024)
#define REG_MAX_BYTES (32 * 1024)
#define MAX_SHADOW 4

typedef struct {
    lv_image_dsc_t dsc;
    uint16_t px[J2ME_ICON_SZ * J2ME_ICON_SZ];
} icon_t;

typedef struct {
    j2me_game_t g;     // phai la thanh vien dau
    icon_t *ic;
    bool tried;
} entry_t;

// Muc noi bo trung id voi muc tren the (mat dien giua 2 lan ghi danh sach): don dep khi chuyen.
typedef struct {
    uint32_t id;
    char jar[160];
} shadow_t;

static EXT_RAM_BSS_ATTR entry_t s_ent[J2ME_MAX_GAMES];
static EXT_RAM_BSS_ATTR entry_t s_new[J2ME_MAX_GAMES];
static EXT_RAM_BSS_ATTR shadow_t s_shadow[MAX_SHADOW];
static int s_nshadow;
static int s_n;
static void (*s_listener)(void);
static bool s_card_loaded;         // danh sach tren the da nap cho lan mount s_card_gen
static uint32_t s_card_gen;

// ---------------------------------------------------------------- duong dan

static const char *int_reg(void)
{
    return STORAGE_ROOT "/j2me_installed.json";
}

static const char *int_tmp(void)
{
    return STORAGE_ROOT "/j2me_installed.tmp";
}

static void card_reg(char *p, size_t n)
{
    snprintf(p, n, "%s/installed.json", sdstore_dir(SDS_J2ME));
}

static void ico_path(uint32_t id, bool card, char *out, size_t n)
{
    if (card) {
        snprintf(out, n, "%s/%08x.ico", sdstore_dir(SDS_J2ME), (unsigned)id);
    } else {
        snprintf(out, n, STORAGE_ROOT "/j2me_%08x.ico", (unsigned)id);
    }
}

static bool is_data_path(const char *p)
{
    return strncmp(p, STORAGE_ROOT "/", strlen(STORAGE_ROOT) + 1) == 0;
}

static bool file_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) {
        h ^= (uint8_t)*s;
        h *= 16777619u;
    }
    return h;
}

static bool card_ok(void)
{
    return s_card_loaded && s_card_gen == sdcard_mount_gen() && sdcard_present();
}

static icon_t *icon_alloc(void)
{
    icon_t *ic = heap_caps_calloc(1, sizeof(icon_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ic) {
        return NULL;
    }
    ic->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    ic->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    ic->dsc.header.w = J2ME_ICON_SZ;
    ic->dsc.header.h = J2ME_ICON_SZ;
    ic->dsc.header.stride = J2ME_ICON_SZ * 2;
    ic->dsc.data_size = ICON_BYTES;
    ic->dsc.data = (const uint8_t *)ic->px;
    return ic;
}

static int find_idx(uint32_t id)
{
    for (int i = 0; i < s_n; i++) {
        if (s_ent[i].g.id == id) {
            return i;
        }
    }
    return -1;
}

static void notify(void)
{
    if (s_listener) {
        s_listener();
    }
}

// ---------------------------------------------------------------- doc / ghi danh sach

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = NULL;
    if (sz > 0 && sz <= REG_MAX_BYTES) {
        buf = heap_caps_malloc((size_t)sz + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (buf) {
            size_t rd = fread(buf, 1, (size_t)sz, f);
            buf[rd] = '\0';
        }
    } else {
        ESP_LOGW(TAG, "%s: bad size", path);
    }
    fclose(f);
    return buf;
}

// Them cac muc cua file vao out[n..]; trung id voi muc da co -> bo (noi bo: ghi nhan shadow).
static int parse_into(const char *path, entry_t *out, int n, bool card)
{
    char *buf = read_text(path);
    if (!buf) {
        return n;
    }
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    cJSON *arr = root ? cJSON_GetObjectItem(root, "games") : NULL;
    if (!cJSON_IsArray(arr)) {
        ESP_LOGW(TAG, "%s corrupt, ignored", path);
        cJSON_Delete(root);
        return n;
    }
    cJSON *o;
    cJSON_ArrayForEach(o, arr) {
        cJSON *jid = cJSON_GetObjectItem(o, "id");
        cJSON *jn = cJSON_GetObjectItem(o, "name");
        cJSON *jp = cJSON_GetObjectItem(o, "jar");
        cJSON *ji = cJSON_GetObjectItem(o, "icon");
        if (!cJSON_IsNumber(jid) || !cJSON_IsString(jn) || !cJSON_IsString(jp)) {
            continue;
        }
        uint32_t id = (uint32_t)jid->valuedouble;
        bool dup = false;
        for (int i = 0; i < n && !dup; i++) {
            dup = out[i].g.id == id;
        }
        if (dup) {
            if (!card && s_nshadow < MAX_SHADOW) {
                s_shadow[s_nshadow].id = id;
                snprintf(s_shadow[s_nshadow].jar, sizeof(s_shadow[0].jar), "%s", jp->valuestring);
                s_nshadow++;
            }
            continue;
        }
        if (n >= J2ME_MAX_GAMES) {
            break;
        }
        entry_t *e = &out[n++];
        memset(e, 0, sizeof(*e));
        e->g.id = id;
        snprintf(e->g.name, sizeof(e->g.name), "%s", jn->valuestring);
        snprintf(e->g.jar_path, sizeof(e->g.jar_path), "%s", jp->valuestring);
        e->g.has_icon = cJSON_IsTrue(ji);
        e->g.on_card = card;
    }
    cJSON_Delete(root);
    return n;
}

static char *build_json(bool card, int *count)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(root, "games");
    *count = 0;
    for (int i = 0; i < s_n; i++) {
        if (s_ent[i].g.on_card != card) {
            continue;
        }
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", (double)s_ent[i].g.id);
        cJSON_AddStringToObject(o, "name", s_ent[i].g.name);
        cJSON_AddStringToObject(o, "jar", s_ent[i].g.jar_path);
        cJSON_AddBoolToObject(o, "icon", s_ent[i].g.has_icon);
        cJSON_AddItemToArray(arr, o);
        (*count)++;
    }
    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return txt;
}

// Ghi danh sach cua mot noi (chi cac muc on_card == card). Ghi tam roi doi ten.
static esp_err_t save_side(bool card)
{
    int count = 0;
    char *txt = build_json(card, &count);
    if (!txt) {
        return ESP_FAIL;
    }
    esp_err_t err = ESP_FAIL;
    size_t len = strlen(txt);
    if (card) {
        if (card_ok() && sdstore_begin()) {
            char p[96];
            card_reg(p, sizeof(p));
            err = sdstore_write(p, txt, len);
            sdstore_end();
        }
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "cannot write card registry");
        }
    } else if (count == 0) {
        remove(int_reg());             // khong con muc noi bo: bo file
        err = file_exists(int_reg()) ? ESP_FAIL : ESP_OK;
    } else {
        FILE *f = fopen(int_tmp(), "wb");
        if (f) {
            bool wr = fwrite(txt, 1, len, f) == len;
            bool cl = fclose(f) == 0;
            if (wr && cl) {
                remove(int_reg());
                if (rename(int_tmp(), int_reg()) == 0) {
                    err = ESP_OK;
                }
            }
        }
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "cannot write %s", int_reg());
            remove(int_tmp());
        }
    }
    free(txt);
    return err;
}

// Thay danh sach bang s_new[0..n): giu icon cua id con lai, bao listener roi moi giai phong icon bi bo.
static void apply_new(int n)
{
    static EXT_RAM_BSS_ATTR icon_t *orphan[J2ME_MAX_GAMES];
    int no = 0;
    for (int i = 0; i < n; i++) {
        s_new[i].ic = NULL;
        s_new[i].tried = false;
        for (int k = 0; k < s_n; k++) {
            if (s_ent[k].g.id == s_new[i].g.id && s_ent[k].ic) {
                s_new[i].ic = s_ent[k].ic;
                s_new[i].tried = true;
                s_ent[k].ic = NULL;
                break;
            }
        }
    }
    for (int k = 0; k < s_n; k++) {
        if (s_ent[k].ic) {
            orphan[no++] = s_ent[k].ic;
        }
    }
    memset(s_ent, 0, sizeof(s_ent));
    memcpy(s_ent, s_new, sizeof(entry_t) * (size_t)n);
    s_n = n;
    notify();
    for (int i = 0; i < no; i++) {
        free(orphan[i]);
    }
}

void j2me_reg_load(void)
{
    int n = 0;
    bool loaded = false;
    uint32_t gen = 0;
    s_nshadow = 0;
    memset(s_new, 0, sizeof(s_new));
    if (sdstore_begin()) {
        gen = sdcard_mount_gen();
        char p[96];
        card_reg(p, sizeof(p));
        sdstore_recover(p);
        n = parse_into(p, s_new, 0, true);
        loaded = true;
        sdstore_end();
    }
    int nc = n;
    if (storage_ready()) {
        n = parse_into(int_reg(), s_new, n, false);
    }
    s_card_loaded = loaded;
    s_card_gen = gen;
    apply_new(n);
    ESP_LOGI(TAG, "loaded %d game(s): %d on card%s, %d internal", n, nc, loaded ? "" : " (no card)", n - nc);
}

void j2me_reg_card_sync(void)
{
    if (!sdcard_present() || !lvgl_port_lock(0)) {
        return;
    }
    if (!card_ok()) {
        j2me_reg_load();
    }
    lvgl_port_unlock();
}

int j2me_reg_count(void)
{
    return s_n;
}

const j2me_game_t *j2me_reg_get(int i)
{
    return (i >= 0 && i < s_n) ? &s_ent[i].g : NULL;
}

const j2me_game_t *j2me_reg_find_path(const char *jar_path)
{
    for (int i = 0; i < s_n; i++) {
        if (strcmp(s_ent[i].g.jar_path, jar_path) == 0) {
            return &s_ent[i].g;
        }
    }
    return NULL;
}

const j2me_game_t *j2me_reg_find_id(uint32_t id)
{
    int i = find_idx(id);
    return i >= 0 ? &s_ent[i].g : NULL;
}

void j2me_reg_set_listener(void (*cb)(void))
{
    s_listener = cb;
}

// ---------------------------------------------------------------- cai / go

// Giai icon PNG cua jar -> RGB565 (PSRAM, nguoi goi free); NULL neu khong co
static uint16_t *make_icon_px(const char *jar_path, const jar_info_t *info)
{
    if (!info->icon_path[0]) {
        return NULL;
    }
    uint8_t *png = NULL;
    size_t plen = 0;
    if (jar_extract(jar_path, info->icon_path, &png, &plen, ICON_MAX_PNG) != ESP_OK || !png) {
        return NULL;
    }
    uint16_t *px = heap_caps_malloc(ICON_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bool ok = false;
    if (px) {
        // lodepng dung lv_draw_buf: giu khoa LVGL (de quy neu da giu)
        if (lvgl_port_lock(0)) {
            ok = jar_icon_rgb565(png, plen, px, J2ME_ICON_SZ) == ESP_OK;
            lvgl_port_unlock();
        }
    }
    free(png);
    if (!ok) {
        free(px);
        px = NULL;
    }
    return px;
}

static bool write_icon(uint32_t id, bool card, const uint16_t *px)
{
    char p[96];
    ico_path(id, card, p, sizeof(p));
    if (card) {
        if (!sdstore_begin()) {
            return false;
        }
        bool ok = sdstore_write(p, px, ICON_BYTES) == ESP_OK;
        sdstore_end();
        return ok;
    }
    FILE *f = fopen(p, "wb");
    bool ok = f && fwrite(px, 1, ICON_BYTES, f) == ICON_BYTES;
    if (f && fclose(f) != 0) {
        ok = false;
    }
    if (!ok) {
        remove(p);
    }
    return ok;
}

static void remove_icon(uint32_t id, bool card)
{
    char p[96];
    ico_path(id, card, p, sizeof(p));
    if (card) {
        if (sdstore_begin()) {
            sdstore_remove(p);
            sdstore_end();
        }
    } else {
        remove(p);
    }
}

esp_err_t j2me_reg_install(const char *jar_path, const jar_info_t *info)
{
    if (!jar_path || !info || strlen(jar_path) >= sizeof(((j2me_game_t *)0)->jar_path)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (j2me_reg_find_path(jar_path)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_n >= J2ME_MAX_GAMES) {
        return ESP_ERR_NO_MEM;
    }
    uint32_t id = fnv1a(jar_path);
    uint16_t *px = make_icon_px(jar_path, info);
    entry_t *e = &s_ent[s_n];
    esp_err_t err = ESP_FAIL;
    // The truoc; ghi the loi -> noi bo
    for (int side = card_ok() ? 1 : 0; side >= 0; side--) {
        bool card = side == 1;
        memset(e, 0, sizeof(*e));
        e->g.id = id;
        snprintf(e->g.name, sizeof(e->g.name), "%s", info->name[0] ? info->name : "Game");
        snprintf(e->g.jar_path, sizeof(e->g.jar_path), "%s", jar_path);
        e->g.on_card = card;
        e->g.has_icon = px && write_icon(id, card, px);
        s_n++;
        err = save_side(card);
        if (err == ESP_OK) {
            break;
        }
        s_n--;
        if (e->g.has_icon) {
            remove_icon(id, card);
        }
    }
    free(px);
    if (err != ESP_OK) {
        memset(e, 0, sizeof(*e));
        return err;
    }
    ESP_LOGI(TAG, "installed %s (%s)", e->g.name, e->g.on_card ? "card" : "internal");
    bool pending = !e->g.on_card || is_data_path(jar_path);
    notify();
    if (pending) {
        sdstore_request();             // chuyen jar /data / muc noi bo len the (nen)
    }
    return ESP_OK;
}

esp_err_t j2me_reg_uninstall(uint32_t id)
{
    int i = find_idx(id);
    if (i < 0) {
        return ESP_ERR_NOT_FOUND;
    }
    entry_t saved = s_ent[i];
    for (int k = i; k < s_n - 1; k++) {
        s_ent[k] = s_ent[k + 1];
    }
    s_n--;
    memset(&s_ent[s_n], 0, sizeof(entry_t));
    esp_err_t err = save_side(saved.g.on_card);
    if (err != ESP_OK) {      // hoan lai muc da go
        for (int k = s_n; k > i; k--) {
            s_ent[k] = s_ent[k - 1];
        }
        s_ent[i] = saved;
        s_n++;
        return err;
    }
    icon_t *old_icon = saved.ic;
    if (saved.g.has_icon) {
        remove_icon(id, saved.g.on_card);
    }
    notify();          // home dung lai (bo image object dang tro vao icon cu)
    free(old_icon);    // chi giai phong sau khi UI khong con dung
    return ESP_OK;
}

const lv_image_dsc_t *j2me_reg_icon(uint32_t id)
{
    int i = find_idx(id);
    if (i < 0 || !s_ent[i].g.has_icon) {
        return NULL;
    }
    entry_t *e = &s_ent[i];
    if (e->ic) {
        return &e->ic->dsc;
    }
    if (e->tried) {
        return NULL;
    }
    e->tried = true;
    icon_t *ic = icon_alloc();
    if (!ic) {
        return NULL;
    }
    char p[96];
    bool card = e->g.on_card;
    ico_path(id, card, p, sizeof(p));
    bool ok = false;
    if (!card || sdstore_begin()) {
        FILE *f = fopen(p, "rb");
        ok = f && fread(ic->px, 1, ICON_BYTES, f) == ICON_BYTES;
        if (f) {
            fclose(f);
        }
        if (card) {
            sdstore_end();
        }
    }
    if (!ok) {
        free(ic);
        return NULL;
    }
    e->ic = ic;
    return &ic->dsc;
}

// ---------------------------------------------------------------- chuyen len the (task sdstore)

typedef struct {
    uint32_t id;
    char jar[160];
    bool card;
    bool has_icon;
} cand_t;

// Muc con o noi bo: danh sach noi bo, hoac jar con nam o /data. Trong khoa LVGL.
static bool pending(const entry_t *e)
{
    return !e->g.on_card || (is_data_path(e->g.jar_path) && file_exists(e->g.jar_path));
}

// Ten jar tren the: PhoneData/j2me/<ten goc>; trung voi game khac / qua dai -> <id8>.jar. Trong khoa LVGL.
static void pick_dest(const cand_t *c, char *out, size_t n)
{
    const char *base = strrchr(c->jar, '/');
    base = base ? base + 1 : c->jar;
    size_t bl = strlen(base);
    int w = snprintf(out, n, "%s/%s", sdstore_dir(SDS_J2ME), base);
    bool clash = w < 0 || (size_t)w >= n || bl < 5 || strcasecmp(base + bl - 4, ".jar") != 0;
    for (int i = 0; i < s_n && !clash; i++) {
        clash = s_ent[i].g.id != c->id && strcasecmp(s_ent[i].g.jar_path, out) == 0;
    }
    if (clash) {
        snprintf(out, n, "%s/%08x.jar", sdstore_dir(SDS_J2ME), (unsigned)c->id);
    }
}

static void cleanup_shadows(void)
{
    if (s_nshadow == 0 || !lvgl_port_lock(0)) {
        return;
    }
    // Danh sach noi bo viet lai tu bo nho (khong con muc trung)
    bool ok = card_ok() && save_side(false) == ESP_OK;
    shadow_t sh[MAX_SHADOW];
    int ns = ok ? s_nshadow : 0;
    memcpy(sh, s_shadow, sizeof(sh));
    char card_jar[MAX_SHADOW][160];
    for (int i = 0; i < ns; i++) {
        const j2me_game_t *g = j2me_reg_find_id(sh[i].id);
        snprintf(card_jar[i], sizeof(card_jar[i]), "%s", g && g->on_card ? g->jar_path : "");
    }
    if (ok) {
        s_nshadow = 0;
    }
    lvgl_port_unlock();
    for (int i = 0; i < ns; i++) {
        if (!card_jar[i][0]) {
            continue;
        }
        char ip[96], cp[96];
        ico_path(sh[i].id, false, ip, sizeof(ip));
        ico_path(sh[i].id, true, cp, sizeof(cp));
        if (!sdstore_begin()) {
            break;
        }
        if (file_exists(ip) && sdstore_same(ip, cp)) {
            remove(ip);
        }
        // Jar cu o /data: chi xoa khi ban tren the giong het
        if (is_data_path(sh[i].jar) && strcmp(sh[i].jar, card_jar[i]) != 0 && sdstore_same(sh[i].jar, card_jar[i])) {
            remove(sh[i].jar);
        }
        sdstore_end();
        ESP_LOGI(TAG, "cleaned leftover internal copy of %08x", (unsigned)sh[i].id);
    }
}

int j2me_reg_migrate(int *left, int *found)
{
    static EXT_RAM_BSS_ATTR cand_t cand[J2ME_MAX_GAMES];
    int nc = 0, moved = 0;
    if (!lvgl_port_lock(0)) {
        return 0;
    }
    bool card = card_ok();
    for (int i = 0; i < s_n && card; i++) {
        if (pending(&s_ent[i])) {
            cand[nc].id = s_ent[i].g.id;
            snprintf(cand[nc].jar, sizeof(cand[nc].jar), "%s", s_ent[i].g.jar_path);
            cand[nc].card = s_ent[i].g.on_card;
            cand[nc].has_icon = s_ent[i].g.has_icon;
            nc++;
        }
    }
    lvgl_port_unlock();
    if (found) {
        *found = nc;
    }

    for (int k = 0; k < nc; k++) {
        cand_t *c = &cand[k];
        char dst[160] = "", ip[96], cp[96];
        bool jar_done = false, ico_done = false;
        ico_path(c->id, false, ip, sizeof(ip));
        ico_path(c->id, true, cp, sizeof(cp));
        bool need_jar = is_data_path(c->jar) && file_exists(c->jar);
        if (need_jar) {
            if (!lvgl_port_lock(0)) {
                break;
            }
            pick_dest(c, dst, sizeof(dst));
            lvgl_port_unlock();
        }
        // 1) Chep (khong giu khoa LVGL): jar va icon, moi file so sanh tung byte truoc khi doi ten
        if (!sdstore_begin()) {
            break;
        }
        bool ok = true;
        if (need_jar) {
            ok = jar_done = sdstore_copy(c->jar, dst) == ESP_OK;
        }
        if (ok && !c->card && c->has_icon && file_exists(ip)) {
            ok = ico_done = sdstore_copy(ip, cp) == ESP_OK;
        }
        sdstore_end();
        if (!ok) {
            ESP_LOGW(TAG, "%08x: copy to card failed, kept internal", (unsigned)c->id);
            if (sdstore_begin()) {
                if (jar_done) sdstore_remove(dst);
                if (ico_done) sdstore_remove(cp);
                sdstore_end();
            }
            continue;
        }
        // 2) Doi danh sach (khoa LVGL): ghi danh sach tren the truoc, roi moi bo khoi danh sach noi bo
        bool switched = false, int_ok = c->card;
        if (lvgl_port_lock(0)) {
            int i = find_idx(c->id);
            if (i >= 0 && card_ok() && strcmp(s_ent[i].g.jar_path, c->jar) == 0 && s_ent[i].g.on_card == c->card) {
                entry_t saved = s_ent[i];
                if (jar_done) {
                    snprintf(s_ent[i].g.jar_path, sizeof(s_ent[i].g.jar_path), "%s", dst);
                }
                if (!c->card) {
                    s_ent[i].g.has_icon = ico_done;
                    s_ent[i].g.on_card = true;
                }
                if (save_side(true) == ESP_OK) {
                    switched = true;
                    if (!c->card) {
                        int_ok = save_side(false) == ESP_OK;
                    }
                    notify();
                } else {
                    s_ent[i] = saved;
                }
            }
            lvgl_port_unlock();
        }
        if (!switched) {
            // Game vua bi go / doi trong luc chep, hoac ghi danh sach the loi: bo ban vua chep
            if (sdstore_begin()) {
                if (jar_done) sdstore_remove(dst);
                if (ico_done) sdstore_remove(cp);
                sdstore_end();
            }
            continue;
        }
        // 3) Ban tren the da kiem va da nam trong danh sach the -> xoa ban noi bo
        if (int_ok) {
            if (jar_done) {
                remove(c->jar);
            }
            if (!c->card && c->has_icon) {
                remove(ip);
            }
        }
        ESP_LOGI(TAG, "moved %08x to card%s", (unsigned)c->id, jar_done ? " (with jar)" : "");
        moved++;
    }
    if (card) {
        cleanup_shadows();
    }
    int n = 0;
    if (lvgl_port_lock(0)) {
        for (int i = 0; i < s_n; i++) {
            n += pending(&s_ent[i]) ? 1 : 0;
        }
        lvgl_port_unlock();
    }
    if (left) {
        *left = n;
    }
    return moved;
}
