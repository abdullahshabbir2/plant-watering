/**
 * @file median.c
 * @brief Insertion-sort median for small ADC windows.
 */
#include "median.h"

uint16_t median_u16(uint16_t *buf, size_t n)
{
    uint16_t result = 0U;

    if ((buf != NULL) && (n > 0U) && (n <= MEDIAN_MAX_WINDOW)) {
        for (size_t i = 1U; i < n; i++) {
            const uint16_t key = buf[i];
            size_t j = i;
            while ((j > 0U) && (buf[j - 1U] > key)) {
                buf[j] = buf[j - 1U];
                j--;
            }
            buf[j] = key;
        }
        result = buf[(n - 1U) / 2U];
    }
    return result;
}
