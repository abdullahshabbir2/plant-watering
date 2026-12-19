/**
 * @file calib.c
 * @brief NVS persistence of two point calibration (namespace "calib", key "potN").
 */
#include "calib.h"

#include <stdio.h>

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#define CALIB_POTS 3U

static const char *TAG = "calib";
static const char *NS = "calib";

static SemaphoreHandle_t s_lock;
static calib_point_t s_cal[CALIB_POTS];
static bool s_user[CALIB_POTS];

static void key_for(uint8_t pot, char key[8])
{
    (void)snprintf(key, 8U, "pot%u", (unsigned)pot);
}

static esp_err_t persist(uint8_t pot, const calib_point_t *cal)
{
    nvs_handle_t h;
    char key[8];
    key_for(pot, key);
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_blob(h, key, cal, sizeof(*cal));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t calib_store_init(void)
{
    nvs_handle_t h;
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != NULL, ESP_ERR_NO_MEM, TAG, "mutex");

    const bool opened = (nvs_open(NS, NVS_READONLY, &h) == ESP_OK);
    for (uint8_t p = 0U; p < CALIB_POTS; p++) {
        calib_point_t c = calib_default();
        size_t len = sizeof(c);
        char key[8];
        key_for(p, key);
        s_user[p] = false;
        if (opened && (nvs_get_blob(h, key, &c, &len) == ESP_OK) && (len == sizeof(c)) &&
            (calib_validate(&c) == CALIB_OK)) {
            s_user[p] = true;
        } else {
            c = calib_default();
        }
        s_cal[p] = c;
        ESP_LOGI(TAG, "pot %u: dry %u mV, wet %u mV (%s)", (unsigned)p + 1U, c.dry_mv, c.wet_mv,
                 s_user[p] ? "user" : "default");
    }
    if (opened) {
        nvs_close(h);
    }
    return ESP_OK;
}

calib_point_t calib_get(uint8_t pot)
{
    calib_point_t c = calib_default();
    if (pot < CALIB_POTS) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        c = s_cal[pot];
        xSemaphoreGive(s_lock);
    }
    return c;
}

bool calib_is_user_set(uint8_t pot)
{
    bool user = false;
    if (pot < CALIB_POTS) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        user = s_user[pot];
        xSemaphoreGive(s_lock);
    }
    return user;
}

esp_err_t calib_set(uint8_t pot, const calib_point_t *cal)
{
    ESP_RETURN_ON_FALSE((pot < CALIB_POTS) && (cal != NULL), ESP_ERR_INVALID_ARG, TAG, "arg");
    ESP_RETURN_ON_FALSE(calib_validate(cal) == CALIB_OK, ESP_ERR_INVALID_STATE, TAG, "pot %u: %s",
                        (unsigned)pot + 1U, calib_status_str(calib_validate(cal)));
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = persist(pot, cal);
    if (err == ESP_OK) {
        s_cal[pot] = *cal;
        s_user[pot] = true;
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t calib_capture(uint8_t pot, bool dry, uint16_t mv)
{
    ESP_RETURN_ON_FALSE(pot < CALIB_POTS, ESP_ERR_INVALID_ARG, TAG, "pot");
    calib_point_t c = calib_get(pot);
    if (dry) {
        c.dry_mv = mv;
    } else {
        c.wet_mv = mv;
    }
    ESP_LOGI(TAG, "pot %u: captured %s point %u mV", (unsigned)pot + 1U, dry ? "dry" : "wet", mv);
    return calib_set(pot, &c);
}
