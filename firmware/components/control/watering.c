/**
 * @file watering.c
 * @brief Watering state machine. Pure logic, no hardware access.
 */
#include "watering.h"

#include <stddef.h>
#include <string.h>

static uint32_t min_u32(uint32_t a, uint32_t b)
{
    return (a < b) ? a : b;
}

static void enter_state(pot_runtime_t *rt, pot_state_t state, uint64_t now_ms)
{
    rt->state = state;
    rt->state_since_ms = now_ms;
}

static uint64_t cap_ul(const pot_config_t *cfg)
{
    return (uint64_t)cfg->daily_cap_ml * 1000U;
}

static bool cap_reached(const pot_config_t *cfg, const pot_runtime_t *rt)
{
    return rt->used_today_ul >= cap_ul(cfg);
}

/* Pump time that would use up the rest of today's allowance. */
static uint32_t ms_left_by_cap(const pot_config_t *cfg, const pot_runtime_t *rt)
{
    uint32_t ms = 0U;

    if (!cap_reached(cfg, rt)) {
        if (cfg->flow_ul_per_s == 0U) {
            ms = WATERING_ABS_MAX_PUMP_MS;
        } else {
            const uint64_t left_ul = cap_ul(cfg) - rt->used_today_ul;
            const uint64_t left_ms = (left_ul * 1000U) / (uint64_t)cfg->flow_ul_per_s;
            ms = (left_ms > (uint64_t)UINT32_MAX) ? UINT32_MAX : (uint32_t)left_ms;
        }
    }
    return ms;
}

static void account_burst(const pot_config_t *cfg, pot_runtime_t *rt, uint64_t now_ms)
{
    uint64_t elapsed = (now_ms > rt->burst_start_ms) ? (now_ms - rt->burst_start_ms) : 0U;
    if (elapsed > (uint64_t)rt->burst_budget_ms) {
        /* The pump driver cuts at the budget; ticks may arrive late. */
        elapsed = (uint64_t)rt->burst_budget_ms;
    }
    rt->used_today_ul += (elapsed * (uint64_t)cfg->flow_ul_per_s) / 1000U;
}

pot_config_t watering_default_config(void)
{
    const pot_config_t cfg = {
        .enabled = true,
        .low_pct = 35U,
        .high_pct = 55U,
        .max_pump_ms = 10000U,
        .soak_ms = 30UL * 60UL * 1000UL,
        .daily_cap_ml = 500U,
        .flow_ul_per_s = 2000U,
    };
    return cfg;
}

bool watering_config_valid(const pot_config_t *cfg)
{
    bool ok = false;

    if (cfg != NULL) {
        ok = (cfg->low_pct >= 1U) && (cfg->high_pct <= 100U) &&
             (((uint32_t)cfg->low_pct + 5U) <= (uint32_t)cfg->high_pct) &&
             (cfg->max_pump_ms >= WATERING_MIN_BURST_MS) &&
             (cfg->max_pump_ms <= WATERING_ABS_MAX_PUMP_MS) && (cfg->soak_ms >= 10000U) &&
             (cfg->soak_ms <= (24UL * 3600UL * 1000UL)) && (cfg->daily_cap_ml >= 10U) &&
             (cfg->daily_cap_ml <= 20000U) && (cfg->flow_ul_per_s >= 100U) &&
             (cfg->flow_ul_per_s <= 100000U);
    }
    return ok;
}

void watering_init(watering_ctrl_t *ctrl, const pot_config_t cfg[WATERING_MAX_POTS],
                   uint64_t now_ms)
{
    if ((ctrl != NULL) && (cfg != NULL)) {
        (void)memset(ctrl, 0, sizeof(*ctrl));
        ctrl->active_pot = (int8_t)WATERING_NO_POT;
        for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
            ctrl->cfg[p] = cfg[p];
            if (!watering_config_valid(&ctrl->cfg[p])) {
                /* Never run with a broken config: fall back to defaults, disabled. */
                ctrl->cfg[p] = watering_default_config();
                ctrl->cfg[p].enabled = false;
            }
            enter_state(&ctrl->rt[p], ctrl->cfg[p].enabled ? POT_IDLE : POT_DISABLED, now_ms);
        }
    }
}

bool watering_set_config(watering_ctrl_t *ctrl, uint8_t pot, const pot_config_t *cfg,
                         uint64_t now_ms)
{
    bool ok = false;

    if ((ctrl != NULL) && (pot < WATERING_MAX_POTS) && watering_config_valid(cfg)) {
        ctrl->cfg[pot] = *cfg;
        if (cfg->enabled && (ctrl->rt[pot].state == POT_DISABLED)) {
            enter_state(&ctrl->rt[pot], POT_IDLE, now_ms);
        }
        ok = true;
    }
    return ok;
}

bool watering_request_manual(watering_ctrl_t *ctrl, uint8_t pot, uint32_t ms)
{
    bool ok = false;

    if ((ctrl != NULL) && (pot < WATERING_MAX_POTS) && (ms >= WATERING_MIN_BURST_MS)) {
        const pot_config_t *cfg = &ctrl->cfg[pot];
        pot_runtime_t *rt = &ctrl->rt[pot];
        if (cfg->enabled && !cap_reached(cfg, rt) && (rt->state != POT_SENSOR_FAULT) &&
            (rt->state != POT_WATERING)) {
            rt->manual_pending = true;
            rt->manual_ms = min_u32(ms, WATERING_ABS_MAX_PUMP_MS);
            ok = true;
        }
    }
    return ok;
}

uint32_t watering_used_today_ml(const watering_ctrl_t *ctrl, uint8_t pot)
{
    uint32_t ml = 0U;
    if ((ctrl != NULL) && (pot < WATERING_MAX_POTS)) {
        ml = (uint32_t)(ctrl->rt[pot].used_today_ul / 1000U);
    }
    return ml;
}

static void handle_day_rollover(watering_ctrl_t *ctrl, const watering_inputs_t *in,
                                watering_output_t *out)
{
    if (!ctrl->day_valid) {
        ctrl->day_index = in->day_index;
        ctrl->day_valid = true;
    } else if (in->day_index != ctrl->day_index) {
        ctrl->day_index = in->day_index;
        for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
            ctrl->rt[p].used_today_ul = 0U;
            ctrl->rt[p].bursts_today = 0U;
            if (ctrl->rt[p].state == POT_CAPPED) {
                enter_state(&ctrl->rt[p], POT_IDLE, in->now_ms);
            }
        }
        out->events |= WEV_DAY_ROLLOVER;
    } else {
        /* same day */
    }
}

static stop_reason_t active_stop_reason(const watering_ctrl_t *ctrl, const watering_inputs_t *in,
                                        uint8_t p)
{
    const pot_config_t *cfg = &ctrl->cfg[p];
    const pot_runtime_t *rt = &ctrl->rt[p];
    const uint64_t elapsed =
        (in->now_ms > rt->burst_start_ms) ? (in->now_ms - rt->burst_start_ms) : 0U;
    stop_reason_t reason = STOP_NONE;

    if (!cfg->enabled) {
        reason = STOP_DISABLED;
    } else if (in->pump_fault) {
        reason = STOP_PUMP_FAULT;
    } else if (!in->reservoir_ok) {
        reason = STOP_RESERVOIR;
    } else if (!in->moisture_valid[p]) {
        reason = STOP_SENSOR;
    } else if (!rt->burst_manual && (in->moisture_pct[p] >= cfg->high_pct)) {
        reason = STOP_REACHED_HIGH;
    } else if (elapsed >= (uint64_t)rt->burst_budget_ms) {
        reason = STOP_BURST_TIME;
    } else {
        reason = STOP_NONE;
    }
    return reason;
}

static void handle_active(watering_ctrl_t *ctrl, const watering_inputs_t *in,
                          watering_output_t *out)
{
    if (ctrl->active_pot != (int8_t)WATERING_NO_POT) {
        const uint8_t p = (uint8_t)ctrl->active_pot;
        const pot_config_t *cfg = &ctrl->cfg[p];
        pot_runtime_t *rt = &ctrl->rt[p];
        stop_reason_t reason = active_stop_reason(ctrl, in, p);

        if (reason == STOP_NONE) {
            const uint64_t elapsed = in->now_ms - rt->burst_start_ms;
            out->run_pot = (int8_t)p;
            out->run_budget_ms = rt->burst_budget_ms - (uint32_t)elapsed;
        } else {
            pot_state_t next;

            account_burst(cfg, rt, in->now_ms);
            if ((reason == STOP_BURST_TIME) && cap_reached(cfg, rt)) {
                reason = STOP_DAILY_CAP;
            }
            switch (reason) {
                case STOP_REACHED_HIGH:
                    next = POT_IDLE;
                    break;
                case STOP_DAILY_CAP:
                    next = POT_CAPPED;
                    out->events |= WEV_CAP_REACHED;
                    break;
                case STOP_SENSOR:
                    next = POT_SENSOR_FAULT;
                    out->events |= WEV_SENSOR_FAULT;
                    break;
                case STOP_DISABLED:
                    next = POT_DISABLED;
                    break;
                default:
                    /* Burst time, reservoir or pump fault: soak, then recheck. */
                    next = rt->burst_manual ? POT_IDLE : POT_SOAKING;
                    break;
            }
            rt->last_stop = reason;
            rt->last_watered_ms = in->now_ms;
            rt->burst_manual = false;
            enter_state(rt, next, in->now_ms);
            ctrl->active_pot = (int8_t)WATERING_NO_POT;
            ctrl->pump_rest_until_ms = in->now_ms + WATERING_PUMP_REST_MS;
            out->events |= WEV_BURST_STOP;
            out->event_pot = (int8_t)p;
            out->stop_reason = reason;
        }
    }
}

static void update_pot(watering_ctrl_t *ctrl, const watering_inputs_t *in, uint8_t p,
                       watering_output_t *out)
{
    const pot_config_t *cfg = &ctrl->cfg[p];
    pot_runtime_t *rt = &ctrl->rt[p];
    const uint8_t m = in->moisture_pct[p];

    if (rt->state == POT_WATERING) {
        return; /* owned by handle_active() */
    }
    if (!cfg->enabled) {
        if (rt->state != POT_DISABLED) {
            enter_state(rt, POT_DISABLED, in->now_ms);
        }
        rt->manual_pending = false;
        return;
    }
    if (rt->state == POT_DISABLED) {
        enter_state(rt, POT_IDLE, in->now_ms);
    }
    if (!in->moisture_valid[p]) {
        if (rt->state != POT_SENSOR_FAULT) {
            enter_state(rt, POT_SENSOR_FAULT, in->now_ms);
            out->events |= WEV_SENSOR_FAULT;
        }
        rt->manual_pending = false;
        return;
    }

    switch (rt->state) {
        case POT_SENSOR_FAULT:
            enter_state(rt, POT_IDLE, in->now_ms);
            break;
        case POT_IDLE:
            if (rt->manual_pending || (m < cfg->low_pct)) {
                enter_state(rt, cap_reached(cfg, rt) ? POT_CAPPED : POT_PENDING, in->now_ms);
            }
            break;
        case POT_PENDING:
            if (cap_reached(cfg, rt)) {
                rt->manual_pending = false;
                enter_state(rt, POT_CAPPED, in->now_ms);
            } else if (!rt->manual_pending && (m >= cfg->high_pct)) {
                enter_state(rt, POT_IDLE, in->now_ms);
            } else {
                /* keep waiting for the pump */
            }
            break;
        case POT_SOAKING:
            if (rt->manual_pending) {
                enter_state(rt, POT_PENDING, in->now_ms);
            } else if ((in->now_ms - rt->state_since_ms) >= (uint64_t)cfg->soak_ms) {
                if (m >= cfg->high_pct) {
                    enter_state(rt, POT_IDLE, in->now_ms);
                } else if (cap_reached(cfg, rt)) {
                    enter_state(rt, POT_CAPPED, in->now_ms);
                } else {
                    enter_state(rt, POT_PENDING, in->now_ms);
                }
            } else {
                /* still soaking */
            }
            break;
        case POT_CAPPED:
            rt->manual_pending = false;
            if (!cap_reached(cfg, rt)) {
                enter_state(rt, POT_IDLE, in->now_ms);
            }
            break;
        default:
            break;
    }
}

static void schedule_pump(watering_ctrl_t *ctrl, const watering_inputs_t *in,
                          watering_output_t *out)
{
    int8_t best = (int8_t)WATERING_NO_POT;

    if ((ctrl->active_pot != (int8_t)WATERING_NO_POT) || !in->reservoir_ok || in->pump_fault ||
        (in->now_ms < ctrl->pump_rest_until_ms)) {
        return;
    }
    /* Manual requests first, then the driest pot. */
    for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
        const pot_runtime_t *rt = &ctrl->rt[p];
        if (rt->state == POT_PENDING) {
            if (best == (int8_t)WATERING_NO_POT) {
                best = (int8_t)p;
            } else {
                const pot_runtime_t *b = &ctrl->rt[(uint8_t)best];
                const bool better_manual = rt->manual_pending && !b->manual_pending;
                const bool same_class = (rt->manual_pending == b->manual_pending);
                if (better_manual ||
                    (same_class && (in->moisture_pct[p] < in->moisture_pct[(uint8_t)best]))) {
                    best = (int8_t)p;
                }
            }
        }
    }
    if (best != (int8_t)WATERING_NO_POT) {
        const uint8_t p = (uint8_t)best;
        const pot_config_t *cfg = &ctrl->cfg[p];
        pot_runtime_t *rt = &ctrl->rt[p];
        uint32_t budget = min_u32(cfg->max_pump_ms, WATERING_ABS_MAX_PUMP_MS);

        if (rt->manual_pending) {
            budget = min_u32(rt->manual_ms, WATERING_ABS_MAX_PUMP_MS);
        }
        budget = min_u32(budget, ms_left_by_cap(cfg, rt));
        if (budget < WATERING_MIN_BURST_MS) {
            rt->manual_pending = false;
            enter_state(rt, POT_CAPPED, in->now_ms);
            out->events |= WEV_CAP_REACHED;
        } else {
            rt->burst_manual = rt->manual_pending;
            rt->manual_pending = false;
            rt->burst_start_ms = in->now_ms;
            rt->burst_budget_ms = budget;
            rt->bursts_today++;
            enter_state(rt, POT_WATERING, in->now_ms);
            ctrl->active_pot = (int8_t)p;
            out->run_pot = (int8_t)p;
            out->run_budget_ms = budget;
            out->events |= WEV_BURST_START;
            out->event_pot = (int8_t)p;
        }
    }
}

watering_output_t watering_step(watering_ctrl_t *ctrl, const watering_inputs_t *in)
{
    watering_output_t out = {
        .run_pot = (int8_t)WATERING_NO_POT,
        .run_budget_ms = 0U,
        .events = 0U,
        .event_pot = (int8_t)WATERING_NO_POT,
        .stop_reason = STOP_NONE,
        .dry_run_lockout = false,
    };

    if ((ctrl != NULL) && (in != NULL)) {
        out.dry_run_lockout = !in->reservoir_ok;
        if (out.dry_run_lockout && !ctrl->dry_run_prev) {
            out.events |= WEV_DRY_RUN;
        }
        ctrl->dry_run_prev = out.dry_run_lockout;

        handle_day_rollover(ctrl, in, &out);
        handle_active(ctrl, in, &out);
        for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
            update_pot(ctrl, in, p, &out);
        }
        schedule_pump(ctrl, in, &out);
    }
    return out;
}

const char *watering_state_str(pot_state_t state)
{
    static const char *const names[] = {
        "disabled", "idle", "pending", "watering", "soaking", "capped", "sensor_fault",
    };
    const char *s = "unknown";
    if ((uint32_t)state < (sizeof(names) / sizeof(names[0]))) {
        s = names[(uint32_t)state];
    }
    return s;
}

const char *watering_stop_str(stop_reason_t reason)
{
    static const char *const names[] = {
        "none",      "reached_high", "burst_time", "daily_cap",
        "reservoir", "sensor",       "pump_fault", "disabled",
    };
    const char *s = "unknown";
    if ((uint32_t)reason < (sizeof(names) / sizeof(names[0]))) {
        s = names[(uint32_t)reason];
    }
    return s;
}
