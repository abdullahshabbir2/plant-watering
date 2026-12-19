/**
 * @file median.h
 * @brief Small-window median filter used to reject ADC spikes.
 *
 * Platform independent; unit tested on the host.
 */
#ifndef MEDIAN_H
#define MEDIAN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Largest window accepted by median_u16(). */
#define MEDIAN_MAX_WINDOW 32U

/**
 * @brief Return the median of @p n samples.
 *
 * The buffer is sorted in place (insertion sort, O(n^2), fine for n <= 32).
 * For an even @p n the lower of the two middle values is returned so the
 * result is always one of the input samples.
 *
 * @param buf samples, modified in place
 * @param n   number of samples, 1..MEDIAN_MAX_WINDOW
 * @return median, or 0 if @p buf is NULL or @p n is out of range
 */
uint16_t median_u16(uint16_t *buf, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* MEDIAN_H */
