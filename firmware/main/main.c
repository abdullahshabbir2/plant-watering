/**
 * @file main.c
 * @brief Automated plant watering controller: boot sequence, LED, setup button,
 *        OTA health window.
 *
 * Boot order is chosen for safety: pump outputs are driven low before anything
 * else is initialised, so a crash loop can never leave a valve or the pump on.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "app_state.h"
#include "app_tasks.h"
#include "calib.h"
#include "history.h"
#include "ota.h"
#include "pump.h"
#include "settings.h"
#include "soil.h"
#include "web_server.h"
#include "wifi_prov.h"

static const char *TAG = "main";

#define HEALTH_WINDOW_S 90
#define BUTTON_HOLD_MS  5000

TaskHandle_t g_control_task;

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if ((err == ESP_ERR_NVS_NO_FREE_PAGES) || (err == ESP_ERR_NVS_NEW_VERSION_FOUND)) {
        ESP_LOGW(TAG, "NVS layout changed, erasing");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void init_led_button(void)
{
    const gpio_config_t led = {
        .pin_bit_mask = 1ULL << CONFIG_PW_PIN_LED,
        .mode = GPIO_MODE_OUTPUT,
    };
    const gpio_config_t btn = {
        .pin_bit_mask = 1ULL << CONFIG_PW_PIN_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&led));
    ESP_ERROR_CHECK(gpio_config(&btn));
}

/* Healthy = control loop alive, at least one good sensor read, and Wi-Fi up
 * if credentials are configured (an image that cannot reach the network
 * cannot be fixed by another OTA, so it must roll back). */
static bool system_healthy(void)
{
    app_live_t live;
    app_state_get(&live);
    const EventBits_t bits = xEventGroupGetBits(app_events());
    const bool control_ok = (bits & EVT_CONTROL_ALIVE) != 0U;
    const bool sensors_ok = (live.sensor_reads > live.sensor_errors);
    const bool net_ok = !wifi_prov_has_credentials() || ((bits & EVT_WIFI_CONNECTED) != 0U);
    ESP_LOGI(TAG, "health: control %d, sensors %d, network %d", control_ok, sensors_ok, net_ok);
    return control_ok && sensors_ok && net_ok;
}

static void set_rssi(app_live_t *live, void *ctx)
{
    live->rssi = *(const int8_t *)ctx;
}

/* LED: solid = ok, slow blink = setup portal, fast blink = fault or dry run. */
static void led_update(uint32_t tick)
{
    app_live_t live;
    app_state_get(&live);
    uint32_t level;
    if (live.pump_fault || live.dry_run_lockout) {
        level = tick & 1U;
    } else if (live.portal_active) {
        level = (tick >> 2) & 1U;
    } else {
        level = live.wifi_connected ? 1U : ((tick >> 3) & 1U);
    }
    (void)gpio_set_level((gpio_num_t)CONFIG_PW_PIN_LED, level);
}

void app_main(void)
{
    ESP_ERROR_CHECK(pump_init()); /* outputs low first */
    init_nvs();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    app_state_init();
    settings_init();
    app_settings_t s;
    settings_get(&s);
    (void)setenv("TZ", s.tz, 1);
    tzset();
    ESP_LOGI(TAG, "API token: %s", s.api_token);

    ESP_ERROR_CHECK(calib_store_init());
    ESP_ERROR_CHECK(soil_init());
    if (history_init() != ESP_OK) {
        ESP_LOGE(TAG, "history unavailable: running without a log");
    }
    init_led_button();
    const bool pending_verify = ota_boot_check();

    xTaskCreate(control_task, "control", CONTROL_TASK_STACK, NULL, CONTROL_TASK_PRIO,
                &g_control_task);
    xTaskCreate(sensor_task, "sensor", SENSOR_TASK_STACK, NULL, SENSOR_TASK_PRIO, NULL);

    ESP_ERROR_CHECK(web_server_start());
    ESP_ERROR_CHECK(wifi_prov_start(s.hostname, s.tz));

    const int64_t boot_us = esp_timer_get_time();
    bool health_done = !pending_verify;
    uint32_t held_ms = 0U;
    uint32_t tick = 0U;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(125));
        tick++;
        led_update(tick);

        if (gpio_get_level((gpio_num_t)CONFIG_PW_PIN_BUTTON) == 0) {
            held_ms += 125U;
            if (held_ms >= BUTTON_HOLD_MS) {
                ESP_LOGW(TAG, "setup button held: forgetting Wi-Fi and rebooting");
                pump_inhibit(true);
                (void)wifi_prov_forget();
                vTaskDelay(pdMS_TO_TICKS(200));
                esp_restart();
            }
        } else {
            held_ms = 0U;
        }

        if (!health_done && ((esp_timer_get_time() - boot_us) > (HEALTH_WINDOW_S * 1000000LL))) {
            ota_confirm(system_healthy());
            health_done = true;
        }

        if ((tick % 80U) == 0U) { /* every 10 s */
            wifi_ap_record_t ap;
            int8_t rssi = 0;
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
                rssi = ap.rssi;
            }
            app_state_update(set_rssi, &rssi);
        }
    }
}
