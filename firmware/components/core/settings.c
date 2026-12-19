/**
 * @file settings.c
 * @brief NVS persistence for app_settings_t.
 */
#include "settings.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_random.h"
#include "nvs.h"

static const char *TAG = "settings";
static const char *NS = "settings";
static const char *KEY = "cfg";

static SemaphoreHandle_t s_lock;
static app_settings_t s_active;

static void generate_token(char out[SETTINGS_TOKEN_LEN])
{
    uint8_t raw[16];
    esp_fill_random(raw, sizeof(raw));
    for (size_t i = 0U; i < sizeof(raw); i++) {
        (void)snprintf(&out[i * 2U], 3U, "%02x", raw[i]);
    }
}

void settings_load(app_settings_t *s)
{
    nvs_handle_t h;
    bool ok = false;
    char why[64];

    if (s == NULL) {
        return;
    }
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(*s);
        if ((nvs_get_blob(h, KEY, s, &len) == ESP_OK) && (len == sizeof(*s))) {
            ok = settings_validate(s, why, sizeof(why));
            if (!ok) {
                ESP_LOGW(TAG, "stored settings rejected (%s), using defaults", why);
            }
        }
        nvs_close(h);
    }
    if (!ok) {
        settings_defaults(s);
    }
    if (s->api_token[0] == '\0') {
        generate_token(s->api_token);
        if (settings_save(s)) {
            ESP_LOGI(TAG, "generated API token");
        }
    }
}

bool settings_save(const app_settings_t *s)
{
    nvs_handle_t h;
    char why[64];
    bool ok = false;

    if (!settings_validate(s, why, sizeof(why))) {
        ESP_LOGW(TAG, "refusing to save: %s", why);
        return false;
    }
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        ok = (nvs_set_blob(h, KEY, s, sizeof(*s)) == ESP_OK) && (nvs_commit(h) == ESP_OK);
        nvs_close(h);
    }
    if (!ok) {
        ESP_LOGE(TAG, "NVS write failed");
    }
    return ok;
}

void settings_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock);
    settings_load(&s_active);
}

void settings_get(app_settings_t *out)
{
    if (out != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        *out = s_active;
        xSemaphoreGive(s_lock);
    }
}

bool settings_apply(const app_settings_t *in, char *why, size_t why_len)
{
    bool ok = (in != NULL) && settings_validate(in, why, why_len);
    if (ok) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        ok = settings_save(in);
        if (ok) {
            s_active = *in;
        }
        xSemaphoreGive(s_lock);
        if (!ok && (why != NULL) && (why_len > 0U)) {
            (void)snprintf(why, why_len, "%s", "flash write failed");
        }
    }
    return ok;
}
