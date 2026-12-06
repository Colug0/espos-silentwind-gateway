/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Signal K deltas for the controller's live data, as JSON text for one UDP
 * datagram. No context, source or timestamp: the server takes vessels.self,
 * names the source after its data connection and stamps on arrival.
 *
 * Paths, with <id> from the gateway's settings:
 *   electrical.chargers.<id>.voltage / .power / .current
 *   electrical.wind.<id>.voltage / .current / .power / .brake
 *   electrical.solar.<id>.panelVoltage / .panelCurrent / .panelPower
 */
#pragma once

#include <stddef.h>

#include "silentwind_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Writes the values delta, NUL-terminated. A value that is not finite is
 * left out, and the charger current unless charge_a_ok. Returns the length
 * without the NUL, or 0 if it does not fit into size. */
size_t sw_delta_live(char *buf, size_t size, const char *id, const sw_live_t *v);

/* Writes a meta delta with units for the electrical.wind paths, which the
 * Signal K specification does not define. Same return as above. */
size_t sw_delta_wind_meta(char *buf, size_t size, const char *id);

#ifdef __cplusplus
}
#endif
