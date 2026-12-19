/**
 * @file calib_math.c
 * @brief Two point calibration math (no hardware dependencies).
 */
#include "calib_math.h"

#include <stddef.h>

calib_point_t calib_default(void)
{
    const calib_point_t cal = {.dry_mv = 2450U, .wet_mv = 1150U};
    return cal;
}

calib_status_t calib_validate(const calib_point_t *cal)
{
    calib_status_t status = CALIB_OK;

    if (cal == NULL) {
        status = CALIB_ERR_NULL;
    } else if ((cal->dry_mv > CALIB_SENSOR_MAX_MV) || (cal->wet_mv < CALIB_SENSOR_MIN_MV)) {
        status = CALIB_ERR_LIMITS;
    } else if ((cal->dry_mv <= cal->wet_mv) ||
               ((uint32_t)cal->dry_mv - (uint32_t)cal->wet_mv < CALIB_MIN_SPAN_MV)) {
        status = CALIB_ERR_SPAN;
    } else {
        status = CALIB_OK;
    }
    return status;
}

calib_status_t calib_to_percent(const calib_point_t *cal, uint16_t mv, uint8_t *pct_out)
{
    calib_status_t status = calib_validate(cal);

    if (pct_out == NULL) {
        status = CALIB_ERR_NULL;
    }
    if (status == CALIB_OK) {
        const int32_t dry = (int32_t)cal->dry_mv;
        const int32_t wet = (int32_t)cal->wet_mv;
        const int32_t span = dry - wet;
        const int32_t margin = (span * (int32_t)CALIB_MARGIN_PCT) / 100;
        const int32_t v = (int32_t)mv;

        if ((mv < CALIB_SENSOR_MIN_MV) || (mv > CALIB_SENSOR_MAX_MV) || (v > (dry + margin)) ||
            (v < (wet - margin))) {
            status = CALIB_ERR_RANGE;
        } else {
            /* Rounded integer division, then clamp into 0..100. */
            int32_t pct = (((dry - v) * 100) + (span / 2)) / span;
            if (pct < 0) {
                pct = 0;
            } else if (pct > 100) {
                pct = 100;
            } else {
                /* in range */
            }
            *pct_out = (uint8_t)pct;
        }
    }
    return status;
}

const char *calib_status_str(calib_status_t status)
{
    const char *s;
    switch (status) {
        case CALIB_OK:
            s = "ok";
            break;
        case CALIB_ERR_NULL:
            s = "null argument";
            break;
        case CALIB_ERR_SPAN:
            s = "dry/wet span too small";
            break;
        case CALIB_ERR_LIMITS:
            s = "reference outside sensor limits";
            break;
        case CALIB_ERR_RANGE:
            s = "reading out of range";
            break;
        default:
            s = "unknown";
            break;
    }
    return s;
}
