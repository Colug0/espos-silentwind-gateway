/* SPDX-FileCopyrightText: 2026 Thomas Christoffel */
/* SPDX-License-Identifier: Apache-2.0 */
#include "sk_udp.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "espos_config.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"

static const char *TAG = "sk_udp";

static int s_sock = -1;
static struct sockaddr_in s_to;

void sk_udp_close(void)
{
    if (s_sock >= 0) {
        close(s_sock);
        s_sock = -1;
    }
}

esp_err_t sk_udp_open(void)
{
    sk_udp_close();
    char host[64] = "";
    int32_t port = 0;
    if (espos_config_get_str("silentwind", "sk_host", host, sizeof host, NULL) != ESP_OK || host[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }
    if (espos_config_get_i32("silentwind", "sk_port", &port) != ESP_OK || port < 1 || port > 65535) {
        return ESP_ERR_INVALID_ARG;
    }

    const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM};
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) {
        ESP_LOGW(TAG, "%s does not resolve", host);
        return ESP_ERR_NOT_FOUND;
    }
    memcpy(&s_to, res->ai_addr, sizeof s_to);
    freeaddrinfo(res);
    s_to.sin_port = htons((uint16_t)port);

    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "sending deltas to %s:%ld", host, (long)port);
    return ESP_OK;
}

esp_err_t sk_udp_send(const char *json, size_t len)
{
    if (s_sock < 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (sendto(s_sock, json, len, 0, (const struct sockaddr *)&s_to, sizeof s_to) < 0) {
        return ESP_FAIL;
    }
    return ESP_OK;
}
