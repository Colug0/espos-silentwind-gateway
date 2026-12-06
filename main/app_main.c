/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * espos-silentwind-gateway: application entry. espOS brings up WiFi, the
 * config store and web UI, mDNS, logs, core dump, signed OTA and the health
 * watchdog. gateway.c reads the charge controller over BLE and sends its
 * values to Signal K over UDP.
 */
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "espos.h"
#include "gateway.h"

static const char *TAG = "silentwind_gw";

/* Fixed: the registry's reportedAs and the OTA board check match on it. */
#define GATEWAY_BOARD_NAME "ESP32-WROOM-32 DevKit"

/* Runs inside espos_start() after config and events, before httpd, WiFi and
 * OTA. Without PSRAM, NimBLE allocated after them found its memory in pieces
 * too small for its buffers; allocated first, it leaves the rest in one
 * block, which an OTA download's TLS handshake needs (24 KB contiguous). */
static esp_err_t start_gateway(void *arg)
{
    (void)arg;
    esp_err_t err = gateway_start();
    if (err != ESP_OK) {
        /* Without BLE the device still serves its web UI and log. */
        ESP_LOGE(TAG, "gateway not started: %s", esp_err_to_name(err));
    }
    return ESP_OK;
}

void app_main(void)
{
    espos_start_opts_t opts = ESPOS_START_OPTS_DEFAULT;
    opts.app_name = "silentwind-gateway";
    opts.board = GATEWAY_BOARD_NAME;
    opts.before_network = start_gateway;
    ESP_ERROR_CHECK(espos_start(&opts));

    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG, "heap %u free, %u largest, %u min", (unsigned)heap_caps_get_free_size(caps),
             (unsigned)heap_caps_get_largest_free_block(caps), (unsigned)heap_caps_get_minimum_free_size(caps));
}
