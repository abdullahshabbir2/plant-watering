/**
 * @file dns_server.h
 * @brief UDP port 53 responder task for the provisioning captive portal.
 */
#ifndef DNS_SERVER_H
#define DNS_SERVER_H

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start answering every A query with @p ipv4 (a.b.c.d octets). */
esp_err_t dns_server_start(const uint8_t ipv4[4]);
/** Stop the task and close the socket. */
void dns_server_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* DNS_SERVER_H */
