// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic thuan cho Wi-Fi Transfer (khong mang, khong file).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XFER_ROOT        "/sdcard"
#define XFER_PATH_MAX    256
#define XFER_NAME_MAX    127
#define XFER_MAX_FAILS   5
#define XFER_LOCK_MS     60000

// Ten 1 muc (file/thu muc): 1..127 byte, khong ky tu dieu khien, khong / \ : * ? " < > |,
// khong "." / "..", khong ket thuc bang dau cach hoac dau cham (FAT cat bo -> trung ten).
bool xfer_name_ok(const char *name);
// Duong dan tu trinh duyet (tuong doi goc the, "/" dau tuy chon, vd "/Music/a") -> "/sdcard/Music/a".
// Tu choi "..", ".", "\", ten khong hop le, qua dai. "" hoac "/" -> "/sdcard".
bool xfer_resolve(const char *rel, char *out, size_t n);
// "a.txt", k=1 -> "a (1).txt"; "noext" -> "noext (1)"; ".rc" -> ".rc (1)". false neu khong vua.
bool xfer_dup_name(const char *name, int k, char *out, size_t n);
// dir/name chua ton tai; neu ton tai thu " (1)".." (99)". exists() kiem tra duong dan day du.
bool xfer_unique_path(const char *dir, const char *name, bool (*exists)(const char *path),
                      char *out, size_t n);
// Giai ma %XX va '+' (= dau cach) tai cho. false neu %XX hong hoac giai ra byte 0.
bool xfer_url_decode(char *s);
// Thoat chuoi cho JSON ("\\", "\"", ky tu < 0x20). false neu khong vua (out van ket thuc 0).
bool xfer_json_escape(const char *in, char *out, size_t n);
// So sanh ma 6 so thoi gian khong doi.
bool xfer_code_eq(const char *given, const char *code);

// Khoa sau XFER_MAX_FAILS lan sai lien tiep trong XFER_LOCK_MS.
typedef struct {
    int fails;
    int64_t lock_until_ms;
} xfer_auth_t;
typedef enum { XFER_AUTH_OK, XFER_AUTH_BAD, XFER_AUTH_LOCKED } xfer_auth_res_t;
// Goi moi yeu cau API; `ok` = ma dung. Dang khoa -> LOCKED (ke ca ma dung).
xfer_auth_res_t xfer_auth_check(xfer_auth_t *a, int64_t now_ms, bool ok);

#ifdef __cplusplus
}
#endif
