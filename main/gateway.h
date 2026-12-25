/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the gateway task: finds the controller, keeps the connection, polls
 * it and publishes its values to Signal K. Call after espos_start(). */
esp_err_t gateway_start(void);

#ifdef __cplusplus
}
#endif
