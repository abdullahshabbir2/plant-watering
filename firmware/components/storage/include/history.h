/**
 * @file history.h
 * @brief Thread safe history log on the "history" flash partition.
 */
#ifndef HISTORY_H
#define HISTORY_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "history_ring.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Partition subtype used in partitions.csv. */
#define HISTORY_PARTITION_SUBTYPE 0x40

esp_err_t history_init(void);
/** Append; returns ESP_ERR_TIMEOUT if a reader holds the log (retry later). */
esp_err_t history_append(hist_record_t *rec);
uint32_t history_count(void);
uint32_t history_capacity(void);
/** Visit records newest first while holding the lock; keep the callback quick. */
uint32_t history_foreach_newest(bool (*cb)(const hist_record_t *rec, void *user), void *user);
/** Erase all history. */
esp_err_t history_clear(void);

#ifdef __cplusplus
}
#endif

#endif /* HISTORY_H */
