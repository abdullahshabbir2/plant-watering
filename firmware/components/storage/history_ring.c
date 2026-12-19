/**
 * @file history_ring.c
 * @brief Flash ring buffer implementation (no hardware dependencies).
 */
#include "history_ring.h"

#include <string.h>

#define REC_SIZE   32U /* sizeof(hist_record_t), checked below */
#define CRC_SPAN   30U /* every byte before the crc field */
#define SEQ_ERASED 0xFFFFFFFFUL

/* The on-flash layout must stay 32 bytes; fail the build if padding sneaks in. */
typedef char hist_record_size_check[(sizeof(hist_record_t) == 32U) ? 1 : -1];

uint16_t hist_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFU;
    if (data != NULL) {
        for (size_t i = 0U; i < len; i++) {
            crc ^= (uint16_t)((uint16_t)data[i] << 8);
            for (uint8_t b = 0U; b < 8U; b++) {
                if ((crc & 0x8000U) != 0U) {
                    crc = (uint16_t)((crc << 1) ^ 0x1021U);
                } else {
                    crc = (uint16_t)(crc << 1);
                }
            }
        }
    }
    return crc;
}

static bool slot_read(const hist_ring_t *r, uint32_t slot, hist_record_t *rec)
{
    return r->flash.read(r->flash.ctx, slot * REC_SIZE, rec, REC_SIZE) == 0;
}

static bool record_valid(const hist_record_t *rec)
{
    return (rec->seq != SEQ_ERASED) && (hist_crc16((const uint8_t *)rec, CRC_SPAN) == rec->crc);
}

static bool record_erased(const hist_record_t *rec)
{
    const uint8_t *p = (const uint8_t *)rec;
    bool erased = true;
    for (size_t i = 0U; i < sizeof(*rec); i++) {
        if (p[i] != 0xFFU) {
            erased = false;
            break;
        }
    }
    return erased;
}

static bool erase_sector_of(hist_ring_t *r, uint32_t slot)
{
    const uint32_t sector = slot / r->slots_per_sector;
    return r->flash.erase(r->flash.ctx, sector * r->flash.sector_size, r->flash.sector_size) == 0;
}

uint32_t hist_ring_capacity(const hist_ring_t *r)
{
    uint32_t cap = 0U;
    if ((r != NULL) && (r->slots > r->slots_per_sector)) {
        cap = r->slots - r->slots_per_sector;
    }
    return cap;
}

hist_status_t hist_ring_format(hist_ring_t *r)
{
    hist_status_t st = HIST_ERR_ARG;
    if ((r != NULL) && (r->slots_per_sector != 0U)) {
        st = HIST_OK;
        for (uint32_t s = 0U; s < r->slots; s += r->slots_per_sector) {
            if (!erase_sector_of(r, s)) {
                st = HIST_ERR_FLASH;
                break;
            }
        }
        r->head = 0U;
        r->next_seq = 1U;
        r->count = 0U;
        r->mounted = (st == HIST_OK);
    }
    return st;
}

hist_status_t hist_ring_mount(hist_ring_t *r, const hist_flash_t *flash)
{
    hist_status_t st = HIST_OK;

    if ((r == NULL) || (flash == NULL) || (flash->read == NULL) || (flash->write == NULL) ||
        (flash->erase == NULL) || (flash->sector_size == 0U) ||
        ((flash->sector_size % REC_SIZE) != 0U) || ((flash->size % flash->sector_size) != 0U) ||
        (flash->size < (2U * flash->sector_size))) {
        return HIST_ERR_ARG;
    }

    (void)memset(r, 0, sizeof(*r));
    r->flash = *flash;
    r->slots = flash->size / REC_SIZE;
    r->slots_per_sector = flash->sector_size / REC_SIZE;

    uint32_t best_seq = 0U;
    uint32_t best_slot = 0U;
    bool found = false;
    uint32_t valid = 0U;
    hist_record_t rec;

    for (uint32_t s = 0U; s < r->slots; s++) {
        if (!slot_read(r, s, &rec)) {
            return HIST_ERR_FLASH;
        }
        if (record_valid(&rec)) {
            valid++;
            if (!found || (rec.seq > best_seq)) {
                best_seq = rec.seq;
                best_slot = s;
                found = true;
            }
        }
    }

    if (!found) {
        st = hist_ring_format(r);
    } else {
        r->next_seq = best_seq + 1U;
        r->count = (valid > hist_ring_capacity(r)) ? hist_ring_capacity(r) : valid;
        r->head = (best_slot + 1U) % r->slots;
        r->mounted = true;
    }
    return st;
}

/* Move the head to a writable (erased) slot, erasing a new sector when entering it. */
static bool prepare_head(hist_ring_t *r)
{
    hist_record_t rec;
    uint32_t guard = 0U;

    while (guard <= r->slots) {
        if ((r->head % r->slots_per_sector) == 0U) {
            /* Entering a sector: it holds the oldest data (or garbage). Erase it. */
            if (!erase_sector_of(r, r->head)) {
                return false;
            }
            /* Records lost from the dropped sector are no longer counted. */
            if (r->count > hist_ring_capacity(r)) {
                r->count = hist_ring_capacity(r);
            }
            return true;
        }
        if (!slot_read(r, r->head, &rec)) {
            return false;
        }
        if (record_erased(&rec)) {
            return true;
        }
        /* Torn or stale slot inside the current sector: skip it. */
        r->head = (r->head + 1U) % r->slots;
        guard++;
    }
    return false;
}

hist_status_t hist_ring_append(hist_ring_t *r, hist_record_t *rec)
{
    hist_status_t st = HIST_OK;

    if ((r == NULL) || (rec == NULL) || !r->mounted) {
        st = HIST_ERR_ARG;
    } else if (!prepare_head(r)) {
        st = HIST_ERR_FLASH;
    } else {
        rec->seq = r->next_seq;
        rec->reserved0 = 0xFFU;
        rec->reserved1 = 0xFFFFU;
        rec->crc = hist_crc16((const uint8_t *)rec, CRC_SPAN);
        if (r->flash.write(r->flash.ctx, r->head * REC_SIZE, rec, REC_SIZE) != 0) {
            st = HIST_ERR_FLASH;
        } else {
            r->next_seq++;
            r->head = (r->head + 1U) % r->slots;
            if (r->count < hist_ring_capacity(r)) {
                r->count++;
            }
        }
    }
    return st;
}

uint32_t hist_ring_foreach_newest(const hist_ring_t *r,
                                  bool (*cb)(const hist_record_t *rec, void *user), void *user)
{
    uint32_t visited = 0U;

    if ((r != NULL) && (cb != NULL) && r->mounted && (r->next_seq > 1U)) {
        uint32_t slot = r->head;
        uint32_t expect = r->next_seq - 1U;
        hist_record_t rec;

        for (uint32_t i = 0U; i < r->slots; i++) {
            slot = (slot == 0U) ? (r->slots - 1U) : (slot - 1U);
            if (!slot_read(r, slot, &rec)) {
                break;
            }
            if (!record_valid(&rec)) {
                continue; /* torn slot or erased spare sector */
            }
            if (rec.seq > expect) {
                break; /* wrapped into a region older than what we've seen */
            }
            expect = rec.seq;
            visited++;
            if (!cb(&rec, user)) {
                break;
            }
            if (expect == 0U) {
                break;
            }
            expect--;
        }
    }
    return visited;
}
