/**
 * @file settings.h
 * @brief Persistent user settings (thresholds, periods, time zone, OTA URL, API token).
 *
 * settings_defaults() and settings_validate() are pure and host tested.
 * settings_load() / settings_save() persist a versioned blob in NVS.
 */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "watering.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SETTINGS_VERSION   2U
#define SETTINGS_TZ_LEN    48U
#define SETTINGS_HOST_LEN  32U
#define SETTINGS_URL_LEN   160U
#define SETTINGS_TOKEN_LEN 33U /* 32 hex chars + NUL */

typedef struct {
    uint32_t version;
    pot_config_t pot[WATERING_MAX_POTS];
    uint16_t sample_period_s; /**< sensor read interval when idle */
    uint16_t log_period_s;    /**< history record interval */
    char tz[SETTINGS_TZ_LEN];
    char hostname[SETTINGS_HOST_LEN];
    char ota_url[SETTINGS_URL_LEN];
    char api_token[SETTINGS_TOKEN_LEN];
} app_settings_t;

/** Factory defaults (empty token: generated on first boot). */
void settings_defaults(app_settings_t *s);

/**
 * @brief Check every field.
 * @param why optional buffer receiving the first problem found
 * @return true if the settings may be applied
 */
bool settings_validate(const app_settings_t *s, char *why, size_t why_len);

/** True if @p token is exactly 32 lowercase hex characters. */
bool settings_token_well_formed(const char *token);

/** Constant time comparison of two NUL terminated tokens. */
bool settings_token_equal(const char *a, const char *b);

#ifndef SETTINGS_HOST_TEST
/** Load from NVS; falls back to defaults if missing, old or invalid. */
void settings_load(app_settings_t *s);
/** Validate and store in NVS. @return false if invalid or the write failed. */
bool settings_save(const app_settings_t *s);

/** Load from NVS into the process wide copy. Call once at boot. */
void settings_init(void);
/** Copy of the active settings (thread safe). */
void settings_get(app_settings_t *out);
/**
 * @brief Validate, persist and activate new settings (thread safe).
 * The caller notifies the control task (CTRL_CMD_RELOAD_SETTINGS).
 */
bool settings_apply(const app_settings_t *in, char *why, size_t why_len);
#endif

#ifdef __cplusplus
}
#endif

#endif /* SETTINGS_H */
