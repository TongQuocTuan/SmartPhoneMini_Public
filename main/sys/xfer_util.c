// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "sys/xfer_util.h"

#include <stdio.h>
#include <string.h>

bool xfer_name_ok(const char *name)
{
    if (!name) return false;
    size_t l = strlen(name);
    if (l == 0 || l > XFER_NAME_MAX) return false;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return false;
    if (name[l - 1] == ' ' || name[l - 1] == '.') return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        if (*p < 0x20 || *p == 0x7F) return false;
        if (strchr("/\\:*?\"<>|", *p)) return false;
    }
    return true;
}

bool xfer_resolve(const char *rel, char *out, size_t n)
{
    if (!rel || !out || n < sizeof(XFER_ROOT)) return false;
    if (strchr(rel, '\\')) return false;
    size_t o = (size_t)snprintf(out, n, "%s", XFER_ROOT);
    const char *p = rel;
    char seg[XFER_NAME_MAX + 1];
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *e = strchr(p, '/');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l > XFER_NAME_MAX) return false;
        memcpy(seg, p, l);
        seg[l] = 0;
        if (!xfer_name_ok(seg)) return false;   // ".", "..", ky tu la
        if (o + 1 + l >= n || o + 1 + l >= XFER_PATH_MAX) return false;
        out[o++] = '/';
        memcpy(out + o, seg, l);
        o += l;
        out[o] = 0;
        p += l;
    }
    return true;
}

bool xfer_dup_name(const char *name, int k, char *out, size_t n)
{
    if (!name || !out || k < 1) return false;
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) dot = name + strlen(name);   // khong duoi hoac file an ".rc"
    int r = snprintf(out, n, "%.*s (%d)%s", (int)(dot - name), name, k, dot);
    return r > 0 && (size_t)r < n && (size_t)r <= XFER_NAME_MAX;
}

bool xfer_unique_path(const char *dir, const char *name, bool (*exists)(const char *path),
                      char *out, size_t n)
{
    char nm[XFER_NAME_MAX + 1];
    for (int k = 0; k < 100; k++) {
        if (k == 0) {
            if (snprintf(nm, sizeof(nm), "%s", name) >= (int)sizeof(nm)) return false;
        } else if (!xfer_dup_name(name, k, nm, sizeof(nm))) {
            return false;
        }
        if (snprintf(out, n, "%s/%s", dir, nm) >= (int)n) return false;
        if (!exists(out)) return true;
    }
    return false;
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool xfer_url_decode(char *s)
{
    if (!s) return false;
    char *w = s;
    for (const char *r = s; *r; r++) {
        if (*r == '%') {
            int a = hexv(r[1]);
            int b = a >= 0 ? hexv(r[2]) : -1;
            if (a < 0 || b < 0) return false;
            int v = a * 16 + b;
            if (v == 0) return false;
            *w++ = (char)v;
            r += 2;
        } else if (*r == '+') {
            *w++ = ' ';
        } else {
            *w++ = *r;
        }
    }
    *w = 0;
    return true;
}

bool xfer_json_escape(const char *in, char *out, size_t n)
{
    if (!out || n == 0) return false;
    size_t o = 0;
    out[0] = 0;
    for (const unsigned char *p = (const unsigned char *)in; p && *p; p++) {
        char tmp[8];
        size_t l;
        if (*p == '"' || *p == '\\') {
            tmp[0] = '\\';
            tmp[1] = (char)*p;
            l = 2;
        } else if (*p < 0x20) {
            l = (size_t)snprintf(tmp, sizeof(tmp), "\\u%04x", *p);
        } else {
            tmp[0] = (char)*p;
            l = 1;
        }
        if (o + l >= n) {
            out[o] = 0;
            return false;
        }
        memcpy(out + o, tmp, l);
        o += l;
    }
    out[o] = 0;
    return true;
}

bool xfer_code_eq(const char *given, const char *code)
{
    if (!given || !code) return false;
    size_t lg = strlen(given), lc = strlen(code);
    unsigned diff = (unsigned)(lg ^ lc);
    for (size_t i = 0; i < lc; i++) {
        diff |= (unsigned)(code[i] ^ (i < lg ? given[i] : 0));
    }
    return diff == 0 && lc > 0;
}

xfer_auth_res_t xfer_auth_check(xfer_auth_t *a, int64_t now_ms, bool ok)
{
    if (a->lock_until_ms && now_ms < a->lock_until_ms) {
        return XFER_AUTH_LOCKED;
    }
    if (a->lock_until_ms) {          // het han khoa: dem lai tu dau
        a->lock_until_ms = 0;
        a->fails = 0;
    }
    if (ok) {
        a->fails = 0;
        return XFER_AUTH_OK;
    }
    if (++a->fails >= XFER_MAX_FAILS) {
        a->lock_until_ms = now_ms + XFER_LOCK_MS;
        if (a->lock_until_ms == 0) a->lock_until_ms = 1;
    }
    return XFER_AUTH_BAD;
}
