/**
 * @file captive_dns.h
 * @brief Builds DNS replies that point every A query at the provisioning AP.
 *
 * Phones detect a captive portal by resolving a vendor host name and fetching
 * a page from it. Answering every A query with the access point address sends
 * that probe to our HTTP server, which redirects to the setup page.
 *
 * Pure logic: parses a raw DNS query and writes the reply into a caller buffer.
 */
#ifndef CAPTIVE_DNS_H
#define CAPTIVE_DNS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CAPTIVE_DNS_TTL_S 60U

/**
 * @brief Build a reply for @p query.
 *
 * Standard queries with one question get a response. For QTYPE A / QCLASS IN
 * the answer section holds one A record with @p ipv4 (network byte order as
 * four octets a.b.c.d in @p ipv4[0..3]). Other types get an empty NOERROR
 * answer so clients fall back to IPv4.
 *
 * @return reply length, or 0 if the packet is malformed, not a query, or the
 *         reply does not fit in @p out_cap (drop it).
 */
size_t captive_dns_build_reply(const uint8_t *query, size_t qlen, const uint8_t ipv4[4],
                               uint8_t *out, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* CAPTIVE_DNS_H */
