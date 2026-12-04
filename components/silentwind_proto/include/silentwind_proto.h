/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The Silentwind hybrid controller's serial protocol, as its BM77 module
 * forwards it over the BLE transparent UART service. Plain C with no ESP-IDF
 * dependency, so the host test builds it with gcc.
 *
 * Frame (42 bytes, request and reply):
 *   EB 90 EB 90 | addr | cmd | 00 20 | 32 data bytes | sum16 BE
 *   sum16 = 16-bit sum of bytes 4..39. Requests use addr 0x00, replies come
 *   from addr 0x29.
 *
 * Only the live-data request (cmd 0x00, reply cmd 0x06) can be built here.
 * cmd 0x04 writes the controller's settings and must never be sent, so there
 * is no generic frame builder to send it with.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SW_FRAME_LEN 42

/* Live data, in SI units. */
typedef struct {
    float battery_v;
    float wind_v;
    float wind_a;
    float wind_w;
    float solar_v;
    float solar_a;
    float solar_w;
    float charge_w;     /* wind_w + solar_w */
    float charge_a;     /* charge_w / battery_v; valid only if charge_a_ok */
    bool charge_a_ok;   /* false when the battery voltage reads 0 */
    bool wind_braked;
} sw_live_t;

/* Writes the live-data request into out. */
void sw_proto_live_request(uint8_t out[SW_FRAME_LEN]);

/* True if frame is SW_FRAME_LEN bytes long and its checksum matches. */
bool sw_proto_checksum_ok(const uint8_t *frame, size_t len);

/* Decodes a live-data reply. False, and out untouched, for anything else:
 * wrong length, header or checksum, a sender other than addr 0x29, another
 * command's reply, or a data length other than 0x0020. */
bool sw_proto_decode_live(const uint8_t *frame, size_t len, sw_live_t *out);

/* Reassembles frames from notification chunks. A reply normally arrives in
 * one notification; this also copes with a split one and with stray bytes
 * before the header. */
typedef struct {
    uint8_t buf[SW_FRAME_LEN];
    size_t len;
} sw_rx_t;

void sw_rx_reset(sw_rx_t *rx);

/* Consumes chunk. Returns true and fills frame if a frame with header and
 * matching checksum was completed; if a chunk completes several, frame
 * holds the last. Its command is not checked: pass it to
 * sw_proto_decode_live(). */
bool sw_rx_feed(sw_rx_t *rx, const uint8_t *chunk, size_t len, uint8_t frame[SW_FRAME_LEN]);

#ifdef __cplusplus
}
#endif
