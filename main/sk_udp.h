/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Signal K deltas over UDP, one JSON delta per datagram, to a server's
 * "Signal K / UDP" data connection. No TLS, no token, no buffer: a classic
 * ESP32 without PSRAM cannot hold a TLS handshake next to WiFi and NimBLE.
 */
#pragma once

#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Reads silentwind.sk_host / sk_port and opens the socket.
 * ESP_ERR_INVALID_STATE when no host is set, ESP_ERR_NOT_FOUND when it does
 * not resolve. Safe to call again: it reopens. */
esp_err_t sk_udp_open(void);
void sk_udp_close(void);

/* Sends one delta. ESP_ERR_INVALID_STATE while closed. */
esp_err_t sk_udp_send(const char *json, size_t len);

#ifdef __cplusplus
}
#endif
