// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Mang cho game Java (J2ME): HttpConnection qua esp_http_client, SocketConnection qua lwIP TCP.
// Cac ham khop hook nj_port (http_request, socket_*) cua nano_j2me; gan trong sys/j2me_vm.c.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "nj2me/nj_port.h"

nj_status j2me_net_http(void *ud, const char *url, const char *method, const char *headers,
                        const nj_u1 *body, nj_u4 body_len, int *status, char *rheaders, nj_size rheaders_cap,
                        nj_u1 **out_body, nj_u4 *out_len, void *(*alloc)(void *aud, nj_u4 n), void *aud);
void *j2me_net_connect(void *ud, const char *url, nj_u4 timeout_ms, nj_socket_info *info, char *err, nj_size err_cap);
int j2me_net_read(void *ud, void *handle, nj_u1 *buf, int len, nj_u4 timeout_ms);
int j2me_net_write(void *ud, void *handle, const nj_u1 *buf, int len);
void j2me_net_close(void *ud, void *handle);
int j2me_net_available(void *ud, void *handle);
void j2me_net_close_all(void);   // khi game ket thuc: dong socket con mo
// Sau khi VM da huy: dong socket con mo, dung task gui "j2me_tx" va xoa mutex (lan choi sau tao lai).
void j2me_net_stop(void);
// true: moi cho mang (connect/read/write/HTTP) tra loi ngay trong ~0.1 s (j2me_vm_stop, bat ky task);
// false: cho phep lai (j2me_vm_start). Ket noi moi bi tu choi khi dang true.
void j2me_net_abort(bool on);
int j2me_net_http_live(void);    // task HTTP dang song (ke ca task bi bo lai)

// Tach "socket://host:port" (hoac "host:port"); true neu hop le.
bool j2me_net_parse_socket_url(const char *url, char *host, size_t host_cap, int *port);
