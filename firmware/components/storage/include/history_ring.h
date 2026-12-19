/**
 * @file history_ring.h
 * @brief Power-loss tolerant ring buffer of fixed size records on raw NOR flash.
 *
 * Layout: the partition is split into erase sectors, each holding
 * sector_size / sizeof(hist_record_t) slots. Every record carries a
 * monotonically increasing sequence number and a CRC-16. The write head is
 * found at boot by scanning for the highest valid sequence number, so no
 * separate index has to be kept consistent.
 *
 * Invariants:
 *  - A slot is written once after its sector is erased (NOR: 1 -> 0 only).
 *  - The sector after the write head is erased just before it is entered,
 *    so the oldest sector is the one dropped on wrap.
 *  - A torn write leaves a slot that is neither erased nor CRC-valid; it is
 *    skipped on scan and the head moves past it.
 *
 * Pure logic over a small flash interface so it runs on the host with a RAM
 * backed flash in the unit tests.
 */
#ifndef HISTORY_RING_H
#define HISTORY_RING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HIST_POTS 3U

/** Record flags. */
#define HIST_F_RESERVOIR_LOW  (1U << 0)
#define HIST_F_PUMP_FAULT     (1U << 1)
#define HIST_F_TIME_VALID     (1U << 2)
#define HIST_F_SENSOR_FAULT_0 (1U << 3)
#define HIST_F_SENSOR_FAULT_1 (1U << 4)
#define HIST_F_SENSOR_FAULT_2 (1U << 5)

/** One log entry, 32 bytes. Fields are little endian as stored. */
typedef struct {
    uint32_t seq;                 /**< 0xFFFFFFFF never valid (erased) */
    uint32_t ts;                  /**< unix time if HIST_F_TIME_VALID, else uptime s */
    uint16_t water_ml[HIST_POTS]; /**< water delivered since the previous record */
    uint16_t raw_mv[HIST_POTS];   /**< filtered probe voltage */
    uint8_t moisture[HIST_POTS];  /**< 0..100 %, 0xFF if invalid */
    uint8_t flags;
    uint8_t state[HIST_POTS]; /**< pot_state_t at log time */
    uint8_t reserved0;
    uint16_t reserved1;
    uint16_t crc; /**< CRC-16/CCITT-FALSE over the first 30 bytes */
} hist_record_t;

/** Abstract NOR flash (offsets relative to the partition start). Return 0 on success. */
typedef struct {
    int (*read)(void *ctx, uint32_t off, void *buf, size_t len);
    int (*write)(void *ctx, uint32_t off, const void *buf, size_t len);
    int (*erase)(void *ctx, uint32_t off, size_t len);
    void *ctx;
    uint32_t size;        /**< partition size, multiple of sector_size */
    uint32_t sector_size; /**< erase granularity, multiple of sizeof(hist_record_t) */
} hist_flash_t;

typedef enum {
    HIST_OK = 0,
    HIST_ERR_ARG,
    HIST_ERR_FLASH,
    HIST_ERR_EMPTY,
} hist_status_t;

typedef struct {
    hist_flash_t flash;
    uint32_t slots; /**< total slots in the partition */
    uint32_t slots_per_sector;
    uint32_t head; /**< next slot to write */
    uint32_t next_seq;
    uint32_t count; /**< valid records found or written (bounded by capacity) */
    bool mounted;
} hist_ring_t;

/** CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF). Exposed for tests and tools. */
uint16_t hist_crc16(const uint8_t *data, size_t len);

/** Scan the partition and locate the write head. */
hist_status_t hist_ring_mount(hist_ring_t *r, const hist_flash_t *flash);

/** Erase everything. */
hist_status_t hist_ring_format(hist_ring_t *r);

/** Append a record. seq and crc are filled in by the ring. */
hist_status_t hist_ring_append(hist_ring_t *r, hist_record_t *rec);

/** Maximum number of records retained (one sector is always kept erased). */
uint32_t hist_ring_capacity(const hist_ring_t *r);

/**
 * @brief Visit records from newest to oldest.
 * @param cb return false to stop early
 * @return number of records visited
 */
uint32_t hist_ring_foreach_newest(const hist_ring_t *r,
                                  bool (*cb)(const hist_record_t *rec, void *user), void *user);

#ifdef __cplusplus
}
#endif

#endif /* HISTORY_RING_H */
