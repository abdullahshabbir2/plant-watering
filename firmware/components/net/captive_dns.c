/**
 * @file captive_dns.c
 * @brief Minimal DNS responder logic for the captive portal (RFC 1035 subset).
 */
#include "captive_dns.h"

#include <stdbool.h>
#include <string.h>

#define DNS_HDR_LEN   12U
#define DNS_FLAG_QR   0x8000U
#define DNS_FLAG_AA   0x0400U
#define DNS_FLAG_RD   0x0100U
#define DNS_OPCODE(f) (((f) >> 11) & 0x0FU)
#define DNS_TYPE_A    1U
#define DNS_CLASS_IN  1U
#define DNS_MAX_LABEL 63U
#define DNS_MAX_NAME  255U
#define ANSWER_LEN    16U /* ptr(2) type(2) class(2) ttl(4) rdlen(2) rdata(4) */

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFU);
}

/* Length of the uncompressed QNAME at q, or 0 if invalid. */
static size_t qname_len(const uint8_t *q, size_t avail)
{
    size_t i = 0U;
    size_t total = 0U;
    size_t result = 0U;

    while (i < avail) {
        const uint8_t l = q[i];
        if (l == 0U) {
            result = i + 1U;
            break;
        }
        if ((l > DNS_MAX_LABEL) || ((l & 0xC0U) != 0U)) {
            break; /* compression pointers are not valid in a question */
        }
        total += (size_t)l + 1U;
        if (total > DNS_MAX_NAME) {
            break;
        }
        i += (size_t)l + 1U;
    }
    return result;
}

size_t captive_dns_build_reply(const uint8_t *query, size_t qlen, const uint8_t ipv4[4],
                               uint8_t *out, size_t out_cap)
{
    size_t reply_len = 0U;

    if ((query == NULL) || (ipv4 == NULL) || (out == NULL) || (qlen < (DNS_HDR_LEN + 5U))) {
        return 0U;
    }
    const uint16_t flags = rd16(&query[2]);
    const uint16_t qdcount = rd16(&query[4]);
    if (((flags & DNS_FLAG_QR) != 0U) || (DNS_OPCODE(flags) != 0U) || (qdcount != 1U)) {
        return 0U;
    }
    const size_t nlen = qname_len(&query[DNS_HDR_LEN], qlen - DNS_HDR_LEN);
    if ((nlen == 0U) || ((DNS_HDR_LEN + nlen + 4U) > qlen)) {
        return 0U;
    }
    const size_t q_end = DNS_HDR_LEN + nlen + 4U;
    const uint16_t qtype = rd16(&query[DNS_HDR_LEN + nlen]);
    const uint16_t qclass = rd16(&query[DNS_HDR_LEN + nlen + 2U]);
    const bool answer = (qtype == DNS_TYPE_A) && (qclass == DNS_CLASS_IN);

    reply_len = q_end + (answer ? ANSWER_LEN : 0U);
    if (reply_len > out_cap) {
        return 0U;
    }

    /* Header + question copied verbatim (EDNS and other additional records dropped). */
    (void)memcpy(out, query, q_end);
    wr16(&out[2], (uint16_t)(DNS_FLAG_QR | DNS_FLAG_AA | (flags & DNS_FLAG_RD)));
    wr16(&out[4], 1U);
    wr16(&out[6], answer ? 1U : 0U);
    wr16(&out[8], 0U);
    wr16(&out[10], 0U);

    if (answer) {
        uint8_t *a = &out[q_end];
        wr16(&a[0], 0xC00CU); /* pointer to the name at offset 12 */
        wr16(&a[2], DNS_TYPE_A);
        wr16(&a[4], DNS_CLASS_IN);
        wr16(&a[6], 0U);
        wr16(&a[8], (uint16_t)CAPTIVE_DNS_TTL_S);
        wr16(&a[10], 4U);
        (void)memcpy(&a[12], ipv4, 4U);
    }
    return reply_len;
}
