/**
 * @file http_util.h
 * @brief Small HTTP helpers: URL decoding and form field lookup (pure, host tested).
 */
#ifndef HTTP_UTIL_H
#define HTTP_UTIL_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Decode application/x-www-form-urlencoded text ('+' and %XX).
 * @return decoded length, or (size_t)-1 on a bad escape, an embedded NUL or
 *         if the output (plus terminator) does not fit.
 */
size_t http_url_decode(const char *in, size_t in_len, char *out, size_t out_cap);

/**
 * @brief Find @p key in a form body (k1=v1&k2=v2) and decode its value.
 * @return false if the key is missing or its value cannot be decoded.
 */
bool http_form_get(const char *body, const char *key, char *out, size_t out_cap);

/** Escape a string for safe insertion into HTML text or attribute values. */
size_t http_html_escape(const char *in, char *out, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* HTTP_UTIL_H */
