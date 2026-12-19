/**
 * @file sensor_task.c
 * @brief Samples the probes and the float switch, publishes calibrated moisture.
 *
 * Period: settings.sample_period_s while idle, 1 s while the control task
 * asks for fast sampling (a pot is watering), immediately on EVT_SAMPLE_NOW.
 */
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_state.h"
#include "app_tasks.h"
#include "calib.h"
#include "settings.h"
#include "soil.h"

static const char *TAG = "sensor";

/* Reservoir state changes only after this many consecutive agreeing reads. */
#define FLOAT_DEBOUNCE_READS 2U

typedef struct {
    uint16_t mv[SOIL_PROBES];
    bool read_ok;
    bool reservoir_ok;
} sample_t;

static void publish(app_live_t *live, void *ctx)
{
    const sample_t *s = ctx;
    live->sensor_reads++;
    live->last_sample_us = esp_timer_get_time();
    live->reservoir_ok = s->reservoir_ok;
    if (!s->read_ok) {
        live->sensor_errors++;
        for (size_t p = 0U; p < SOIL_PROBES; p++) {
            live->moisture_valid[p] = false;
        }
        return;
    }
    for (uint8_t p = 0U; p < SOIL_PROBES; p++) {
        const calib_point_t cal = calib_get(p);
        uint8_t pct = 0U;
        const calib_status_t st = calib_to_percent(&cal, s->mv[p], &pct);
        live->raw_mv[p] = s->mv[p];
        live->calib_status[p] = st;
        live->moisture_valid[p] = (st == CALIB_OK);
        live->moisture[p] = (st == CALIB_OK) ? pct : 0U;
    }
}

void sensor_task(void *arg)
{
    (void)arg;
    EventGroupHandle_t ev = app_events();
    bool reservoir_ok = soil_reservoir_has_water();
    uint32_t disagree = 0U;
    calib_status_t last_status[SOIL_PROBES] = {CALIB_OK, CALIB_OK, CALIB_OK};

    for (;;) {
        sample_t s = {0};
        app_settings_t cfg;

        /* Float switch: majority of three quick reads, then N-read debounce. */
        uint32_t wet = 0U;
        for (uint32_t i = 0U; i < 3U; i++) {
            wet += soil_reservoir_has_water() ? 1U : 0U;
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        const bool raw_ok = (wet >= 2U);
        if (raw_ok != reservoir_ok) {
            disagree++;
            if (disagree >= FLOAT_DEBOUNCE_READS) {
                reservoir_ok = raw_ok;
                disagree = 0U;
                if (reservoir_ok) {
                    ESP_LOGI(TAG, "reservoir refilled");
                } else {
                    ESP_LOGW(TAG, "reservoir empty: dry run lockout");
                }
            }
        } else {
            disagree = 0U;
        }
        s.reservoir_ok = reservoir_ok;
        s.read_ok = (soil_read_all(s.mv) == ESP_OK);
        app_state_update(publish, &s);

        if (s.read_ok) {
            for (uint8_t p = 0U; p < SOIL_PROBES; p++) {
                const calib_point_t cal = calib_get(p);
                uint8_t pct;
                const calib_status_t st = calib_to_percent(&cal, s.mv[p], &pct);
                if ((st != last_status[p]) && (st != CALIB_OK)) {
                    ESP_LOGW(TAG, "pot %u probe alert: %s (%u mV)", (unsigned)p + 1U,
                             calib_status_str(st), s.mv[p]);
                }
                last_status[p] = st;
            }
        }
        xEventGroupSetBits(ev, EVT_SENSORS_FRESH);
        if (g_control_task != NULL) {
            xTaskNotifyGive(g_control_task); /* wake the control loop */
        }

        settings_get(&cfg);
        if ((xEventGroupGetBits(ev) & EVT_FAST_SAMPLE) != 0U) {
            /* Pump running: sample every second (dry run and "reached high" checks). */
            (void)xEventGroupWaitBits(ev, EVT_SAMPLE_NOW, pdTRUE, pdFALSE, pdMS_TO_TICKS(1000));
        } else {
            /* Idle: sleep the configured period, wake early on demand or when watering starts. */
            (void)xEventGroupWaitBits(ev, EVT_SAMPLE_NOW | EVT_FAST_SAMPLE, pdFALSE, pdFALSE,
                                      pdMS_TO_TICKS((uint32_t)cfg.sample_period_s * 1000U));
            xEventGroupClearBits(ev, EVT_SAMPLE_NOW);
        }
    }
}
