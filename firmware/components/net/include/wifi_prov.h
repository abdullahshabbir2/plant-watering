/**
 * @file wifi_prov.h
 * @brief Wi-Fi station with captive portal provisioning and SNTP.
 *
 * - No stored credentials: open SoftAP "PlantWater-XXXX" + captive DNS +
 *   setup page at http://192.168.4.1/setup.
 * - Stored credentials: station mode with exponential reconnect backoff.
 *   If the network is unreachable for 2 minutes after boot the portal is
 *   also opened (AP+STA) so the user can fix the credentials, while the
 *   station keeps retrying in the background.
 */
#ifndef WIFI_PROV_H
#define WIFI_PROV_H

#include <stdbool.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start Wi-Fi (station or portal). Needs esp_netif and the default event loop. */
esp_err_t wifi_prov_start(const char *hostname, const char *tz);

/** Register /setup handlers and the captive redirect on the shared HTTP server. */
esp_err_t wifi_prov_register_http(httpd_handle_t server);

bool wifi_prov_has_credentials(void);
/** Erase stored credentials (setup button). */
esp_err_t wifi_prov_forget(void);
bool wifi_prov_portal_active(void);

#ifdef __cplusplus
}
#endif

#endif /* WIFI_PROV_H */
