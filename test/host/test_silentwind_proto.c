/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Host test for components/silentwind_proto with real replies from a 12 V
 * Silentwind hybrid controller, captured on 2026-12-04. The SPP frames come
 * from an Android HCI snoop log of the vendor app; the values its dashboard
 * showed at the same moment are noted per frame. The BLE frame is the reply
 * to the same request sent with nRF Connect.
 *
 *   test/host/run.sh
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "silentwind_delta.h"
#include "silentwind_proto.h"

static int s_failed;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                 \
            s_failed++;                                                                            \
        }                                                                                          \
    } while (0)

#define NEAR(actual, expected, tol)                                                                \
    do {                                                                                           \
        double a_ = (actual), e_ = (expected);                                                     \
        if (!(fabs(a_ - e_) <= (tol))) { /* also fails on NaN */                                   \
            printf("FAIL %s:%d: %s = %.3f, expected %.3f\n", __FILE__, __LINE__, #actual, a_, e_); \
            s_failed++;                                                                            \
        }                                                                                          \
    } while (0)

/* App: battery 13.3 V 5.1 A 68.2 W, wind 6.1 V 1.9 A 11.7 W normal,
 * solar 12.3 V 4.5 A 56.5 W */
static const char NORMAL[] =
    "eb90eb9029060020000085003cf07b10024a860b06bf09a016f000000000ff00000000000000000006db";
/* App: battery 13.3 V 4.4 A 58.4 W, wind 0.0 V 0.0 A 0.0 W "Brake",
 * solar 12.8 V 4.5 A 58.4 W */
static const char BRAKED[] =
    "eb90eb9029060020400084e0000080000000000b6800000016d000000000ff00000000000000000004cb";
/* Reply over BLE (transparent UART), no app reading at that moment */
static const char BLE[] =
    "eb90eb90290600200000852044107b2c037d520a7daa0d2015d000000000ff0000000000000000000603";
/* Settings reply (cmd 0x07) to the app's read-settings request */
static const char SETTINGS[] =
    "eb90eb902907002090308ea56c788f0f0a9f0f05dcff1e01001802040500a0ff000a03ff296bff180af5";

static void hex(const char *s, uint8_t out[SW_FRAME_LEN])
{
    if (strlen(s) != 2 * SW_FRAME_LEN) {
        printf("bad fixture length %zu\n", strlen(s));
        exit(2);
    }
    for (size_t i = 0; i < SW_FRAME_LEN; i++) {
        unsigned v;
        sscanf(s + 2 * i, "%2x", &v);
        out[i] = (uint8_t)v;
    }
}

/* Sets byte i to v and fixes the checksum, so only that byte is wrong. */
static void patch(uint8_t f[SW_FRAME_LEN], size_t i, uint8_t v)
{
    f[i] = v;
    unsigned sum = 0;
    for (size_t k = 4; k < SW_FRAME_LEN - 2; k++) {
        sum += f[k];
    }
    f[SW_FRAME_LEN - 2] = (uint8_t)(sum >> 8);
    f[SW_FRAME_LEN - 1] = (uint8_t)sum;
}

static void test_request(void)
{
    uint8_t req[SW_FRAME_LEN];
    uint8_t want[SW_FRAME_LEN] = {0xEB, 0x90, 0xEB, 0x90, 0x00, 0x00, 0x00, 0x20};
    want[SW_FRAME_LEN - 2] = 0x00;
    want[SW_FRAME_LEN - 1] = 0x20;
    sw_proto_live_request(req);
    CHECK(memcmp(req, want, SW_FRAME_LEN) == 0);
    CHECK(sw_proto_checksum_ok(req, sizeof req));
}

static void test_checksum(void)
{
    const char *fixtures[] = {NORMAL, BRAKED, BLE, SETTINGS};
    uint8_t f[SW_FRAME_LEN];
    for (size_t i = 0; i < 4; i++) {
        hex(fixtures[i], f);
        CHECK(sw_proto_checksum_ok(f, sizeof f));
    }
    hex(NORMAL, f);
    CHECK(!sw_proto_checksum_ok(f, SW_FRAME_LEN - 1));
    CHECK(!sw_proto_checksum_ok(NULL, SW_FRAME_LEN));
    f[12] ^= 0x01;
    CHECK(!sw_proto_checksum_ok(f, sizeof f));
}

static void test_only_live_data_decodes(void)
{
    uint8_t f[SW_FRAME_LEN];
    sw_live_t v;
    hex(SETTINGS, f);
    CHECK(!sw_proto_decode_live(f, sizeof f, &v));
    sw_proto_live_request(f);
    CHECK(!sw_proto_decode_live(f, sizeof f, &v));
    hex(NORMAL, f);
    f[0] = 0x00; /* broken header, checksum still fine (bytes 0-3 are not summed) */
    CHECK(!sw_proto_decode_live(f, sizeof f, &v));
    hex(NORMAL, f);
    patch(f, 4, 0x00); /* sender is not the controller */
    CHECK(sw_proto_checksum_ok(f, sizeof f));
    CHECK(!sw_proto_decode_live(f, sizeof f, &v));
    hex(NORMAL, f);
    patch(f, 7, 0x00); /* data length 0 */
    CHECK(!sw_proto_decode_live(f, sizeof f, &v));
    hex(NORMAL, f);
    patch(f, 6, 0x01); /* data length 0x0120 */
    CHECK(!sw_proto_decode_live(f, sizeof f, &v));
}

static void test_normal(void)
{
    uint8_t f[SW_FRAME_LEN];
    sw_live_t v;
    hex(NORMAL, f);
    CHECK(sw_proto_decode_live(f, sizeof f, &v));
    NEAR(v.battery_v, 13.3, 0.05);
    CHECK(v.charge_a_ok);
    NEAR(v.charge_a, 5.1, 0.05);
    NEAR(v.charge_w, 68.2, 0.05);
    NEAR(v.wind_v, 6.1, 0.05);
    NEAR(v.wind_a, 1.9, 0.05);
    NEAR(v.wind_w, 11.7, 0.05);
    CHECK(!v.wind_braked);
    NEAR(v.solar_v, 12.3, 0.05);
    NEAR(v.solar_a, 4.5, 0.1);
    NEAR(v.solar_w, 56.5, 0.1);
}

static void test_braked(void)
{
    uint8_t f[SW_FRAME_LEN];
    sw_live_t v;
    hex(BRAKED, f);
    CHECK(sw_proto_decode_live(f, sizeof f, &v));
    CHECK(v.wind_braked);
    CHECK(v.wind_v == 0.0f && v.wind_a == 0.0f && v.wind_w == 0.0f);
    NEAR(v.solar_v, 12.8, 0.05);
    NEAR(v.charge_a, 4.4, 0.05);
    NEAR(v.charge_w, 58.4, 0.05);
}

/* The controller multiplies 12-bit voltage and current values; the low
 * nibble of the 16-bit voltage fields is not part of the product. */
static void test_power_is_v_times_a(void)
{
    const char *fixtures[] = {NORMAL, BRAKED, BLE};
    uint8_t f[SW_FRAME_LEN];
    sw_live_t v;
    for (size_t i = 0; i < 3; i++) {
        hex(fixtures[i], f);
        CHECK(sw_proto_decode_live(f, sizeof f, &v));
        NEAR(v.wind_w, v.wind_v * v.wind_a, 0.05);
        NEAR(v.solar_w, v.solar_v * v.solar_a, 0.05);
    }
}

static void test_zero_battery_voltage(void)
{
    uint8_t f[SW_FRAME_LEN];
    sw_live_t v;
    hex(NORMAL, f);
    patch(f, 10, 0); /* battery voltage 0 */
    patch(f, 11, 0);
    CHECK(sw_proto_decode_live(f, sizeof f, &v));
    CHECK(!v.charge_a_ok);
    CHECK(v.charge_a == 0.0f);
}

static void test_reassembly(void)
{
    uint8_t whole[SW_FRAME_LEN], got[SW_FRAME_LEN];
    sw_rx_t rx;
    hex(BLE, whole);

    /* One notification. */
    sw_rx_reset(&rx);
    CHECK(sw_rx_feed(&rx, whole, sizeof whole, got));
    CHECK(memcmp(got, whole, SW_FRAME_LEN) == 0);

    /* Split at the default ATT payload of 20 bytes. */
    sw_rx_reset(&rx);
    CHECK(!sw_rx_feed(&rx, whole, 20, got));
    CHECK(!sw_rx_feed(&rx, whole + 20, 20, got));
    CHECK(sw_rx_feed(&rx, whole + 40, 2, got));
    CHECK(memcmp(got, whole, SW_FRAME_LEN) == 0);

    /* Stray bytes, including a false header start, before the frame. */
    uint8_t noisy[3 + SW_FRAME_LEN] = {0x12, 0xEB, 0x90};
    memcpy(noisy + 3, whole, SW_FRAME_LEN);
    sw_rx_reset(&rx);
    CHECK(sw_rx_feed(&rx, noisy, sizeof noisy, got));
    CHECK(memcmp(got, whole, SW_FRAME_LEN) == 0);

    /* A corrupted frame, then a good one, in one chunk: only the good one. */
    uint8_t two[2 * SW_FRAME_LEN];
    memcpy(two, whole, SW_FRAME_LEN);
    two[20] ^= 0x01;
    memcpy(two + SW_FRAME_LEN, whole, SW_FRAME_LEN);
    sw_rx_reset(&rx);
    memset(got, 0, sizeof got);
    CHECK(sw_rx_feed(&rx, two, sizeof two, got));
    CHECK(memcmp(got, whole, SW_FRAME_LEN) == 0);

    /* Too short: nothing yet. */
    sw_rx_reset(&rx);
    CHECK(!sw_rx_feed(&rx, whole, SW_FRAME_LEN - 1, got));
}

static sw_live_t sample(void)
{
    sw_live_t v = {.battery_v = 12.962f, .wind_v = 5.825f, .wind_a = 1.65f, .wind_w = 9.611f,
                   .solar_v = 11.921f, .solar_a = 1.062f, .solar_w = 12.664f, .charge_w = 22.275f,
                   .charge_a = 1.718f, .charge_a_ok = true, .wind_braked = false};
    return v;
}

static void test_delta_live(void)
{
    sw_live_t v = sample();
    char buf[1024];
    size_t n = sw_delta_live(buf, sizeof buf, "sw", &v);
    CHECK(n == strlen(buf));
    CHECK(strncmp(buf, "{\"updates\":[{\"values\":[{\"path\":", 31) == 0);
    CHECK(strcmp(buf + n - 4, "]}]}") == 0);
    CHECK(strstr(buf, "{\"path\":\"electrical.chargers.sw.voltage\",\"value\":12.962}") != NULL);
    CHECK(strstr(buf, "{\"path\":\"electrical.chargers.sw.current\",\"value\":1.718}") != NULL);
    CHECK(strstr(buf, "{\"path\":\"electrical.wind.sw.brake\",\"value\":false}") != NULL);
    CHECK(strstr(buf, "{\"path\":\"electrical.solar.sw.panelPower\",\"value\":12.664}") != NULL);
    CHECK(strstr(buf, ",,") == NULL && strstr(buf, "[,") == NULL);

    v.wind_braked = true;
    sw_delta_live(buf, sizeof buf, "sw", &v);
    CHECK(strstr(buf, "\"electrical.wind.sw.brake\",\"value\":true}") != NULL);
}

static void test_delta_leaves_out_bad_values(void)
{
    sw_live_t v = sample();
    v.charge_a_ok = false;
    v.wind_w = NAN;
    char buf[1024];
    CHECK(sw_delta_live(buf, sizeof buf, "sw", &v) > 0);
    CHECK(strstr(buf, "chargers.sw.current") == NULL);
    CHECK(strstr(buf, "wind.sw.power") == NULL);
    CHECK(strstr(buf, "nan") == NULL && strstr(buf, "NAN") == NULL);
    CHECK(strstr(buf, ",,") == NULL);
}

static void test_delta_too_small(void)
{
    sw_live_t v = sample();
    char buf[1024];
    size_t full = sw_delta_live(buf, sizeof buf, "sw", &v);
    CHECK(sw_delta_live(buf, full, "sw", &v) == 0); /* no room for the NUL */
    CHECK(buf[0] == '\0');
    CHECK(sw_delta_live(buf, full + 1, "sw", &v) == full);
    CHECK(sw_delta_live(buf, 0, "sw", &v) == 0);
}

static void test_delta_wind_meta(void)
{
    char buf[640];
    size_t n = sw_delta_wind_meta(buf, sizeof buf, "sw");
    CHECK(n > 0 && n == strlen(buf));
    CHECK(strncmp(buf, "{\"updates\":[{\"meta\":[", 21) == 0);
    CHECK(strstr(buf, "{\"path\":\"electrical.wind.sw.voltage\",\"value\":{\"units\":\"V\"") != NULL);
    CHECK(strstr(buf, "{\"path\":\"electrical.wind.sw.brake\",\"value\":{\"description\"") != NULL);
    CHECK(strcmp(buf + n - 4, "]}]}") == 0);
}

int main(void)
{
    test_request();
    test_checksum();
    test_only_live_data_decodes();
    test_normal();
    test_braked();
    test_power_is_v_times_a();
    test_zero_battery_voltage();
    test_reassembly();
    test_delta_live();
    test_delta_leaves_out_bad_values();
    test_delta_too_small();
    test_delta_wind_meta();
    if (s_failed) {
        printf("%d check(s) failed\n", s_failed);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
