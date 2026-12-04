# SPDX-FileCopyrightText: 2026 Thomas Christoffel
# SPDX-License-Identifier: Apache-2.0
#
# espos-silentwind-gateway: a pure ESP-IDF 6 project on espOS (espos/
# submodule). WiFi, config, the web UI, Signal K, mDNS, the health watchdog and
# signed OTA come from espOS; this project adds the BLE link to a Silentwind
# hybrid charge controller and the Signal K paths for its values.
#
# Build (WSL2, the path must not contain spaces):
#   . ~/esp/esp-idf-v6.1.1/export.sh
#   scripts/build.sh -B build build
cmake_minimum_required(VERSION 3.22)

# The gateway board is a classic ESP32 module with 4 MB and no PSRAM.
# espOS's 4mb.csv: two 1728 KB app slots and 320 KB for the web UI. A device
# keeps the table it was first flashed with (OTA replaces app slots, never the
# table).
include("${CMAKE_CURRENT_LIST_DIR}/espos/cmake/espos_project.cmake")
espos_project_prologue(NAME "silentwind-gateway"
                       PARTITIONS "${ESPOS_PARTITIONS_DIR}/4mb.csv")

# The registry "app" and the OTA project check. Never rename it: every device
# in the field would refuse the renamed firmware's updates.
project(silentwind_gw)

# espOS's web UI in the storage partition.
espos_project_ui_partition(NAME "silentwind-gateway")
