/**
 * @file calib.h
 * @brief Per pot two point calibration stored in NVS (thread safe).
 */
#ifndef CALIB_H
#define CALIB_H

#include <stdbool.h>
#include <stdint.h>

#include "calib_math.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Load all pots from NVS; uncalibrated pots get calib_default(). */
esp_err_t calib_store_init(void);

/** Current calibration of @p pot (defaults if out of range). */
calib_point_t calib_get(uint8_t pot);

/** True if the pot has been calibrated by the user (not defaults). */
bool calib_is_user_set(uint8_t pot);

/**
 * @brief Replace one reference point with a captured reading.
 * @param dry true for the dry air point, false for the saturated soil point
 * @return ESP_ERR_INVALID_STATE if the resulting pair fails calib_validate()
 *         (nothing is stored in that case)
 */
esp_err_t calib_capture(uint8_t pot, bool dry, uint16_t mv);

/** Set both points at once (API / factory). */
esp_err_t calib_set(uint8_t pot, const calib_point_t *cal);

#ifdef __cplusplus
}
#endif

#endif /* CALIB_H */
