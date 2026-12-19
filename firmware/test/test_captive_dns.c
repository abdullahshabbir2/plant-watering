#include "unity.h"
#include "captive_dns.h"

#include <string.h>

static const uint8_t IP[4] = {192, 168, 4, 1};

/* "connectivitycheck.gstatic.com" A IN, id 0x1234, RD set */
static size_t build_query(uint8_t *q, uint16_t qtype, uint16_t flags)
{
    static const char *labels[] = {"connectivitycheck", "gstatic", "com"};
    size_t n = 0;
    q[n++] = 0x12;
    q[n++] = 0x34;
    q[n++] = (uint8_t)(flags >> 8);
    q[n++] = (uint8_t)flags;
    q[n++] = 0;
    q[n++] = 1; /* qdcount */
    memset(&q[n], 0, 6);
    n += 6;
    for (int i = 0; i < 3; i++) {
        size_t l = strlen(labels[i]);
        q[n++] = (uint8_t)l;
        memcpy(&q[n], labels[i], l);
        n += l;
    }
    q[n++] = 0;
    q[n++] = (uint8_t)(qtype >> 8);
    q[n++] = (uint8_t)qtype;
    q[n++] = 0;
    q[n++] = 1; /* IN */
    return n;
}

void setUp(void)
{
}
void tearDown(void)
{
}

static void test_a_query_gets_ap_address(void)
{
    uint8_t q[128], r[256];
    size_t ql = build_query(q, 1, 0x0100);
    size_t rl = captive_dns_build_reply(q, ql, IP, r, sizeof(r));
    TEST_ASSERT_EQUAL_size_t(ql + 16, rl);
    TEST_ASSERT_EQUAL_HEX8(0x12, r[0]);
    TEST_ASSERT_EQUAL_HEX8(0x34, r[1]);
    TEST_ASSERT_EQUAL_HEX8(0x85, r[2]); /* QR | AA | RD */
    TEST_ASSERT_EQUAL_HEX8(0x00, r[3]); /* NOERROR */
    TEST_ASSERT_EQUAL_HEX8(1, r[7]);    /* ancount */
    TEST_ASSERT_EQUAL_HEX8(0xC0, r[ql]);
    TEST_ASSERT_EQUAL_HEX8(0x0C, r[ql + 1]);
    TEST_ASSERT_EQUAL_MEMORY(IP, &r[ql + 12], 4);
}

static void test_aaaa_query_gets_empty_answer(void)
{
    uint8_t q[128], r[256];
    size_t ql = build_query(q, 28, 0x0100);
    size_t rl = captive_dns_build_reply(q, ql, IP, r, sizeof(r));
    TEST_ASSERT_EQUAL_size_t(ql, rl);
    TEST_ASSERT_EQUAL_HEX8(0, r[7]);
}

static void test_edns_additional_records_are_dropped(void)
{
    uint8_t q[160], r[256];
    size_t ql = build_query(q, 1, 0x0100);
    q[11] = 1; /* arcount = 1 */
    const uint8_t opt[] = {0, 0, 41, 0x10, 0, 0, 0, 0, 0, 0, 0};
    memcpy(&q[ql], opt, sizeof(opt));
    size_t rl = captive_dns_build_reply(q, ql + sizeof(opt), IP, r, sizeof(r));
    TEST_ASSERT_EQUAL_size_t(ql + 16, rl);
    TEST_ASSERT_EQUAL_HEX8(0, r[11]);
}

static void test_malformed_packets_are_dropped(void)
{
    uint8_t q[128], r[256];
    size_t ql = build_query(q, 1, 0x0100);
    TEST_ASSERT_EQUAL_size_t(0, captive_dns_build_reply(q, 10, IP, r, sizeof(r)));
    TEST_ASSERT_EQUAL_size_t(0, captive_dns_build_reply(q, ql - 3, IP, r, sizeof(r)));
    TEST_ASSERT_EQUAL_size_t(0, captive_dns_build_reply(q, ql, IP, r, ql)); /* no room */

    uint8_t resp[128];
    size_t rl = build_query(resp, 1, 0x8100); /* already a response */
    TEST_ASSERT_EQUAL_size_t(0, captive_dns_build_reply(resp, rl, IP, r, sizeof(r)));

    uint8_t two[128];
    size_t tl = build_query(two, 1, 0x0100);
    two[5] = 2; /* qdcount 2 */
    TEST_ASSERT_EQUAL_size_t(0, captive_dns_build_reply(two, tl, IP, r, sizeof(r)));

    uint8_t ptr[128];
    size_t pl = build_query(ptr, 1, 0x0100);
    ptr[12] = 0xC0; /* compression pointer in the question */
    TEST_ASSERT_EQUAL_size_t(0, captive_dns_build_reply(ptr, pl, IP, r, sizeof(r)));

    uint8_t loop[64];
    memset(loop, 0, sizeof(loop));
    loop[5] = 1;
    memset(&loop[12], 5, sizeof(loop) - 12); /* labels never terminate */
    TEST_ASSERT_EQUAL_size_t(0, captive_dns_build_reply(loop, sizeof(loop), IP, r, sizeof(r)));
    TEST_ASSERT_EQUAL_size_t(0, captive_dns_build_reply(NULL, 40, IP, r, sizeof(r)));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_query_gets_ap_address);
    RUN_TEST(test_aaaa_query_gets_empty_answer);
    RUN_TEST(test_edns_additional_records_are_dropped);
    RUN_TEST(test_malformed_packets_are_dropped);
    return UNITY_END();
}
