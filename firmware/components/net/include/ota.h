/**
 * @file ota.h
 * @brief HTTPS OTA (esp_https_ota) into the inactive slot, with rollback.
 *
 * A freshly flashed image boots in PENDING_VERIFY state. main.c runs a health
 * window (control loop alive, sensors reading, Wi-Fi up if configured) and
 * calls ota_confirm(). If it is not confirmed, the bootloader rolls back to
 * the previous slot on the next reset.
 */
#ifndef OTA_H
#define OTA_H

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Log the running slot and whether it awaits verification. @return true if pending. */
bool ota_boot_check(void);

/** Health verdict for a pending image: valid -> keep, invalid -> roll back and reboot. */
void ota_confirm(bool healthy);

/**
 * @brief Download and install @p url (https only) in a background task.
 * The pump is inhibited for the whole update. Reboots on success.
 */
esp_err_t ota_start(const char *url);

bool ota_in_progress(void);

#ifdef __cplusplus
}
#endif

#endif /* OTA_H */
