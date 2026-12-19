/**
 * @file control_task.c
 * @brief Runs the watering state machine, drives the pump, logs history.
 *
 * Loop period: woken by every sensor sample, and at least once per second so
 * the pump stall watchdog (3 s) and the task watchdog (15 s) are always fed
 * while the loop is healthy. If this task blocks, both watchdogs fire.
 */
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_state.h"
#include "app_tasks.h"
#include "history.h"
#include "pump.h"
#include "settings.h"
#include "watering.h"

static const char *TAG = "control";

static watering_ctrl_t s_ctrl;

typedef struct {
    const watering_ctrl_t *ctrl;
    const pump_status_t *pump;
    bool dry_run;
    bool time_valid;
    uint32_t history_records;
} control_snapshot_t;

static uint64_t now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000U;
}

static bool time_valid(void)
{
    return (xEventGroupGetBits(app_events()) & EVT_TIME_SYNCED) != 0U;
}

/* Local calendar day once time is synced (daily cap resets at local midnight),
 * otherwise a rolling 24 h window since boot. */
static uint32_t day_index(void)
{
    uint32_t day;
    if (time_valid()) {
        const time_t t = time(NULL);
        struct tm lt;
        (void)localtime_r(&t, &lt);
        day = ((uint32_t)lt.tm_year * 400U) + (uint32_t)lt.tm_yday;
    } else {
        day = 0x80000000UL + (uint32_t)(now_ms() / (24ULL * 3600ULL * 1000ULL));
    }
    return day;
}

static void load_configs(const app_settings_t *s)
{
    for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
        if (!watering_set_config(&s_ctrl, p, &s->pot[p], now_ms())) {
            ESP_LOGE(TAG, "pot %u: config rejected", (unsigned)p + 1U);
        }
    }
}

static void publish(app_live_t *live, void *ctx)
{
    const control_snapshot_t *c = ctx;
    for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
        const pot_runtime_t *rt = &c->ctrl->rt[p];
        live->pot_state[p] = rt->state;
        live->used_today_ml[p] = watering_used_today_ml(c->ctrl, p);
        live->bursts_today[p] = rt->bursts_today;
        live->last_stop[p] = rt->last_stop;
    }
    live->pump_running = c->pump->running;
    live->pump_pot = c->pump->pot;
    live->pump_fault = c->pump->fault_latched;
    live->pump_watchdog_trips = c->pump->watchdog_trips;
    live->dry_run_lockout = c->dry_run;
    live->time_synced = c->time_valid;
    live->history_records = c->history_records;
}

typedef struct {
    int8_t pot;
    int64_t when;
} watered_t;

static void mark_watered(app_live_t *live, void *ctx)
{
    const watered_t *w = ctx;
    live->last_watered_unix[(uint8_t)w->pot] = w->when;
}

static void handle_command(const ctrl_cmd_t *cmd, bool *inhibited)
{
    app_settings_t s;
    switch (cmd->type) {
        case CTRL_CMD_MANUAL_WATER:
            if (*inhibited || !watering_request_manual(&s_ctrl, cmd->pot, cmd->arg)) {
                ESP_LOGW(TAG, "manual burst on pot %u refused", (unsigned)cmd->pot + 1U);
            } else {
                ESP_LOGI(TAG, "manual burst queued: pot %u, %u ms", (unsigned)cmd->pot + 1U,
                         (unsigned)cmd->arg);
            }
            break;
        case CTRL_CMD_RELOAD_SETTINGS:
            settings_get(&s);
            load_configs(&s);
            break;
        case CTRL_CMD_CLEAR_FAULTS:
            pump_clear_fault();
            break;
#if CONFIG_PW_DEBUG_ENDPOINTS
        case CTRL_CMD_DEBUG_STALL:
            /* Deliberately starve the pump watchdog (HIL test of the safety path). */
            ESP_LOGW(TAG, "DEBUG: stalling control task for %u ms", (unsigned)cmd->arg);
            vTaskDelay(pdMS_TO_TICKS(cmd->arg));
            break;
#endif
        case CTRL_CMD_INHIBIT:
            *inhibited = (cmd->arg != 0U);
            pump_inhibit(*inhibited);
            ESP_LOGW(TAG, "pump %s", *inhibited ? "inhibited (update)" : "released");
            break;
        default:
            break;
    }
}

static void log_events(const watering_output_t *o)
{
    const unsigned pot = (unsigned)(o->event_pot + 1);
    if ((o->events & WEV_BURST_STOP) != 0U) {
        ESP_LOGI(TAG, "pot %u: burst stopped (%s), %u ml today", pot,
                 watering_stop_str(o->stop_reason),
                 (unsigned)watering_used_today_ml(&s_ctrl, (uint8_t)o->event_pot));
    }
    if ((o->events & WEV_BURST_START) != 0U) {
        ESP_LOGI(TAG, "pot %u: burst started, budget %u ms", pot, (unsigned)o->run_budget_ms);
    }
    if ((o->events & WEV_CAP_REACHED) != 0U) {
        ESP_LOGW(TAG, "daily cap reached");
    }
    if ((o->events & WEV_DRY_RUN) != 0U) {
        ESP_LOGW(TAG, "dry run lockout active");
    }
    if ((o->events & WEV_SENSOR_FAULT) != 0U) {
        ESP_LOGW(TAG, "sensor fault: affected pot paused");
    }
    if ((o->events & WEV_DAY_ROLLOVER) != 0U) {
        ESP_LOGI(TAG, "new day: daily totals reset");
    }
}

void control_task(void *arg)
{
    (void)arg;
    app_settings_t s;
    pot_config_t cfg[WATERING_MAX_POTS];
    bool inhibited = false;
    uint32_t last_used[WATERING_MAX_POTS] = {0};
    uint32_t since_log_ml[WATERING_MAX_POTS] = {0};
    uint64_t next_log_ms;
    bool log_pending = false;
    hist_record_t pending = {0};

    settings_get(&s);
    memcpy(cfg, s.pot, sizeof(cfg));
    watering_init(&s_ctrl, cfg, now_ms());
    next_log_ms = now_ms() + ((uint64_t)s.log_period_s * 1000U);
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    ESP_LOGI(TAG, "control loop running");

    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        pump_feed();
        (void)esp_task_wdt_reset();

        ctrl_cmd_t cmd;
        while (ctrl_cmd_receive(&cmd, 0)) {
            handle_command(&cmd, &inhibited);
        }

        app_live_t live;
        app_state_get(&live);
        pump_status_t ps;
        pump_get_status(&ps);

        watering_inputs_t in = {
            .now_ms = now_ms(),
            .day_index = day_index(),
            .reservoir_ok = live.reservoir_ok,
            .pump_fault = ps.fault_latched || inhibited,
        };
        for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
            in.moisture_valid[p] = live.moisture_valid[p];
            in.moisture_pct[p] = live.moisture[p];
        }

        const watering_output_t out = watering_step(&s_ctrl, &in);
        log_events(&out);

        /* Apply outputs. Stop first, then start: a stop and a start in one tick
         * belong to different pots (the state machine enforces the rest gap). */
        if ((out.events & WEV_BURST_STOP) != 0U) {
            (void)pump_stop();
            const watered_t w = {.pot = out.event_pot,
                                 .when = time_valid() ? (int64_t)time(NULL) : 0};
            if (w.when > 0) {
                app_state_update(mark_watered, (void *)&w);
            }
        }
        if ((out.events & WEV_BURST_START) != 0U) {
            if (pump_run((uint8_t)out.run_pot) != ESP_OK) {
                ESP_LOGE(TAG, "pump refused the run");
            }
        }
        pump_get_status(&ps);
        if ((out.run_pot == WATERING_NO_POT) && ps.running) {
            ESP_LOGW(TAG, "pump running without a burst: stopping");
            (void)pump_stop();
            pump_get_status(&ps);
        }

        /* Sample every second while anything is (about to be) watering. */
        bool busy = false;
        for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
            busy =
                busy || (s_ctrl.rt[p].state == POT_WATERING) || (s_ctrl.rt[p].state == POT_PENDING);
            const uint32_t used = watering_used_today_ml(&s_ctrl, p);
            since_log_ml[p] += (used >= last_used[p]) ? (used - last_used[p]) : used;
            last_used[p] = used;
        }
        if (busy) {
            xEventGroupSetBits(app_events(), EVT_FAST_SAMPLE);
        } else {
            xEventGroupClearBits(app_events(), EVT_FAST_SAMPLE);
        }

        /* History record every log period. */
        settings_get(&s);
        if (!log_pending && (now_ms() >= next_log_ms)) {
            memset(&pending, 0, sizeof(pending));
            pending.ts = time_valid() ? (uint32_t)time(NULL) : (uint32_t)(now_ms() / 1000U);
            pending.flags = time_valid() ? HIST_F_TIME_VALID : 0U;
            pending.flags |= live.reservoir_ok ? 0U : HIST_F_RESERVOIR_LOW;
            pending.flags |= ps.fault_latched ? HIST_F_PUMP_FAULT : 0U;
            for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
                pending.moisture[p] = live.moisture_valid[p] ? live.moisture[p] : 0xFFU;
                pending.raw_mv[p] = live.raw_mv[p];
                pending.state[p] = (uint8_t)s_ctrl.rt[p].state;
                pending.water_ml[p] =
                    (since_log_ml[p] > 0xFFFFU) ? 0xFFFFU : (uint16_t)since_log_ml[p];
                if (!live.moisture_valid[p]) {
                    pending.flags |= (uint8_t)(HIST_F_SENSOR_FAULT_0 << p);
                }
            }
            log_pending = true;
            next_log_ms = now_ms() + ((uint64_t)s.log_period_s * 1000U);
        }
        if (log_pending) {
            const esp_err_t err = history_append(&pending);
            if (err == ESP_OK) {
                memset(since_log_ml, 0, sizeof(since_log_ml));
                log_pending = false;
            } else if (err != ESP_ERR_TIMEOUT) {
                ESP_LOGE(TAG, "history write failed: %s", esp_err_to_name(err));
                log_pending = false;
            } else {
                /* reader busy: retry next cycle */
            }
        }

        const control_snapshot_t snap = {
            .ctrl = &s_ctrl,
            .pump = &ps,
            .dry_run = out.dry_run_lockout,
            .time_valid = time_valid(),
            .history_records = history_count(),
        };
        app_state_update(publish, (void *)&snap);
        xEventGroupSetBits(app_events(), EVT_CONTROL_ALIVE);
    }
}
