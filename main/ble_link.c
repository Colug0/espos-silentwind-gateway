/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * NimBLE central for the Silentwind controller. The order of steps and the
 * BM77's quirks follow espOS's espos_ble: discovery only inside the
 * transparent UART service (a characteristic discovery over the whole handle
 * range gets an answer that mixes 16- and 128-bit entries), writes without
 * response (the BM77 rejects a 42-byte write request).
 */
#include "ble_link.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "esp_bt.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

static const char *TAG = "ble_link";

#define CONTROLLER_NAME "WIN-POWER"
#define MIN_MTU (3 + 42) /* a whole request in one write without response */
#define MAX_CHRS 8

/* 49535343-fe7d-4ae5-8fa9-9fafd205e455, little-endian */
static const ble_uuid128_t SVC_UUID = BLE_UUID128_INIT(0x55, 0xe4, 0x05, 0xd2, 0xaf, 0x9f, 0xa9, 0x8f, 0xe5, 0x4a,
                                                       0x7d, 0xfe, 0x43, 0x53, 0x53, 0x49);
/* 49535343-1e4d-4bd9-ba61-23c647249616: notify, controller -> us */
static const ble_uuid128_t TX_UUID = BLE_UUID128_INIT(0x16, 0x96, 0x24, 0x47, 0xc6, 0x23, 0x61, 0xba, 0xd9, 0x4b,
                                                      0x4d, 0x1e, 0x43, 0x53, 0x53, 0x49);
/* 49535343-8841-43f4-a8d4-ecbe34729bb3: write, us -> controller */
static const ble_uuid128_t RX_UUID = BLE_UUID128_INIT(0xb3, 0x9b, 0x72, 0x34, 0xbe, 0xec, 0xd4, 0xa8, 0xf4, 0x43,
                                                      0x41, 0x88, 0x43, 0x53, 0x53, 0x49);

static QueueHandle_t s_events;
static uint8_t s_own_addr_type;

/* Both tasks touch this state. s_scanning, s_conn and s_rx_val are read and
 * written on both, so they are atomic. s_want is written by the gateway task
 * before ble_gap_disc() and only read by scan_cb() after it; the discovery
 * handles are reset by the gateway task in ble_link_connect() while no link
 * exists and written by the host task during discovery. NimBLE's host lock,
 * taken inside both calls, orders those hand-overs. */
static atomic_bool s_scanning;
static bool s_want_set;
static ble_addr_t s_want;
static _Atomic uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_svc_start, s_svc_end;
static uint16_t s_tx_val, s_cccd;
static _Atomic uint16_t s_rx_val;
static uint16_t s_chr_defs[MAX_CHRS];
static size_t s_chr_count;

static void post(const gw_event_t *ev)
{
    if (xQueueSend(s_events, ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event queue full, event %d dropped", (int)ev->type);
    }
}

static void post_type(gw_event_type_t type, int reason)
{
    gw_event_t ev = {.type = type, .reason = reason};
    post(&ev);
}

/* Any failure after the connection is up: end it, the disconnect event
 * reports it. */
static void fail(uint16_t conn, const char *step, int rc)
{
    ESP_LOGW(TAG, "%s failed (%d), disconnecting", step, rc);
    /* An error here means the link is already going down; the disconnect
     * event follows either way. */
    (void)ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

/* ---------------------------------------------------------------- scan */

static bool name_matches(const struct ble_gap_disc_desc *d)
{
    struct ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, d->data, d->length_data) != 0 || !f.name) {
        return false;
    }
    return f.name_len == strlen(CONTROLLER_NAME) && strncasecmp((const char *)f.name, CONTROLLER_NAME, f.name_len) == 0;
}

static int scan_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        const struct ble_gap_disc_desc *d = &event->disc;
        bool match = s_want_set ? memcmp(d->addr.val, s_want.val, sizeof s_want.val) == 0 : name_matches(d);
        if (!match || !atomic_exchange(&s_scanning, false)) {
            return 0;
        }
        ble_gap_disc_cancel();
        gw_event_t ev = {.type = GW_EV_FOUND, .addr = d->addr};
        post(&ev);
        return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (atomic_exchange(&s_scanning, false)) {
            post_type(GW_EV_SCAN_DONE, event->disc_complete.reason);
        }
        return 0;
    default:
        return 0;
    }
}

esp_err_t ble_link_scan(const ble_addr_t *want, uint32_t duration_ms)
{
    s_want_set = want != NULL;
    if (want) {
        s_want = *want;
    }
    /* Active, and duplicates kept: the name may come only in the scan
     * response, which a duplicate filter can swallow. */
    struct ble_gap_disc_params p = {.passive = 0, .filter_duplicates = 0};
    s_scanning = true;
    int rc = ble_gap_disc(s_own_addr_type, (int32_t)duration_ms, &p, scan_cb, NULL);
    if (rc != 0) {
        s_scanning = false;
        ESP_LOGW(TAG, "scan not started (%d)", rc);
        return ESP_FAIL;
    }
    return ESP_OK;
}

void ble_link_scan_stop(void)
{
    if (atomic_exchange(&s_scanning, false)) {
        ble_gap_disc_cancel();
    }
}

/* ------------------------------------------------- connection and GATT */

static int cccd_cb(uint16_t conn, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg)
{
    (void)attr;
    (void)arg;
    if (error->status != 0) {
        fail(conn, "enabling notifications", error->status);
        return 0;
    }
    uint16_t mtu = ble_att_mtu(conn);
    if (mtu < MIN_MTU) {
        fail(conn, "MTU check", mtu);
        return 0;
    }
    ESP_LOGI(TAG, "ready: tx 0x%04x cccd 0x%04x rx 0x%04x, mtu %u", s_tx_val, s_cccd, s_rx_val, mtu);
    post_type(GW_EV_READY, 0);
    return 0;
}

static int dsc_cb(uint16_t conn, const struct ble_gatt_error *error, uint16_t chr_val_handle,
                  const struct ble_gatt_dsc *dsc, void *arg)
{
    (void)chr_val_handle;
    (void)arg;
    if (error->status == 0) {
        if (!s_cccd && ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) {
            s_cccd = dsc->handle;
        }
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !s_cccd) {
        fail(conn, "descriptor discovery", error->status);
        return 0;
    }
    static const uint8_t on[2] = {0x01, 0x00};
    int rc = ble_gattc_write_flat(conn, s_cccd, on, sizeof on, cccd_cb, NULL);
    if (rc != 0) {
        fail(conn, "CCCD write", rc);
    }
    return 0;
}

/* End of the TX characteristic: the handle before the next declaration. */
static uint16_t tx_end(void)
{
    uint16_t end = s_svc_end;
    for (size_t i = 0; i < s_chr_count; i++) {
        if (s_chr_defs[i] > s_tx_val && s_chr_defs[i] - 1 < end) {
            end = s_chr_defs[i] - 1;
        }
    }
    return end;
}

static int chr_cb(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg)
{
    (void)arg;
    if (error->status == 0) {
        if (s_chr_count < MAX_CHRS) {
            s_chr_defs[s_chr_count++] = chr->def_handle;
        }
        if (ble_uuid_cmp(&chr->uuid.u, &TX_UUID.u) == 0) {
            s_tx_val = chr->val_handle;
        } else if (ble_uuid_cmp(&chr->uuid.u, &RX_UUID.u) == 0) {
            s_rx_val = chr->val_handle;
        }
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !s_tx_val || !s_rx_val) {
        fail(conn, "characteristic discovery", error->status);
        return 0;
    }
    uint16_t end = tx_end();
    if (end <= s_tx_val) {
        fail(conn, "TX characteristic has no descriptors", 0);
        return 0;
    }
    int rc = ble_gattc_disc_all_dscs(conn, s_tx_val, end, dsc_cb, NULL);
    if (rc != 0) {
        fail(conn, "descriptor discovery start", rc);
    }
    return 0;
}

static int svc_cb(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg)
{
    (void)arg;
    if (error->status == 0) {
        s_svc_start = svc->start_handle;
        s_svc_end = svc->end_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !s_svc_start) {
        fail(conn, "service discovery", error->status);
        return 0;
    }
    int rc = ble_gattc_disc_all_chrs(conn, s_svc_start, s_svc_end, chr_cb, NULL);
    if (rc != 0) {
        fail(conn, "characteristic discovery start", rc);
    }
    return 0;
}

static int mtu_cb(uint16_t conn, const struct ble_gatt_error *error, uint16_t mtu, void *arg)
{
    (void)arg;
    /* A refused exchange is not fatal here: cccd_cb checks the MTU in use. */
    ESP_LOGI(TAG, "mtu exchange: status %d, mtu %u", error->status, mtu);
    int rc = ble_gattc_disc_svc_by_uuid(conn, &SVC_UUID.u, svc_cb, NULL);
    if (rc != 0) {
        fail(conn, "service discovery start", rc);
    }
    return 0;
}

static int gap_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            post_type(GW_EV_CONNECT_FAIL, event->connect.status);
            return 0;
        }
        s_conn = event->connect.conn_handle;
        if (ble_gattc_exchange_mtu(s_conn, mtu_cb, NULL) != 0) {
            mtu_cb(s_conn, &(struct ble_gatt_error){.status = BLE_HS_EUNKNOWN}, 0, NULL);
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        post_type(GW_EV_DISCONNECTED, event->disconnect.reason);
        return 0;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        if (event->notify_rx.attr_handle != s_tx_val) {
            return 0;
        }
        gw_event_t ev = {.type = GW_EV_NOTIFY};
        uint16_t len = OS_MBUF_PKTLEN(event->notify_rx.om);
        ev.len = len < GW_NOTIFY_MAX ? len : GW_NOTIFY_MAX;
        if (os_mbuf_copydata(event->notify_rx.om, 0, ev.len, ev.data) == 0) {
            post(&ev);
        }
        return 0;
    }
    default:
        return 0;
    }
}

esp_err_t ble_link_connect(const ble_addr_t *addr)
{
    if (s_conn != BLE_HS_CONN_HANDLE_NONE) {
        return ESP_ERR_INVALID_STATE; /* discovery state belongs to that link */
    }
    s_svc_start = s_svc_end = 0;
    s_tx_val = s_rx_val = s_cccd = 0;
    s_chr_count = 0;
    int rc = ble_gap_connect(s_own_addr_type, addr, 10000, NULL, gap_cb, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "connect not started (%d)", rc);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t ble_link_send(const uint8_t *data, size_t len)
{
    uint16_t conn = s_conn;
    uint16_t rx = s_rx_val;
    if (conn == BLE_HS_CONN_HANDLE_NONE || !rx) {
        return ESP_ERR_INVALID_STATE;
    }
    int rc = ble_gattc_write_no_rsp_flat(conn, rx, data, (uint16_t)len);
    return rc == 0 ? ESP_OK : ESP_FAIL;
}

void ble_link_disconnect(void)
{
    uint16_t conn = s_conn;
    if (conn != BLE_HS_CONN_HANDLE_NONE) {
        (void)ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    } else {
        /* Still connecting: the cancel ends in a failed CONNECT event. An
         * error means no attempt is pending. */
        (void)ble_gap_conn_cancel();
    }
}

/* ---------------------------------------------------------- bring-up */

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "no usable own address (%d)", rc);
        return;
    }
    post_type(GW_EV_SYNCED, 0);
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "host reset (%d)", reason);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_link_init(QueueHandle_t events)
{
    s_events = events;
    /* BLE only: give the Classic controller's RAM back to the heap. */
    esp_err_t err = esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "classic memory not released: %s", esp_err_to_name(err));
    }
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    size_t free_before = heap_caps_get_free_size(caps), largest_before = heap_caps_get_largest_free_block(caps);
    err = nimble_port_init();
    if (err != ESP_OK) {
        /* NimBLE reports a failed buffer allocation as plain ESP_FAIL. */
        ESP_LOGE(TAG, "nimble_port_init: %s; internal heap before %u free, %u largest", esp_err_to_name(err),
                 (unsigned)free_before, (unsigned)largest_before);
        return err;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "nimble up: internal heap %u -> %u free", (unsigned)free_before,
             (unsigned)heap_caps_get_free_size(caps));
    return ESP_OK;
}

/* ------------------------------------------------------------ helpers */

bool ble_link_parse_addr(const char *s, ble_addr_t *out)
{
    unsigned b[6];
    char tail;
    if (!s || sscanf(s, "%2x:%2x:%2x:%2x:%2x:%2x%c", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &tail) != 6) {
        return false;
    }
    out->type = BLE_ADDR_PUBLIC;
    for (int i = 0; i < 6; i++) {
        out->val[5 - i] = (uint8_t)b[i]; /* NimBLE keeps addresses little-endian */
    }
    return true;
}

void ble_link_format_addr(const ble_addr_t *addr, char out[18])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", addr->val[5], addr->val[4], addr->val[3], addr->val[2],
             addr->val[1], addr->val[0]);
}
