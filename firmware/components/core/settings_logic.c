/**
 * @file settings_logic.c
 * @brief Defaults and validation for app_settings_t (no hardware dependencies).
 */
#include "settings.h"

#include <stdio.h>
#include <string.h>

static void set_why(char *why, size_t why_len, const char *msg)
{
    if ((why != NULL) && (why_len > 0U)) {
        (void)snprintf(why, why_len, "%s", msg);
    }
}

static bool str_terminated(const char *s, size_t cap)
{
    return memchr(s, '\0', cap) != NULL;
}

static bool hostname_ok(const char *h)
{
    const size_t n = strlen(h);
    bool ok = (n >= 1U) && (n < SETTINGS_HOST_LEN) && (h[0] != '-') && (h[n - 1U] != '-');
    for (size_t i = 0U; ok && (i < n); i++) {
        const char c = h[i];
        ok = ((c >= 'a') && (c <= 'z')) || ((c >= '0') && (c <= '9')) || (c == '-');
    }
    return ok;
}

void settings_defaults(app_settings_t *s)
{
    if (s != NULL) {
        (void)memset(s, 0, sizeof(*s));
        s->version = SETTINGS_VERSION;
        for (size_t p = 0U; p < WATERING_MAX_POTS; p++) {
            s->pot[p] = watering_default_config();
        }
        s->sample_period_s = 60U;
        s->log_period_s = 600U;
        (void)snprintf(s->tz, sizeof(s->tz), "%s", "CET-1CEST,M3.5.0,M10.5.0/3");
        (void)snprintf(s->hostname, sizeof(s->hostname), "%s", "plantwater");
    }
}

bool settings_token_well_formed(const char *token)
{
    bool ok = (token != NULL) && (strlen(token) == (SETTINGS_TOKEN_LEN - 1U));
    for (size_t i = 0U; ok && (i < (SETTINGS_TOKEN_LEN - 1U)); i++) {
        const char c = token[i];
        ok = ((c >= '0') && (c <= '9')) || ((c >= 'a') && (c <= 'f'));
    }
    return ok;
}

bool settings_token_equal(const char *a, const char *b)
{
    bool equal = false;
    if ((a != NULL) && (b != NULL)) {
        const size_t la = strlen(a);
        const size_t lb = strlen(b);
        uint8_t diff = (la == lb) ? 0U : 1U;
        const size_t n = (la < lb) ? la : lb;
        for (size_t i = 0U; i < n; i++) {
            diff |= (uint8_t)((uint8_t)a[i] ^ (uint8_t)b[i]);
        }
        equal = (diff == 0U) && (la > 0U);
    }
    return equal;
}

bool settings_validate(const app_settings_t *s, char *why, size_t why_len)
{
    if (s == NULL) {
        set_why(why, why_len, "null");
        return false;
    }
    if (s->version != SETTINGS_VERSION) {
        set_why(why, why_len, "version mismatch");
        return false;
    }
    for (size_t p = 0U; p < WATERING_MAX_POTS; p++) {
        if (!watering_config_valid(&s->pot[p])) {
            char msg[40];
            (void)snprintf(msg, sizeof(msg), "pot %u config invalid", (unsigned)p + 1U);
            set_why(why, why_len, msg);
            return false;
        }
    }
    if ((s->sample_period_s < 5U) || (s->sample_period_s > 3600U)) {
        set_why(why, why_len, "sample_period_s must be 5..3600");
        return false;
    }
    if ((s->log_period_s < 60U) || (s->log_period_s > 3600U) ||
        (s->log_period_s < s->sample_period_s)) {
        set_why(why, why_len, "log_period_s must be 60..3600 and >= sample period");
        return false;
    }
    if (!str_terminated(s->tz, sizeof(s->tz)) || (strlen(s->tz) < 3U)) {
        set_why(why, why_len, "tz invalid");
        return false;
    }
    if (!str_terminated(s->hostname, sizeof(s->hostname)) || !hostname_ok(s->hostname)) {
        set_why(why, why_len, "hostname must be lowercase letters, digits, '-'");
        return false;
    }
    if (!str_terminated(s->ota_url, sizeof(s->ota_url)) ||
        ((s->ota_url[0] != '\0') && (strncmp(s->ota_url, "https://", 8U) != 0))) {
        set_why(why, why_len, "ota_url must be empty or https://");
        return false;
    }
    if (!str_terminated(s->api_token, sizeof(s->api_token)) ||
        ((s->api_token[0] != '\0') && !settings_token_well_formed(s->api_token))) {
        set_why(why, why_len, "api_token malformed");
        return false;
    }
    set_why(why, why_len, "ok");
    return true;
}
