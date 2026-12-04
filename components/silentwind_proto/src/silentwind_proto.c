/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
#include "silentwind_proto.h"

#include <string.h>

/* Checked against the vendor app's dashboard on a 12 V unit (2026-12-04). */
#define DATA_OFS 8
#define DATA_LEN 32
#define CMD_LIVE_DATA 0x00
#define REPLY_LIVE_DATA 0x06
#define ADDR_CONTROLLER 0x29
#define STATUS_WIND_BRAKE 0x40
#define VOLTS 2560.0f
#define AMPS 1280.0f
#define WATTS 12800.0f

static const uint8_t HEADER[4] = {0xEB, 0x90, 0xEB, 0x90};

static uint16_t sum16(const uint8_t *frame)
{
    uint32_t sum = 0;
    for (size_t i = 4; i < SW_FRAME_LEN - 2; i++) {
        sum += frame[i];
    }
    return (uint16_t)sum;
}

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

static uint32_t be24(const uint8_t *p)
{
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

void sw_proto_live_request(uint8_t out[SW_FRAME_LEN])
{
    memset(out, 0, SW_FRAME_LEN);
    memcpy(out, HEADER, sizeof HEADER);
    out[4] = 0x00; /* addr */
    out[5] = CMD_LIVE_DATA;
    out[6] = 0x00;
    out[7] = DATA_LEN;
    uint16_t sum = sum16(out);
    out[SW_FRAME_LEN - 2] = (uint8_t)(sum >> 8);
    out[SW_FRAME_LEN - 1] = (uint8_t)sum;
}

bool sw_proto_checksum_ok(const uint8_t *frame, size_t len)
{
    return frame && len == SW_FRAME_LEN && sum16(frame) == be16(frame + SW_FRAME_LEN - 2);
}

bool sw_proto_decode_live(const uint8_t *frame, size_t len, sw_live_t *out)
{
    if (!sw_proto_checksum_ok(frame, len) || memcmp(frame, HEADER, sizeof HEADER) != 0 ||
        frame[4] != ADDR_CONTROLLER || frame[5] != REPLY_LIVE_DATA || frame[6] != 0x00 ||
        frame[7] != DATA_LEN) {
        return false;
    }
    const uint8_t *d = frame + DATA_OFS;
    sw_live_t v = {0};
    v.wind_braked = (d[0] & STATUS_WIND_BRAKE) != 0;
    v.battery_v = be16(d + 2) / VOLTS;
    v.wind_v = be16(d + 4) / VOLTS;
    v.solar_v = be16(d + 6) / VOLTS;
    v.wind_w = be24(d + 8) / WATTS;
    v.solar_w = be24(d + 11) / WATTS;
    v.wind_a = be16(d + 14) / AMPS;
    v.solar_a = be16(d + 16) / AMPS;
    /* Not transmitted: the app shows the same quotient. */
    v.charge_w = v.wind_w + v.solar_w;
    v.charge_a_ok = v.battery_v > 0.0f;
    v.charge_a = v.charge_a_ok ? v.charge_w / v.battery_v : 0.0f;
    *out = v;
    return true;
}

void sw_rx_reset(sw_rx_t *rx)
{
    rx->len = 0;
}

/* True if buf[0..len) can be the start of a frame: its first bytes match as
 * much of the header as there is. */
static bool header_prefix(const uint8_t *buf, size_t len)
{
    size_t n = len < sizeof HEADER ? len : sizeof HEADER;
    return memcmp(buf, HEADER, n) == 0;
}

/* Drops the first byte and then every byte up to the next possible start. */
static void resync(sw_rx_t *rx)
{
    size_t k = 1;
    while (k < rx->len && !header_prefix(rx->buf + k, rx->len - k)) {
        k++;
    }
    memmove(rx->buf, rx->buf + k, rx->len - k);
    rx->len -= k;
}

bool sw_rx_feed(sw_rx_t *rx, const uint8_t *chunk, size_t len, uint8_t frame[SW_FRAME_LEN])
{
    bool got = false;
    for (size_t i = 0; i < len; i++) {
        rx->buf[rx->len++] = chunk[i];
        if (!header_prefix(rx->buf, rx->len)) {
            resync(rx);
            continue;
        }
        /* The header repeats itself (EB 90 EB 90), so stray bytes can fake
         * one two bytes early. Only a matching checksum makes a frame. */
        while (rx->len == SW_FRAME_LEN) {
            if (sw_proto_checksum_ok(rx->buf, rx->len)) {
                memcpy(frame, rx->buf, SW_FRAME_LEN);
                rx->len = 0;
                got = true;
            } else {
                resync(rx);
            }
        }
    }
    return got;
}
