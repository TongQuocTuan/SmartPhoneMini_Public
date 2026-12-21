// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "sys/fsutil.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "sys/sdcard.h"
#include "sys/storage.h"

static bool ext_in(const char *ext, const char *list)
{
    // list: cac duoi cach nhau bang dau cach.
    size_t el = strlen(ext);
    const char *p = list;
    while (*p) {
        const char *sp = strchr(p, ' ');
        size_t l = sp ? (size_t)(sp - p) : strlen(p);
        if (l == el && strncasecmp(p, ext, l) == 0) return true;
        if (!sp) break;
        p = sp + 1;
    }
    return false;
}

fs_kind_t fs_kind_of(const char *name, bool is_dir)
{
    if (is_dir) return FS_DIR;
    const char *dot = name ? strrchr(name, '.') : NULL;
    if (!dot || !dot[1]) return FS_OTHER;
    const char *ext = dot + 1;
    if (ext_in(ext, "jar")) return FS_JAR;
    if (ext_in(ext, "mp3 wav aac m4a flac")) return FS_AUDIO;
    if (ext_in(ext, "avi")) return FS_VIDEO;
    if (ext_in(ext, "png jpg jpeg bmp gif")) return FS_IMAGE;
    if (ext_in(ext, "txt md log json csv")) return FS_TEXT;
    return FS_OTHER;
}

static int entry_cmp(const void *a, const void *b)
{
    const fs_entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir) return x->is_dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

void fs_sort(fs_entry_t *e, int n)
{
    if (e && n > 1) qsort(e, (size_t)n, sizeof(fs_entry_t), entry_cmp);
}

int fs_list(const char *dir, fs_entry_t **out, int max)
{
    if (!dir || !out || max <= 0) return -1;
    DIR *d = opendir(dir);
    if (!d) return -1;
    fs_entry_t *arr = heap_caps_malloc(sizeof(fs_entry_t) * (size_t)max, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!arr) {
        closedir(d);
        return -1;
    }
    int n = 0;
    struct dirent *de;
    while (n < max && (de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (strlen(de->d_name) >= sizeof arr[0].name) continue;   // ten qua dai: bo qua (khong cat de tranh tro sai duong dan)
        fs_entry_t *e = &arr[n];
        memset(e, 0, sizeof *e);
        strncpy(e->name, de->d_name, sizeof e->name - 1);
        // d_type do VFS FAT/SPIFFS dien san; khong stat tung muc (O(n^2) tren FAT). size = 0 trong danh sach.
        if (de->d_type == DT_UNKNOWN) {
            char full[300];
            struct stat st;
            fs_join(full, sizeof full, dir, e->name);
            e->is_dir = (stat(full, &st) == 0) && S_ISDIR(st.st_mode);
        } else {
            e->is_dir = (de->d_type == DT_DIR);
        }
        e->kind = fs_kind_of(e->name, e->is_dir);
        n++;
    }
    closedir(d);
    fs_sort(arr, n);
    *out = arr;
    return n;
}

void fs_format_size(uint64_t bytes, char *buf, size_t n)
{
    if (!buf || !n) return;
    if (bytes < 1024) {
        snprintf(buf, n, "%u B", (unsigned)bytes);
        return;
    }
    static const char *units[] = {"KB", "MB", "GB", "TB"};
    double v = (double)bytes / 1024.0;
    int u = 0;
    while (v >= 1024.0 && u < 3) {
        v /= 1024.0;
        u++;
    }
    snprintf(buf, n, "%.1f %s", v, units[u]);
}

bool fs_name_valid(const char *name)
{
    if (!name || !*name || strlen(name) > 127) return false;
    if (strpbrk(name, "/\\:*?\"<>|")) return false;
    for (const char *p = name; *p; p++)
        if (*p != '.') return true;
    return false;
}

esp_err_t fs_mkdir(const char *path)
{
    if (!path) return ESP_ERR_INVALID_ARG;
    struct stat st;
    if (stat(path, &st) == 0) return ESP_ERR_INVALID_STATE;
    return mkdir(path, 0775) == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t fs_rename(const char *from, const char *to)
{
    if (!from || !to) return ESP_ERR_INVALID_ARG;
    struct stat st;
    if (stat(to, &st) == 0) return ESP_ERR_INVALID_STATE;
    return rename(from, to) == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t fs_delete(const char *path)
{
    if (!path) return ESP_ERR_INVALID_ARG;
    struct stat st;
    if (stat(path, &st) != 0) return ESP_ERR_NOT_FOUND;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) return ESP_FAIL;
        struct dirent *de;
        bool empty = true;
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) {
                empty = false;
                break;
            }
        }
        closedir(d);
        if (!empty) return ESP_ERR_INVALID_STATE;
        return rmdir(path) == 0 ? ESP_OK : ESP_FAIL;
    }
    return unlink(path) == 0 ? ESP_OK : ESP_FAIL;
}

void fs_join(char *buf, size_t n, const char *dir, const char *name)
{
    if (!buf || !n) return;
    size_t dl = dir ? strlen(dir) : 0;
    bool slash = dl > 0 && dir[dl - 1] == '/';
    snprintf(buf, n, "%s%s%s", dir ? dir : "", slash ? "" : "/", name ? name : "");
}

void fs_parent(char *path)
{
    if (!path) return;
    size_t l = strlen(path);
    while (l > 1 && path[l - 1] == '/') path[--l] = 0;
    if (!strcmp(path, SDCARD_ROOT) || !strcmp(path, STORAGE_ROOT)) return;
    char *s = strrchr(path, '/');
    if (!s || s == path) return;
    size_t keep = (size_t)(s - path);
    if (strncmp(path, SDCARD_ROOT, strlen(SDCARD_ROOT)) != 0 && strncmp(path, STORAGE_ROOT, strlen(STORAGE_ROOT)) != 0) return;
    if (keep < strlen(STORAGE_ROOT) && keep < strlen(SDCARD_ROOT)) return;
    *s = 0;
}
