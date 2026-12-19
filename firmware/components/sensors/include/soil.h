/**
 * @file soil.h
 * @brief Capacitive soil probes on ADC1 with a power gated supply, plus the reservoir float.
 */
#ifndef SOIL_H
#define SOIL_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SOIL_PROBES 3U

/** Configure ADC1, calibration scheme, load switch and float input. */
esp_err_t soil_init(void);

/**
 * @brief Power the probes, wait for them to settle, take CONFIG_PW_SENSOR_SAMPLES
 *        readings per probe, return the median of each in millivolts, power off.
 *
 * ADC1 only: ADC2 is unusable while Wi-Fi is active on the ESP32.
 */
esp_err_t soil_read_all(uint16_t mv_out[SOIL_PROBES]);

/** Raw (not debounced) reservoir state: true while there is water. */
bool soil_reservoir_has_water(void);

#ifdef __cplusplus
}
#endif

#endif /* SOIL_H */
