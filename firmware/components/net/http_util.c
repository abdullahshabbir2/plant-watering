/**
 * @file http_util.c
 * @brief URL decoding, form parsing and HTML escaping.
 */
#include "http_util.h"

#include <stdint.h>
#include <string.h>

#define DECODE_ERROR ((size_t) - 1)

static int hex_val(char c)
{
    const uint32_t u = (uint32_t)(uint8_t)c;
    int v = -1;
    if ((u >= 0x30U) && (u <= 0x39U)) { /* '0'..'9' */
        const uint32_t d = u - 0x30U;
        v = (int)d;
    } else if ((u >= 0x61U) && (u <= 0x66U)) { /* 'a'..'f' */
        const uint32_t d = (u - 0x61U) + 10U;
        v = (int)d;
    } else if ((u >= 0x41U) && (u <= 0x46U)) { /* 'A'..'F' */
        const uint32_t d = (u - 0x41U) + 10U;
        v = (int)d;
    } else {
        v = -1;
    }
    return v;
}

size_t http_url_decode(const char *in, size_t in_len, char *out, size_t out_cap)
{
    size_t o = 0U;
    size_t i = 0U;

    if ((in == NULL) || (out == NULL) || (out_cap == 0U)) {
        return DECODE_ERROR;
    }
    while (i < in_len) {
        char c = in[i];
        if (c == '+') {
            c = ' ';
            i++;
        } else if (c == '%') {
            if ((i + 2U) >= in_len) {
                return DECODE_ERROR;
            }
            const int hi = hex_val(in[i + 1U]);
            const int lo = hex_val(in[i + 2U]);
            if ((hi < 0) || (lo < 0)) {
                return DECODE_ERROR;
            }
            const uint32_t byte = ((uint32_t)hi * 16U) + (uint32_t)lo;
            c = (char)byte;
            if (c == '\0') {
                return DECODE_ERROR;
            }
            i += 3U;
        } else {
            i++;
        }
        if ((o + 1U) >= out_cap) {
            return DECODE_ERROR;
        }
        out[o] = c;
        o++;
    }
    out[o] = '\0';
    return o;
}

bool http_form_get(const char *body, const char *key, char *out, size_t out_cap)
{
    bool found = false;

    if ((body == NULL) || (key == NULL) || (out == NULL)) {
        return false;
    }
    const size_t klen = strlen(key);
    size_t pos = 0U;
    while (body[pos] != '\0') {
        const char *p = &body[pos];
        size_t seg = 0U;
        while ((p[seg] != '\0') && (p[seg] != '&')) {
            seg++;
        }
        if ((seg > klen) && (strncmp(p, key, klen) == 0) && (p[klen] == '=')) {
            found = http_url_decode(&p[klen + 1U], seg - klen - 1U, out, out_cap) != DECODE_ERROR;
            break;
        }
        if ((seg == klen) && (strncmp(p, key, klen) == 0)) {
            /* "key" with no '=' : empty value */
            out[0] = '\0';
            found = (out_cap > 0U);
            break;
        }
        pos += seg;
        if (body[pos] == '&') {
            pos++;
        }
    }
    return found;
}

size_t http_html_escape(const char *in, char *out, size_t out_cap)
{
    size_t o = 0U;
    if ((in == NULL) || (out == NULL) || (out_cap == 0U)) {
        return 0U;
    }
    for (const char *p = in; *p != '\0'; p++) {
        const char *rep = NULL;
        switch (*p) {
            case '&':
                rep = "&amp;";
                break;
            case '<':
                rep = "&lt;";
                break;
            case '>':
                rep = "&gt;";
                break;
            case '"':
                rep = "&quot;";
                break;
            case '\'':
                rep = "&#39;";
                break;
            default:
                rep = NULL;
                break;
        }
        const size_t n = (rep != NULL) ? strlen(rep) : 1U;
        if ((o + n + 1U) > out_cap) {
            break;
        }
        if (rep != NULL) {
            (void)memcpy(&out[o], rep, n);
        } else {
            out[o] = *p;
        }
        o += n;
    }
    out[o] = '\0';
    return o;
}
