/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * espos-silentwind-gateway: application entry. espOS brings up WiFi, the
 * config store and web UI, Signal K, mDNS, logs, core dump, signed OTA and the
 * health watchdog. The BLE link to the charge controller comes next.
 */
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "espos.h"

static const char *TAG = "silentwind_gw";

/* Fixed: the registry's reportedAs and the OTA board check match on it. */
#define GATEWAY_BOARD_NAME "ESP32-WROOM-32 DevKit"

void app_main(void)
{
    espos_start_opts_t opts = ESPOS_START_OPTS_DEFAULT;
    opts.app_name = "silentwind-gateway";
    opts.board = GATEWAY_BOARD_NAME;
    ESP_ERROR_CHECK(espos_start(&opts));

    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG, "heap %u free, %u largest, %u min", (unsigned)heap_caps_get_free_size(caps),
             (unsigned)heap_caps_get_largest_free_block(caps), (unsigned)heap_caps_get_minimum_free_size(caps));
}
