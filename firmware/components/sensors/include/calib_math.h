/**
 * @file calib_math.h
 * @brief Two point calibration of capacitive soil moisture sensors.
 *
 * A capacitive v2 probe outputs a higher voltage in dry air and a lower
 * voltage in saturated soil. Each pot stores the two reference voltages
 * (dry air and saturated soil) and readings are mapped linearly to 0..100 %.
 *
 * Platform independent; unit tested on the host.
 */
#ifndef CALIB_MATH_H
#define CALIB_MATH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Minimum dry to wet span. Smaller spans mean a bad probe or bad capture. */
#define CALIB_MIN_SPAN_MV 300U
/** Below this the probe output is shorted or the probe is unpowered. */
#define CALIB_SENSOR_MIN_MV 100U
/** Above this the signal line is floating (probe unplugged, pulled high). */
#define CALIB_SENSOR_MAX_MV 3000U
/** Readings may exceed the calibrated band by this share of the span (percent). */
#define CALIB_MARGIN_PCT 20U

/** Calibration for one pot. */
typedef struct {
    uint16_t dry_mv; /**< probe output in dry air */
    uint16_t wet_mv; /**< probe output in saturated soil */
} calib_point_t;

/** Result codes. */
typedef enum {
    CALIB_OK = 0,     /**< value valid */
    CALIB_ERR_NULL,   /**< NULL argument */
    CALIB_ERR_SPAN,   /**< dry/wet points too close or inverted */
    CALIB_ERR_LIMITS, /**< reference outside the electrical limits */
    CALIB_ERR_RANGE,  /**< reading outside the plausible band: alert */
} calib_status_t;

/** Factory default used until a pot is calibrated (typical v2 probe at 3.3 V). */
calib_point_t calib_default(void);

/** Check that a calibration pair is usable. */
calib_status_t calib_validate(const calib_point_t *cal);

/**
 * @brief Map a reading in millivolts to 0..100 % moisture.
 *
 * Readings inside the margin around the calibrated band are clamped to
 * 0 or 100. Readings beyond it, or outside the electrical limits, return
 * CALIB_ERR_RANGE and the caller raises a sensor alert.
 */
calib_status_t calib_to_percent(const calib_point_t *cal, uint16_t mv, uint8_t *pct_out);

/** Human readable name for a status code (never NULL). */
const char *calib_status_str(calib_status_t status);

#ifdef __cplusplus
}
#endif

#endif /* CALIB_MATH_H */
