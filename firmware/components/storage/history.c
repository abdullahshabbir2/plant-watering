/**
 * @file history.c
 * @brief Binds history_ring to the ESP-IDF partition API.
 */
#include "history.h"

#include "esp_check.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "history";

static const esp_partition_t *s_part;
static hist_ring_t s_ring;
static SemaphoreHandle_t s_lock;

static int p_read(void *ctx, uint32_t off, void *buf, size_t len)
{
    return (esp_partition_read((const esp_partition_t *)ctx, off, buf, len) == ESP_OK) ? 0 : -1;
}

static int p_write(void *ctx, uint32_t off, const void *buf, size_t len)
{
    return (esp_partition_write((const esp_partition_t *)ctx, off, buf, len) == ESP_OK) ? 0 : -1;
}

static int p_erase(void *ctx, uint32_t off, size_t len)
{
    return (esp_partition_erase_range((const esp_partition_t *)ctx, off, len) == ESP_OK) ? 0 : -1;
}

esp_err_t history_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != NULL, ESP_ERR_NO_MEM, TAG, "mutex");
    s_part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)HISTORY_PARTITION_SUBTYPE, "history");
    ESP_RETURN_ON_FALSE(s_part != NULL, ESP_ERR_NOT_FOUND, TAG, "no history partition");

    const hist_flash_t flash = {
        .read = p_read,
        .write = p_write,
        .erase = p_erase,
        .ctx = (void *)s_part,
        .size = s_part->size,
        .sector_size = s_part->erase_size,
    };
    const hist_status_t st = hist_ring_mount(&s_ring, &flash);
    ESP_RETURN_ON_FALSE(st == HIST_OK, ESP_FAIL, TAG, "mount failed (%d)", (int)st);
    ESP_LOGI(TAG, "%u records, capacity %u, next seq %u", (unsigned)s_ring.count,
             (unsigned)hist_ring_capacity(&s_ring), (unsigned)s_ring.next_seq);
    return ESP_OK;
}

esp_err_t history_append(hist_record_t *rec)
{
    /* Never block the control task behind a slow HTTP reader holding the lock:
     * give up quickly and let the caller retry on its next cycle. */
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    const hist_status_t st = hist_ring_append(&s_ring, rec);
    xSemaphoreGive(s_lock);
    return (st == HIST_OK) ? ESP_OK : ESP_FAIL;
}

uint32_t history_count(void)
{
    /* Aligned 32-bit read is atomic on Xtensa; no lock so the control task never
     * waits behind an HTTP reader. The value may be one record stale. */
    return s_ring.count;
}

uint32_t history_capacity(void)
{
    return hist_ring_capacity(&s_ring);
}

uint32_t history_foreach_newest(bool (*cb)(const hist_record_t *rec, void *user), void *user)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint32_t n = hist_ring_foreach_newest(&s_ring, cb, user);
    xSemaphoreGive(s_lock);
    return n;
}

esp_err_t history_clear(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const hist_status_t st = hist_ring_format(&s_ring);
    xSemaphoreGive(s_lock);
    return (st == HIST_OK) ? ESP_OK : ESP_FAIL;
}
