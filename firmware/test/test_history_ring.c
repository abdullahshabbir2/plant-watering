#include "unity.h"
#include "history_ring.h"

#include <string.h>

#define SECTOR  4096U
#define SECTORS 4U
#define SIZE    (SECTOR * SECTORS)

/* RAM backed NOR flash: writes can only clear bits, erase sets 0xFF. */
static uint8_t mem[SIZE];
static int fail_write_after = -1; /* simulate power loss: tear the Nth write */
static int writes;

static int f_read(void *ctx, uint32_t off, void *buf, size_t len)
{
    (void)ctx;
    if (off + len > SIZE)
        return -1;
    memcpy(buf, &mem[off], len);
    return 0;
}

static int f_write(void *ctx, uint32_t off, const void *buf, size_t len)
{
    (void)ctx;
    if (off + len > SIZE)
        return -1;
    const uint8_t *b = buf;
    size_t n = len;
    if (fail_write_after >= 0 && writes == fail_write_after) {
        n = len / 2; /* torn write */
    }
    for (size_t i = 0; i < n; i++) {
        mem[off + i] &= b[i];
    }
    writes++;
    return (n == len) ? 0 : -1;
}

static int f_erase(void *ctx, uint32_t off, size_t len)
{
    (void)ctx;
    if ((off % SECTOR) || (len % SECTOR) || off + len > SIZE)
        return -1;
    memset(&mem[off], 0xFF, len);
    return 0;
}

static const hist_flash_t FLASH = {
    .read = f_read,
    .write = f_write,
    .erase = f_erase,
    .ctx = NULL,
    .size = SIZE,
    .sector_size = SECTOR,
};

static hist_ring_t ring;

void setUp(void)
{
    memset(mem, 0x00, sizeof(mem)); /* garbage, not erased */
    fail_write_after = -1;
    writes = 0;
}
void tearDown(void)
{
}

static hist_record_t make(uint32_t ts)
{
    hist_record_t r;
    memset(&r, 0, sizeof(r));
    r.ts = ts;
    r.moisture[0] = (uint8_t)(ts % 101);
    r.water_ml[1] = (uint16_t)ts;
    return r;
}

typedef struct {
    uint32_t n;
    uint32_t first_ts;
    uint32_t last_ts;
    int ordered;
    uint32_t prev_seq;
    uint32_t stop_after;
} walk_t;

static bool walker(const hist_record_t *rec, void *user)
{
    walk_t *w = user;
    if (w->n == 0) {
        w->first_ts = rec->ts;
        w->ordered = 1;
    } else if (rec->seq >= w->prev_seq) {
        w->ordered = 0;
    }
    w->prev_seq = rec->seq;
    w->last_ts = rec->ts;
    w->n++;
    return (w->stop_after == 0) || (w->n < w->stop_after);
}

static void test_crc_reference_value(void)
{
    /* CRC-16/CCITT-FALSE check value for "123456789" is 0x29B1 */
    TEST_ASSERT_EQUAL_HEX16(0x29B1, hist_crc16((const uint8_t *)"123456789", 9));
}

static void test_mount_on_garbage_formats(void)
{
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_mount(&ring, &FLASH));
    TEST_ASSERT_EQUAL_UINT32(0, ring.count);
    TEST_ASSERT_EQUAL_UINT32(128 * 3, hist_ring_capacity(&ring));
    walk_t w = {0};
    TEST_ASSERT_EQUAL_UINT32(0, hist_ring_foreach_newest(&ring, walker, &w));
}

static void test_append_and_read_back_newest_first(void)
{
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_mount(&ring, &FLASH));
    for (uint32_t i = 1; i <= 10; i++) {
        hist_record_t r = make(i);
        TEST_ASSERT_EQUAL(HIST_OK, hist_ring_append(&ring, &r));
    }
    walk_t w = {0};
    TEST_ASSERT_EQUAL_UINT32(10, hist_ring_foreach_newest(&ring, walker, &w));
    TEST_ASSERT_EQUAL_UINT32(10, w.first_ts);
    TEST_ASSERT_EQUAL_UINT32(1, w.last_ts);
    TEST_ASSERT_TRUE(w.ordered);
}

static void test_early_stop(void)
{
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_mount(&ring, &FLASH));
    for (uint32_t i = 1; i <= 50; i++) {
        hist_record_t r = make(i);
        TEST_ASSERT_EQUAL(HIST_OK, hist_ring_append(&ring, &r));
    }
    walk_t w = {.stop_after = 5};
    TEST_ASSERT_EQUAL_UINT32(5, hist_ring_foreach_newest(&ring, walker, &w));
    TEST_ASSERT_EQUAL_UINT32(46, w.last_ts);
}

static void test_wraparound_keeps_newest(void)
{
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_mount(&ring, &FLASH));
    const uint32_t total = 128 * 10 + 37; /* wraps more than twice */
    for (uint32_t i = 1; i <= total; i++) {
        hist_record_t r = make(i);
        TEST_ASSERT_EQUAL(HIST_OK, hist_ring_append(&ring, &r));
    }
    walk_t w = {0};
    uint32_t n = hist_ring_foreach_newest(&ring, walker, &w);
    TEST_ASSERT_TRUE(n >= hist_ring_capacity(&ring));
    TEST_ASSERT_TRUE(n <= 128 * 4);
    TEST_ASSERT_EQUAL_UINT32(total, w.first_ts);
    TEST_ASSERT_EQUAL_UINT32(total - n + 1, w.last_ts); /* contiguous */
    TEST_ASSERT_TRUE(w.ordered);
}

static void test_remount_continues_sequence(void)
{
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_mount(&ring, &FLASH));
    for (uint32_t i = 1; i <= 300; i++) {
        hist_record_t r = make(i);
        TEST_ASSERT_EQUAL(HIST_OK, hist_ring_append(&ring, &r));
    }
    hist_ring_t again;
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_mount(&again, &FLASH));
    TEST_ASSERT_EQUAL_UINT32(301, again.next_seq);
    TEST_ASSERT_EQUAL_UINT32(300, again.count);
    hist_record_t r = make(301);
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_append(&again, &r));
    walk_t w = {0};
    TEST_ASSERT_EQUAL_UINT32(301, hist_ring_foreach_newest(&again, walker, &w));
    TEST_ASSERT_EQUAL_UINT32(301, w.first_ts);
    TEST_ASSERT_TRUE(w.ordered);
}

static void test_torn_write_is_skipped_after_power_loss(void)
{
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_mount(&ring, &FLASH));
    for (uint32_t i = 1; i <= 20; i++) {
        hist_record_t r = make(i);
        TEST_ASSERT_EQUAL(HIST_OK, hist_ring_append(&ring, &r));
    }
    fail_write_after = writes; /* next write is torn */
    hist_record_t torn = make(21);
    TEST_ASSERT_EQUAL(HIST_ERR_FLASH, hist_ring_append(&ring, &torn));
    fail_write_after = -1;

    /* "Reboot": mount again and keep logging. */
    hist_ring_t again;
    TEST_ASSERT_EQUAL(HIST_OK, hist_ring_mount(&again, &FLASH));
    TEST_ASSERT_EQUAL_UINT32(20, again.count);
    for (uint32_t i = 22; i <= 25; i++) {
        hist_record_t r = make(i);
        TEST_ASSERT_EQUAL(HIST_OK, hist_ring_append(&again, &r));
    }
    walk_t w = {0};
    TEST_ASSERT_EQUAL_UINT32(24, hist_ring_foreach_newest(&again, walker, &w));
    TEST_ASSERT_EQUAL_UINT32(25, w.first_ts);
    TEST_ASSERT_EQUAL_UINT32(1, w.last_ts);
    TEST_ASSERT_TRUE(w.ordered);
}

static void test_bad_geometry_rejected(void)
{
    hist_flash_t bad = FLASH;
    bad.sector_size = 1000; /* not a multiple of 32 */
    TEST_ASSERT_EQUAL(HIST_ERR_ARG, hist_ring_mount(&ring, &bad));
    bad = FLASH;
    bad.size = SECTOR; /* need at least two sectors */
    TEST_ASSERT_EQUAL(HIST_ERR_ARG, hist_ring_mount(&ring, &bad));
    TEST_ASSERT_EQUAL(HIST_ERR_ARG, hist_ring_mount(NULL, &FLASH));
    hist_record_t r = make(1);
    memset(&ring, 0, sizeof(ring));
    TEST_ASSERT_EQUAL(HIST_ERR_ARG, hist_ring_append(&ring, &r)); /* not mounted */
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc_reference_value);
    RUN_TEST(test_mount_on_garbage_formats);
    RUN_TEST(test_append_and_read_back_newest_first);
    RUN_TEST(test_early_stop);
    RUN_TEST(test_wraparound_keeps_newest);
    RUN_TEST(test_remount_continues_sequence);
    RUN_TEST(test_torn_write_is_skipped_after_power_loss);
    RUN_TEST(test_bad_geometry_rejected);
    return UNITY_END();
}
