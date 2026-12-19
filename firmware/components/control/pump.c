/**
 * @file pump.c
 * @brief MOSFET outputs for pump and valves, guarded by pump_guard from an esp_timer.
 */
#include "pump.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "pump_guard.h"

#define VALVE_OPEN_DELAY_MS  100U
#define VALVE_CLOSE_DELAY_MS 150U
#define GUARD_PERIOD_US      100000U

static const char *TAG = "pump";

static const gpio_num_t k_valve[PUMP_VALVES] = {
    (gpio_num_t)CONFIG_PW_PIN_VALVE1,
    (gpio_num_t)CONFIG_PW_PIN_VALVE2,
    (gpio_num_t)CONFIG_PW_PIN_VALVE3,
};

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static pump_guard_t s_guard;
static int8_t s_pot = -1;
static bool s_inhibit;
static uint32_t s_last_run_ms;
static esp_timer_handle_t s_guard_timer;

static uint64_t now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000U;
}

/* Cut everything. Safe from any task context. */
static void outputs_all_off(void)
{
    (void)gpio_set_level((gpio_num_t)CONFIG_PW_PIN_PUMP, 0U);
    for (size_t i = 0U; i < PUMP_VALVES; i++) {
        (void)gpio_set_level(k_valve[i], 0U);
    }
}

static void guard_cb(void *arg)
{
    (void)arg;
    pump_guard_verdict_t v;
    uint32_t ran = 0U;

    taskENTER_CRITICAL(&s_mux);
    v = pump_guard_check(&s_guard, now_ms());
    if (v != PUMP_GUARD_OK) {
        outputs_all_off();
        ran = pump_guard_on_stop(&s_guard, now_ms());
        s_last_run_ms = ran;
        s_pot = -1;
    }
    taskEXIT_CRITICAL(&s_mux);

    if (v == PUMP_GUARD_CUT_WATCHDOG) {
        ESP_LOGE(TAG, "control task stalled: pump cut after %u ms, fault latched", (unsigned)ran);
    } else if (v == PUMP_GUARD_CUT_RUNTIME) {
        ESP_LOGW(TAG, "hard runtime limit hit: pump cut after %u ms", (unsigned)ran);
    } else {
        /* ok */
    }
}

esp_err_t pump_init(void)
{
    uint64_t mask = 1ULL << CONFIG_PW_PIN_PUMP;
    for (size_t i = 0U; i < PUMP_VALVES; i++) {
        mask |= 1ULL << (uint32_t)k_valve[i];
    }
    const gpio_config_t io = {
        .pin_bit_mask = mask,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE, /* 100k pull downs on the gates (R12/R14/R16/R18) */
        .intr_type = GPIO_INTR_DISABLE,
    };
    outputs_all_off();
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "gpio");
    outputs_all_off();

    pump_guard_init(&s_guard, CONFIG_PW_PUMP_HARD_LIMIT_MS, CONFIG_PW_PUMP_WDT_MS);

    const esp_timer_create_args_t args = {
        .callback = guard_cb,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "pump_guard",
        .skip_unhandled_events = true,
    };
    ESP_RETURN_ON_ERROR(esp_timer_create(&args, &s_guard_timer), TAG, "timer");
    ESP_RETURN_ON_ERROR(esp_timer_start_periodic(s_guard_timer, GUARD_PERIOD_US), TAG, "start");
    ESP_LOGI(TAG, "pump GPIO %d, valves %d/%d/%d, hard limit %d ms, watchdog %d ms",
             CONFIG_PW_PIN_PUMP, k_valve[0], k_valve[1], k_valve[2], CONFIG_PW_PUMP_HARD_LIMIT_MS,
             CONFIG_PW_PUMP_WDT_MS);
    return ESP_OK;
}

esp_err_t pump_run(uint8_t pot)
{
    bool allowed;

    ESP_RETURN_ON_FALSE(pot < PUMP_VALVES, ESP_ERR_INVALID_ARG, TAG, "pot");
    taskENTER_CRITICAL(&s_mux);
    allowed = !s_inhibit && pump_guard_may_start(&s_guard) && !s_guard.running && (s_pot < 0);
    if (allowed) {
        s_pot = (int8_t)pot;
    }
    taskEXIT_CRITICAL(&s_mux);
    ESP_RETURN_ON_FALSE(allowed, ESP_ERR_INVALID_STATE, TAG,
                        "run refused (fault, busy or inhibited)");

    (void)gpio_set_level(k_valve[pot], 1U);
    vTaskDelay(pdMS_TO_TICKS(VALVE_OPEN_DELAY_MS));

    taskENTER_CRITICAL(&s_mux);
    /* Re-check: an inhibit or a guard trip may have happened during the delay. */
    allowed = !s_inhibit && (s_pot == (int8_t)pot) && pump_guard_on_start(&s_guard, now_ms());
    if (allowed) {
        (void)gpio_set_level((gpio_num_t)CONFIG_PW_PIN_PUMP, 1U);
    } else {
        outputs_all_off();
        s_pot = -1;
    }
    taskEXIT_CRITICAL(&s_mux);
    return allowed ? ESP_OK : ESP_ERR_INVALID_STATE;
}

uint32_t pump_stop(void)
{
    uint32_t ran = 0U;
    int8_t pot;

    taskENTER_CRITICAL(&s_mux);
    (void)gpio_set_level((gpio_num_t)CONFIG_PW_PIN_PUMP, 0U);
    if (s_guard.running) {
        ran = pump_guard_on_stop(&s_guard, now_ms());
        s_last_run_ms = ran;
    }
    pot = s_pot;
    taskEXIT_CRITICAL(&s_mux);

    if (pot >= 0) {
        vTaskDelay(pdMS_TO_TICKS(VALVE_CLOSE_DELAY_MS)); /* let the pressure drop */
    }
    taskENTER_CRITICAL(&s_mux);
    if (!s_guard.running) {
        outputs_all_off();
        s_pot = -1;
    }
    taskEXIT_CRITICAL(&s_mux);
    return ran;
}

void pump_feed(void)
{
    taskENTER_CRITICAL(&s_mux);
    pump_guard_feed(&s_guard, now_ms());
    taskEXIT_CRITICAL(&s_mux);
}

void pump_get_status(pump_status_t *out)
{
    if (out != NULL) {
        taskENTER_CRITICAL(&s_mux);
        out->running = s_guard.running;
        out->pot = s_pot;
        out->fault_latched = s_guard.fault_latched;
        out->inhibited = s_inhibit;
        out->watchdog_trips = s_guard.watchdog_trips;
        out->runtime_trips = s_guard.runtime_trips;
        out->last_run_ms = s_last_run_ms;
        taskEXIT_CRITICAL(&s_mux);
    }
}

void pump_clear_fault(void)
{
    taskENTER_CRITICAL(&s_mux);
    pump_guard_clear_fault(&s_guard);
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGW(TAG, "pump fault cleared by operator");
}

void pump_inhibit(bool inhibit)
{
    taskENTER_CRITICAL(&s_mux);
    s_inhibit = inhibit;
    if (inhibit) {
        outputs_all_off();
        if (s_guard.running) {
            s_last_run_ms = pump_guard_on_stop(&s_guard, now_ms());
        }
        s_pot = -1;
    }
    taskEXIT_CRITICAL(&s_mux);
}
