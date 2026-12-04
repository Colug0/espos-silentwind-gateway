# SPDX-FileCopyrightText: 2026 Thomas Christoffel
# SPDX-License-Identifier: Apache-2.0
#
# espos_ota and espos_sk are listed although app_main.c does not call them:
# espOS consumers build with IDF's MINIMAL_BUILD, so a component nothing
# requires is not compiled, and espos_start() starts only what is in the
# build. Without espos_ota the device could never be updated in the field.
idf_component_register(
    SRCS app_main.c ble_link.c gateway.c
    INCLUDE_DIRS "."
    PRIV_REQUIRES silentwind_proto espos_core espos_sk espos_ota espos_config espos_event
                 espos_net
                 nvs_flash bt freertos esp_timer)

espos_config_add_descriptor(config/silentwind.json)
