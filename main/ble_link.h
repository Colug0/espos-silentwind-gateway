/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The BLE link to the controller's BM77 module on NimBLE: scan, connect,
 * find the transparent UART service and its two characteristics, subscribe
 * to notifications, write requests without response.
 *
 * Every NimBLE callback only starts the next non-blocking step or posts a
 * gw_event_t to the queue given to ble_link_init(); it never waits. Timing
 * (poll interval, timeouts, backoff) belongs to the gateway task.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_hs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GW_NOTIFY_MAX 128 /* the BM77 offers an MTU of 130: 127 bytes per notification */

typedef enum {
    GW_EV_SYNCED,       /* NimBLE host is up */
    GW_EV_FOUND,        /* scan matched: addr */
    GW_EV_SCAN_DONE,    /* scan ended without a match */
    GW_EV_CONNECT_FAIL, /* connection could not be opened */
    GW_EV_READY,        /* connected, characteristics found, notifications on */
    GW_EV_DISCONNECTED, /* an open connection ended: reason */
    GW_EV_NOTIFY,       /* bytes from the controller: data, len */
    GW_EV_NET_UP,       /* posted by the gateway's espOS event handlers */
    GW_EV_NET_DOWN,
    GW_EV_UPDATE_STARTED,
    GW_EV_UPDATE_FINISHED,
} gw_event_type_t;

typedef struct {
    gw_event_type_t type;
    int reason;
    ble_addr_t addr;
    uint16_t len;
    uint8_t data[GW_NOTIFY_MAX];
} gw_event_t;

/* Releases the Classic controller's memory, starts NimBLE and its host task.
 * GW_EV_SYNCED follows once the host is ready. */
esp_err_t ble_link_init(QueueHandle_t events);

/* Scans for duration_ms. Matches `want` if given, else the first device
 * advertising the name WIN-POWER. Posts GW_EV_FOUND or GW_EV_SCAN_DONE. */
esp_err_t ble_link_scan(const ble_addr_t *want, uint32_t duration_ms);
void ble_link_scan_stop(void);

/* Opens the link. Posts GW_EV_READY, or GW_EV_CONNECT_FAIL when no
 * connection came up; a failure after that ends the connection, which posts
 * GW_EV_DISCONNECTED. */
esp_err_t ble_link_connect(const ble_addr_t *addr);

/* Writes to the controller's RX characteristic, without response. */
esp_err_t ble_link_send(const uint8_t *data, size_t len);

/* Ends the connection (GW_EV_DISCONNECTED follows) or cancels a pending
 * connect (GW_EV_CONNECT_FAIL follows). */
void ble_link_disconnect(void);

/* "AA:BB:CC:DD:EE:FF" <-> addr. Parsing sets the public address type. */
bool ble_link_parse_addr(const char *s, ble_addr_t *out);
void ble_link_format_addr(const ble_addr_t *addr, char out[18]);

#ifdef __cplusplus
}
#endif
