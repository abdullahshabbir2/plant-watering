/**
 * @file web_server.h
 * @brief Dashboard and JSON API on esp_http_server.
 *
 * Read endpoints are open on the LAN. Endpoints that change anything need
 * "Authorization: Bearer <api token>" (token generated on first boot,
 * printed on the serial console and shown once after provisioning).
 *
 *   GET  /                    dashboard (web/index.html, Chart.js embedded)
 *   GET  /api/status          live state of pots, pump, reservoir, Wi-Fi, OTA
 *   GET  /api/history?hours=N records newest first (compact arrays)
 *   GET  /api/config          settings (token omitted)
 *   POST /api/config          partial update, validated, persisted
 *   POST /api/calibrate       {"pot":1,"point":"dry"|"wet"}
 *   POST /api/water           {"pot":1,"seconds":5} manual burst (still limited)
 *   POST /api/fault/clear     clear a latched pump watchdog fault
 *   POST /api/ota             {"url":"https://..."} (defaults to the configured URL)
 *   GET  /api/health          "ok" for uptime monitors
 */
#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t web_server_start(void);
httpd_handle_t web_server_handle(void);

#ifdef __cplusplus
}
#endif

#endif /* WEB_SERVER_H */
