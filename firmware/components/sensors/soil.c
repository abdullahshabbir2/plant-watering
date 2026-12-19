/**
 * @file soil.c
 * @brief ADC1 oneshot sampling of the three probes with load switch power gating.
 */
#include "soil.h"

#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "median.h"

static const char *TAG = "soil";

static const int k_probe_gpio[SOIL_PROBES] = {
    CONFIG_PW_PIN_SOIL1,
    CONFIG_PW_PIN_SOIL2,
    CONFIG_PW_PIN_SOIL3,
};

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static adc_channel_t s_chan[SOIL_PROBES];
static bool s_cali_ok;

static void probes_power(bool on)
{
#if CONFIG_PW_SENSOR_PWR_ACTIVE_LOW
    const uint32_t level = on ? 0U : 1U;
#else
    const uint32_t level = on ? 1U : 0U;
#endif
    (void)gpio_set_level((gpio_num_t)CONFIG_PW_PIN_SENSOR_PWR, level);
}

esp_err_t soil_init(void)
{
    /* Load switch first and off, so probes are unpowered from reset onward. */
    const gpio_config_t pwr = {
        .pin_bit_mask = 1ULL << CONFIG_PW_PIN_SENSOR_PWR,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    probes_power(false);
    ESP_RETURN_ON_ERROR(gpio_config(&pwr), TAG, "load switch gpio");
    probes_power(false);

    const gpio_config_t flt = {
        .pin_bit_mask = 1ULL << CONFIG_PW_PIN_FLOAT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE, /* GPIO34..39 have no pulls; R9 on the board */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&flt), TAG, "float gpio");

    const adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit_cfg, &s_adc), TAG, "adc unit");

    const adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12, /* ~150..2450 mV usable range with calibration */
        .bitwidth = ADC_BITWIDTH_12,
    };
    for (size_t i = 0U; i < SOIL_PROBES; i++) {
        adc_unit_t unit;
        ESP_RETURN_ON_ERROR(adc_oneshot_io_to_channel(k_probe_gpio[i], &unit, &s_chan[i]), TAG,
                            "gpio %d is not an ADC pin", k_probe_gpio[i]);
        ESP_RETURN_ON_FALSE(unit == ADC_UNIT_1, ESP_ERR_INVALID_ARG, TAG,
                            "gpio %d is on ADC2 (unusable with Wi-Fi)", k_probe_gpio[i]);
        ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(s_adc, s_chan[i], &chan_cfg), TAG,
                            "adc channel");
    }

    const adc_cali_line_fitting_config_t cali_cfg = {
        .unit_id = ADC_UNIT_1,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    s_cali_ok = (adc_cali_create_scheme_line_fitting(&cali_cfg, &s_cali) == ESP_OK);
    if (!s_cali_ok) {
        ESP_LOGW(TAG, "no eFuse ADC calibration, using nominal conversion");
    }
    ESP_LOGI(TAG, "probes on GPIO %d/%d/%d, load switch GPIO %d, float GPIO %d", k_probe_gpio[0],
             k_probe_gpio[1], k_probe_gpio[2], CONFIG_PW_PIN_SENSOR_PWR, CONFIG_PW_PIN_FLOAT);
    return ESP_OK;
}

static uint16_t raw_to_mv(int raw)
{
    int mv = 0;
    if (s_cali_ok && (adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK)) {
        /* calibrated */
    } else {
        mv = (raw * 3100) / 4095; /* nominal full scale at 12 dB */
    }
    return (mv < 0) ? 0U : (uint16_t)mv;
}

esp_err_t soil_read_all(uint16_t mv_out[SOIL_PROBES])
{
    esp_err_t err = ESP_OK;
    uint16_t buf[CONFIG_PW_SENSOR_SAMPLES];

    ESP_RETURN_ON_FALSE(mv_out != NULL, ESP_ERR_INVALID_ARG, TAG, "null");
    probes_power(true);
    vTaskDelay(pdMS_TO_TICKS(CONFIG_PW_SENSOR_SETTLE_MS));

    for (size_t p = 0U; (p < SOIL_PROBES) && (err == ESP_OK); p++) {
        for (size_t i = 0U; i < (size_t)CONFIG_PW_SENSOR_SAMPLES; i++) {
            int raw = 0;
            err = adc_oneshot_read(s_adc, s_chan[p], &raw);
            if (err != ESP_OK) {
                break;
            }
            buf[i] = raw_to_mv(raw);
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        mv_out[p] = median_u16(buf, (size_t)CONFIG_PW_SENSOR_SAMPLES);
    }
    probes_power(false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC read failed: %s", esp_err_to_name(err));
    }
    return err;
}

bool soil_reservoir_has_water(void)
{
    const int level = gpio_get_level((gpio_num_t)CONFIG_PW_PIN_FLOAT);
#if CONFIG_PW_FLOAT_CLOSED_WHEN_WATER
    return level == 0;
#else
    return level != 0;
#endif
}
