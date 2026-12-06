/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
#include "silentwind_delta.h"

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>

typedef struct {
    char *buf;
    size_t size, len;
    bool full;   /* something did not fit: the result is discarded */
    bool first;  /* no entry in the current list yet */
} writer_t;

static void put(writer_t *w, const char *fmt, ...)
{
    if (w->full) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(w->buf + w->len, w->size - w->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= w->size - w->len) {
        w->full = true;
        return;
    }
    w->len += (size_t)n;
}

static void entry(writer_t *w, const char *group, const char *id, const char *leaf, const char *value)
{
    put(w, "%s{\"path\":\"electrical.%s.%s.%s\",\"value\":%s}", w->first ? "" : ",", group, id, leaf, value);
    w->first = false;
}

static void number(writer_t *w, const char *group, const char *id, const char *leaf, float v)
{
    if (!isfinite(v)) {
        return; /* JSON has no NaN; a missing value beats a broken delta */
    }
    char num[32];
    snprintf(num, sizeof num, "%.3f", (double)v);
    entry(w, group, id, leaf, num);
}

static size_t finish(writer_t *w)
{
    put(w, "]}]}");
    if (w->full) {
        if (w->size) {
            w->buf[0] = '\0';
        }
        return 0;
    }
    return w->len;
}

size_t sw_delta_live(char *buf, size_t size, const char *id, const sw_live_t *v)
{
    writer_t w = {.buf = buf, .size = size, .first = true, .full = size == 0};
    put(&w, "{\"updates\":[{\"values\":[");
    number(&w, "chargers", id, "voltage", v->battery_v);
    number(&w, "chargers", id, "power", v->charge_w);
    if (v->charge_a_ok) {
        number(&w, "chargers", id, "current", v->charge_a);
    }
    number(&w, "wind", id, "voltage", v->wind_v);
    number(&w, "wind", id, "current", v->wind_a);
    number(&w, "wind", id, "power", v->wind_w);
    entry(&w, "wind", id, "brake", v->wind_braked ? "true" : "false");
    number(&w, "solar", id, "panelVoltage", v->solar_v);
    number(&w, "solar", id, "panelCurrent", v->solar_a);
    number(&w, "solar", id, "panelPower", v->solar_w);
    return finish(&w);
}

size_t sw_delta_wind_meta(char *buf, size_t size, const char *id)
{
    static const struct {
        const char *leaf, *meta;
    } m[] = {
        {"voltage", "{\"units\":\"V\",\"description\":\"Wind turbine voltage\"}"},
        {"current", "{\"units\":\"A\",\"description\":\"Wind turbine current\"}"},
        {"power", "{\"units\":\"W\",\"description\":\"Wind turbine power\"}"},
        {"brake", "{\"description\":\"Wind turbine braked\"}"},
    };
    writer_t w = {.buf = buf, .size = size, .first = true, .full = size == 0};
    put(&w, "{\"updates\":[{\"meta\":[");
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
        entry(&w, "wind", id, m[i].leaf, m[i].meta);
    }
    return finish(&w);
}
