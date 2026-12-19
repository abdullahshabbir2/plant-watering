/**
 * @file watering.h
 * @brief Per pot watering state machine with hysteresis, soak delay and a daily cap.
 *
 * The module is a pure function of its inputs: it never touches hardware or
 * clocks. The control task feeds it fresh sensor values and the current time
 * and applies the returned output to the pump driver. That keeps the whole
 * decision logic unit testable on the host.
 *
 * Behaviour per pot:
 *  - IDLE: moisture below @c low_pct requests water (PENDING).
 *  - PENDING: waits for the shared pump. Pots are granted in order of
 *    lowest moisture, one at a time, never while the reservoir is empty.
 *  - WATERING: a burst of at most @c max_pump_ms. Stops early when moisture
 *    reaches @c high_pct, the reservoir runs dry, the reading goes invalid or
 *    the daily cap is hit.
 *  - SOAKING: waits @c soak_ms for water to spread, then rechecks: still below
 *    @c high_pct means another burst, otherwise back to IDLE.
 *  - CAPPED: daily volume used up; cleared at the next day index.
 *  - SENSOR_FAULT: reading invalid; no watering until it recovers.
 */
#ifndef WATERING_H
#define WATERING_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WATERING_MAX_POTS 3U
/** Pause after any burst before the shared pump may start again. */
#define WATERING_PUMP_REST_MS 5000U
/** Hard ceiling applied even if a configuration asks for more. */
#define WATERING_ABS_MAX_PUMP_MS 10000U
/** Bursts shorter than this are not worth starting (valve and pump latency). */
#define WATERING_MIN_BURST_MS 500U

/** No pot selected. */
#define WATERING_NO_POT (-1)

typedef struct {
    bool enabled;
    uint8_t low_pct;        /**< start watering below this */
    uint8_t high_pct;       /**< stop watering at or above this */
    uint32_t max_pump_ms;   /**< longest single burst (clamped to 10 s) */
    uint32_t soak_ms;       /**< wait between bursts */
    uint32_t daily_cap_ml;  /**< volume limit per pot per day */
    uint32_t flow_ul_per_s; /**< calibrated flow through this pot's valve, microlitres/s */
} pot_config_t;

typedef enum {
    POT_DISABLED = 0,
    POT_IDLE,
    POT_PENDING,
    POT_WATERING,
    POT_SOAKING,
    POT_CAPPED,
    POT_SENSOR_FAULT,
} pot_state_t;

/** Why a burst ended. */
typedef enum {
    STOP_NONE = 0,
    STOP_REACHED_HIGH,
    STOP_BURST_TIME,
    STOP_DAILY_CAP,
    STOP_RESERVOIR,
    STOP_SENSOR,
    STOP_PUMP_FAULT,
    STOP_DISABLED,
} stop_reason_t;

typedef struct {
    pot_state_t state;
    uint64_t state_since_ms;
    uint64_t burst_start_ms;
    uint32_t burst_budget_ms;
    uint64_t used_today_ul; /**< microlitres, avoids rounding drift */
    uint32_t bursts_today;
    uint64_t last_watered_ms;
    stop_reason_t last_stop;
    bool manual_pending;
    uint32_t manual_ms;
    bool burst_manual;
} pot_runtime_t;

/** Snapshot of the world for one control tick. */
typedef struct {
    uint64_t now_ms;    /**< monotonic milliseconds */
    uint32_t day_index; /**< changes once per local day */
    bool moisture_valid[WATERING_MAX_POTS];
    uint8_t moisture_pct[WATERING_MAX_POTS];
    bool reservoir_ok; /**< false: float switch says empty */
    bool pump_fault;   /**< latched by the pump watchdog */
} watering_inputs_t;

/** Event flags raised during a tick, for logging and alerts. */
#define WEV_BURST_START  (1UL << 0)
#define WEV_BURST_STOP   (1UL << 1)
#define WEV_CAP_REACHED  (1UL << 2)
#define WEV_SENSOR_FAULT (1UL << 3)
#define WEV_DRY_RUN      (1UL << 4)
#define WEV_DAY_ROLLOVER (1UL << 5)

typedef struct {
    int8_t run_pot;            /**< pot whose valve and pump must be on, or WATERING_NO_POT */
    uint32_t run_budget_ms;    /**< time left in the current burst */
    uint32_t events;           /**< WEV_* flags */
    int8_t event_pot;          /**< pot the last start/stop event refers to */
    stop_reason_t stop_reason; /**< valid when WEV_BURST_STOP is set */
    bool dry_run_lockout;      /**< reservoir empty, watering blocked */
} watering_output_t;

typedef struct {
    pot_config_t cfg[WATERING_MAX_POTS];
    pot_runtime_t rt[WATERING_MAX_POTS];
    uint32_t day_index;
    bool day_valid;
    int8_t active_pot;
    uint64_t pump_rest_until_ms;
    bool dry_run_prev;
} watering_ctrl_t;

/** Sensible defaults: 35..55 %, 10 s bursts, 30 min soak, 500 ml/day, 2.0 ml/s. */
pot_config_t watering_default_config(void);

/** Initialise the controller. All pots start IDLE (or DISABLED). */
void watering_init(watering_ctrl_t *ctrl, const pot_config_t cfg[WATERING_MAX_POTS],
                   uint64_t now_ms);

/** Replace the configuration of one pot without losing its daily totals. */
bool watering_set_config(watering_ctrl_t *ctrl, uint8_t pot, const pot_config_t *cfg,
                         uint64_t now_ms);

/** Validate a configuration (thresholds ordered, limits sane). */
bool watering_config_valid(const pot_config_t *cfg);

/** Advance the state machine by one tick. */
watering_output_t watering_step(watering_ctrl_t *ctrl, const watering_inputs_t *in);

/**
 * @brief Request a manual burst (dashboard button).
 *
 * The burst still obeys the reservoir lockout, daily cap and 10 s limit.
 * @return false if the pot is unknown, disabled or capped.
 */
bool watering_request_manual(watering_ctrl_t *ctrl, uint8_t pot, uint32_t ms);

/** Water used today by @p pot in millilitres. */
uint32_t watering_used_today_ml(const watering_ctrl_t *ctrl, uint8_t pot);

/** Short state name for logs and the JSON API (never NULL). */
const char *watering_state_str(pot_state_t state);
/** Short stop reason name (never NULL). */
const char *watering_stop_str(stop_reason_t reason);

#ifdef __cplusplus
}
#endif

#endif /* WATERING_H */
