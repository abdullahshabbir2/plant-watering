/**
 * @file dns_server.c
 * @brief Socket task around captive_dns_build_reply().
 */
#include "dns_server.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "captive_dns.h"

static const char *TAG = "dns";

static TaskHandle_t s_task;
static volatile bool s_run;
static uint8_t s_ip[4];

static void dns_task(void *arg)
{
    (void)arg;
    uint8_t rx[512];
    uint8_t tx[512];

    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "socket failed");
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(53),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    const struct timeval tv = {.tv_sec = 1, .tv_usec = 0};
    (void)setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ESP_LOGE(TAG, "bind :53 failed");
        close(sock);
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "captive DNS up, answering %u.%u.%u.%u", s_ip[0], s_ip[1], s_ip[2], s_ip[3]);

    while (s_run) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        const int n = recvfrom(sock, rx, sizeof(rx), 0, (struct sockaddr *)&from, &from_len);
        if (n <= 0) {
            continue; /* timeout: re-check s_run */
        }
        const size_t len = captive_dns_build_reply(rx, (size_t)n, s_ip, tx, sizeof(tx));
        if (len > 0U) {
            (void)sendto(sock, tx, len, 0, (struct sockaddr *)&from, from_len);
        }
    }
    close(sock);
    ESP_LOGI(TAG, "captive DNS stopped");
    s_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t dns_server_start(const uint8_t ipv4[4])
{
    if (s_task != NULL) {
        return ESP_OK;
    }
    memcpy(s_ip, ipv4, sizeof(s_ip));
    s_run = true;
    return (xTaskCreate(dns_task, "dns", 3072, NULL, 4, &s_task) == pdPASS) ? ESP_OK
                                                                            : ESP_ERR_NO_MEM;
}

void dns_server_stop(void)
{
    s_run = false; /* the task exits within one receive timeout */
}
