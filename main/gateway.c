/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The gateway task. One loop owns all timing: when to scan, when to retry
 * (backoff 2 s doubling to 60 s), when to poll, when a silent controller
 * counts as gone. BLE callbacks and espOS events reach it only as queued
 * gw_event_t.
 *
 * Values go out with ESPOS_SK_PUB_LIVE: sent while the stream is up, dropped
 * while it is not. When the controller stops answering nothing is sent, so
 * the server sees the values age instead of a stale reading that looks fresh.
 */
#include "gateway.h"

#include <stdio.h>
#include <string.h>

#include "ble_link.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "espos_config.h"
#include "espos_event.h"
#include "espos_net.h"
#include "espos_sk.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "silentwind_proto.h"

static const char *TAG = "gateway";

#define NS "silentwind"
#define SCAN_MS 10000
#define CONNECT_GUARD_MS 30000 /* connect + discovery must finish within this */
#define BACKOFF_MIN_MS 2000
#define BACKOFF_MAX_MS 60000
#define SILENCE_MIN_MS 10000 /* no reply for this long (or 5 polls): reconnect */
#define TICK_MS 100
#define BUDGET_LOG_MS 60000
#define QUEUE_DEPTH 16
#define TASK_STACK 4096

typedef enum { ST_IDLE, ST_SCANNING, ST_CONNECTING, ST_READY, ST_CLOSING } state_t;

static QueueHandle_t s_queue;

static struct {
    state_t state;
    bool synced, net_up, updating;
    int64_t next_attempt_ms, backoff_ms;
    int64_t phase_started_ms; /* when SCANNING/CONNECTING/CLOSING began */
    int64_t next_poll_ms, last_reply_ms;
    int32_t poll_ms;
    bool mac_configured;
    ble_addr_t found;
    sw_rx_t rx;
    char id[33];
    uint32_t replies, bad_frames;
} g;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* ------------------------------------------------------------ Signal K */

static void path(char *out, size_t size, const char *group, const char *leaf)
{
    snprintf(out, size, "electrical.%s.%s.%s", group, g.id, leaf);
}

static void pub_number(const char *group, const char *leaf, double v)
{
    static const espos_sk_pub_opts_t live = {.flags = ESPOS_SK_PUB_LIVE};
    char p[96];
    path(p, sizeof p, group, leaf);
    espos_sk_publish_number_opts(NULL, p, v, &live);
}

static void publish(const sw_live_t *v)
{
    static const espos_sk_pub_opts_t live = {.flags = ESPOS_SK_PUB_LIVE};
    pub_number("chargers", "voltage", v->battery_v);
    pub_number("chargers", "power", v->charge_w);
    if (v->charge_a_ok) {
        pub_number("chargers", "current", v->charge_a);
    }
    pub_number("wind", "voltage", v->wind_v);
    pub_number("wind", "current", v->wind_a);
    pub_number("wind", "power", v->wind_w);
    char p[96];
    path(p, sizeof p, "wind", "brake");
    espos_sk_publish_json_opts(NULL, p, v->wind_braked ? "true" : "false", &live);
    pub_number("solar", "panelVoltage", v->solar_v);
    pub_number("solar", "panelCurrent", v->solar_a);
    pub_number("solar", "panelPower", v->solar_w);
}

/* electrical.wind is not in the Signal K specification, so the server knows
 * no units for it. */
static void declare_wind_meta(void)
{
    static const struct {
        const char *leaf, *meta;
    } m[] = {
        {"voltage", "{\"units\":\"V\",\"description\":\"Wind turbine voltage\"}"},
        {"current", "{\"units\":\"A\",\"description\":\"Wind turbine current\"}"},
        {"power", "{\"units\":\"W\",\"description\":\"Wind turbine power\"}"},
        {"brake", "{\"description\":\"Wind turbine braked\"}"},
    };
    char p[96];
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
        path(p, sizeof p, "wind", m[i].leaf);
        esp_err_t err = espos_sk_declare_meta(p, m[i].meta, (uint32_t)g.poll_ms);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "meta for %s not declared: %s", p, esp_err_to_name(err));
        }
    }
}

/* ------------------------------------------------------- state changes */

static void retry_later(const char *why)
{
    ESP_LOGW(TAG, "%s; next attempt in %lld s", why, (long long)(g.backoff_ms / 1000));
    g.state = ST_IDLE;
    g.next_attempt_ms = now_ms() + g.backoff_ms;
    g.backoff_ms = g.backoff_ms * 2 > BACKOFF_MAX_MS ? BACKOFF_MAX_MS : g.backoff_ms * 2;
}

static void close_link(const char *why)
{
    ESP_LOGW(TAG, "%s; disconnecting", why);
    g.state = ST_CLOSING;
    g.phase_started_ms = now_ms();
    ble_link_disconnect();
}

static void start_scan(void)
{
    char mac[18] = "";
    ble_addr_t want;
    espos_config_get_str(NS, "mac", mac, sizeof mac, NULL);
    g.mac_configured = ble_link_parse_addr(mac, &want);
    ESP_LOGI(TAG, "scanning for %s", g.mac_configured ? mac : "WIN-POWER");
    if (ble_link_scan(g.mac_configured ? &want : NULL, SCAN_MS) != ESP_OK) {
        retry_later("scan failed");
        return;
    }
    g.state = ST_SCANNING;
    g.phase_started_ms = now_ms();
}

static void on_ready(void)
{
    g.state = ST_READY;
    g.backoff_ms = BACKOFF_MIN_MS;
    if (espos_config_get_i32(NS, "poll_ms", &g.poll_ms) != ESP_OK) {
        g.poll_ms = 1000;
    }
    g.next_poll_ms = now_ms();
    g.last_reply_ms = now_ms();
    sw_rx_reset(&g.rx);
    char mac[18];
    ble_link_format_addr(&g.found, mac);
    ESP_LOGI(TAG, "connected to %s, polling every %ld ms", mac, (long)g.poll_ms);
    if (!g.mac_configured) {
        /* Remember the controller that worked, so a neighbour's never wins. */
        esp_err_t err = espos_config_set_str(NS, "mac", mac);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "address not stored: %s", esp_err_to_name(err));
        }
        g.mac_configured = true;
    }
}

static void on_notify(const gw_event_t *ev)
{
    uint8_t frame[SW_FRAME_LEN];
    if (g.state != ST_READY || !sw_rx_feed(&g.rx, ev->data, ev->len, frame)) {
        return;
    }
    sw_live_t v;
    if (!sw_proto_decode_live(frame, sizeof frame, &v)) {
        g.bad_frames++;
        ESP_LOGW(TAG, "ignoring frame: addr 0x%02x cmd 0x%02x", frame[4], frame[5]);
        return;
    }
    g.replies++;
    g.last_reply_ms = now_ms();
    publish(&v);
}

static void handle(const gw_event_t *ev)
{
    switch (ev->type) {
    case GW_EV_SYNCED:
        g.synced = true;
        break;
    case GW_EV_NET_UP:
        g.net_up = true;
        break;
    case GW_EV_NET_DOWN:
        g.net_up = false; /* an open link stays; scanning waits */
        break;
    case GW_EV_UPDATE_STARTED:
        g.updating = true;
        if (g.state == ST_SCANNING) {
            ble_link_scan_stop();
            g.state = ST_IDLE;
        } else if (g.state == ST_CONNECTING || g.state == ST_READY) {
            close_link("firmware update started");
        }
        break;
    case GW_EV_UPDATE_FINISHED:
        g.updating = false;
        break;
    case GW_EV_FOUND:
        if (g.state != ST_SCANNING) {
            break;
        }
        g.found = ev->addr;
        if (ble_link_connect(&ev->addr) != ESP_OK) {
            retry_later("connect failed");
            break;
        }
        g.state = ST_CONNECTING;
        g.phase_started_ms = now_ms();
        break;
    case GW_EV_SCAN_DONE:
        if (g.state == ST_SCANNING) {
            retry_later("controller not found (phone app connected, or out of range?)");
        }
        break;
    case GW_EV_CONNECT_FAIL:
        if (g.state == ST_CONNECTING || g.state == ST_CLOSING) {
            char why[48];
            snprintf(why, sizeof why, "connection failed (%d)", ev->reason);
            retry_later(why);
        }
        break;
    case GW_EV_READY:
        if (g.state == ST_CONNECTING) {
            on_ready();
        } else {
            /* Came up after we gave up on it (cancel too late): close it, or
             * it would hold the controller. */
            ble_link_disconnect();
        }
        break;
    case GW_EV_DISCONNECTED: {
        char why[48];
        snprintf(why, sizeof why, "disconnected (reason 0x%x)", ev->reason);
        if (g.state == ST_READY) {
            g.backoff_ms = BACKOFF_MIN_MS;
        }
        retry_later(why);
        break;
    }
    case GW_EV_NOTIFY:
        on_notify(ev);
        break;
    }
}

/* Runs after every event and every tick. */
static void step(void)
{
    int64_t t = now_ms();
    switch (g.state) {
    case ST_IDLE:
        if (g.synced && g.net_up && !g.updating && t >= g.next_attempt_ms) {
            start_scan();
        }
        break;
    case ST_CONNECTING:
        if (t - g.phase_started_ms > CONNECT_GUARD_MS) {
            close_link("connection setup took too long");
        }
        break;
    case ST_READY: {
        int64_t silence = 5 * (int64_t)g.poll_ms > SILENCE_MIN_MS ? 5 * (int64_t)g.poll_ms : SILENCE_MIN_MS;
        if (t - g.last_reply_ms > silence) {
            close_link("controller stopped answering");
            break;
        }
        if (t >= g.next_poll_ms) {
            uint8_t req[SW_FRAME_LEN];
            sw_proto_live_request(req);
            if (ble_link_send(req, sizeof req) != ESP_OK) {
                ESP_LOGW(TAG, "request not sent");
            }
            g.next_poll_ms += g.poll_ms;
            if (g.next_poll_ms < t) {
                g.next_poll_ms = t + g.poll_ms; /* fell behind: do not burst */
            }
        }
        break;
    }
    case ST_CLOSING:
        /* The disconnect event moves on; this only catches a lost one. */
        if (t - g.phase_started_ms > CONNECT_GUARD_MS) {
            ble_link_disconnect();
            retry_later("no disconnect event");
        }
        break;
    case ST_SCANNING:
        /* The end-of-scan event can be lost (full queue, host reset). */
        if (t - g.phase_started_ms > SCAN_MS + CONNECT_GUARD_MS) {
            ble_link_scan_stop();
            retry_later("scan did not end");
        }
        break;
    }
}

static void log_budget(void)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG, "heap %u free, %u largest, %u min; stack reserve %u; replies %lu, bad %lu",
             (unsigned)heap_caps_get_free_size(caps), (unsigned)heap_caps_get_largest_free_block(caps),
             (unsigned)heap_caps_get_minimum_free_size(caps), (unsigned)uxTaskGetStackHighWaterMark(NULL),
             (unsigned long)g.replies, (unsigned long)g.bad_frames);
}

static void task(void *arg)
{
    (void)arg;
    int64_t next_budget = now_ms() + BUDGET_LOG_MS;
    for (;;) {
        gw_event_t ev;
        if (xQueueReceive(s_queue, &ev, pdMS_TO_TICKS(TICK_MS)) == pdTRUE) {
            handle(&ev);
        }
        step();
        if (now_ms() >= next_budget) {
            next_budget += BUDGET_LOG_MS;
            log_budget();
        }
    }
}

/* ------------------------------------------------------- espOS events */

static void on_espos_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    gw_event_t ev = {0};
    switch (id) {
    case ESPOS_EVENT_NETWORK_UP:
        ev.type = GW_EV_NET_UP;
        break;
    case ESPOS_EVENT_NETWORK_DOWN:
        ev.type = GW_EV_NET_DOWN;
        break;
    case ESPOS_EVENT_UPDATE_STARTED:
        ev.type = GW_EV_UPDATE_STARTED;
        break;
    case ESPOS_EVENT_UPDATE_FINISHED:
        ev.type = GW_EV_UPDATE_FINISHED;
        break;
    default:
        return;
    }
    if (xQueueSend(s_queue, &ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event queue full, espOS event %ld dropped", (long)id);
    }
}

esp_err_t gateway_start(void)
{
    bool enabled = true;
    espos_config_get_bool(NS, "enabled", &enabled);
    if (!enabled) {
        ESP_LOGI(TAG, "disabled in settings: leaving the controller alone");
        return ESP_OK;
    }
    if (espos_config_get_str(NS, "id", g.id, sizeof g.id, NULL) != ESP_OK || g.id[0] == '\0') {
        strcpy(g.id, "silentwind");
    }
    if (espos_config_get_i32(NS, "poll_ms", &g.poll_ms) != ESP_OK) {
        g.poll_ms = 1000;
    }
    g.backoff_ms = BACKOFF_MIN_MS;

    s_queue = xQueueCreate(QUEUE_DEPTH, sizeof(gw_event_t));
    if (!s_queue) {
        return ESP_ERR_NO_MEM;
    }
    static const int32_t ids[] = {ESPOS_EVENT_NETWORK_UP, ESPOS_EVENT_NETWORK_DOWN, ESPOS_EVENT_UPDATE_STARTED,
                                  ESPOS_EVENT_UPDATE_FINISHED};
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        ESP_RETURN_ON_ERROR(espos_event_subscribe(ids[i], on_espos_event, NULL), TAG, "subscribe");
    }
    /* The station may have its IP before the subscription above. */
    if (espos_net_is_up()) {
        gw_event_t up = {.type = GW_EV_NET_UP};
        xQueueSend(s_queue, &up, 0);
    }
    declare_wind_meta();
    ESP_RETURN_ON_ERROR(ble_link_init(s_queue), TAG, "ble");
    if (xTaskCreate(task, "silentwind_gw", TASK_STACK, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
