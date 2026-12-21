// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Tien ich file: liet ke / sap xep / thao tac tren /sdcard va /data.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { FS_DIR, FS_JAR, FS_AUDIO, FS_VIDEO, FS_IMAGE, FS_TEXT, FS_OTHER } fs_kind_t;

typedef struct {
    char name[128];
    bool is_dir;
    uint32_t size;   // luon 0 tu fs_list (khong stat tung muc); dung stat khi can
    fs_kind_t kind;
} fs_entry_t;

fs_kind_t fs_kind_of(const char *name, bool is_dir);
// Thu muc truoc, roi file; moi nhom theo ten khong phan biet hoa thuong.
void fs_sort(fs_entry_t *e, int n);
// So muc (<= max); mang cap phat PSRAM, nguoi goi free(). -1 neu khong mo duoc.
int fs_list(const char *dir, fs_entry_t **out, int max);
void fs_format_size(uint64_t bytes, char *buf, size_t n);
bool fs_name_valid(const char *name);
esp_err_t fs_mkdir(const char *path);
esp_err_t fs_rename(const char *from, const char *to);
// Thu muc chi xoa khi rong (ESP_ERR_INVALID_STATE neu khong rong).
esp_err_t fs_delete(const char *path);
void fs_join(char *buf, size_t n, const char *dir, const char *name);
// Cat phan cuoi; khong len tren goc /sdcard hay /data.
void fs_parent(char *path);

#ifdef __cplusplus
}
#endif
