# SPDX-FileCopyrightText: 2026 Thomas Christoffel
# SPDX-License-Identifier: Apache-2.0
#
# espOS consumers build with IDF's MINIMAL_BUILD: a component nothing
# requires is not compiled, and espos_start() starts only what is in the
# build. espos_ota is listed for that reason. espos_sk is left out on
# purpose: a classic ESP32 without PSRAM has no internal RAM for its client
# (51 KB, and TLS to the server) next to WiFi and NimBLE, so deltas go over
# UDP (sk_udp.c).
idf_component_register(
    SRCS app_main.c ble_link.c gateway.c sk_udp.c
    INCLUDE_DIRS "."
    PRIV_REQUIRES silentwind_proto espos_core espos_ota espos_config espos_event
                 espos_net
                 nvs_flash bt freertos esp_timer lwip)

espos_config_add_descriptor(config/silentwind.json)
