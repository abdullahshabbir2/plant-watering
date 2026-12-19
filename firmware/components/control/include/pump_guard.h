/**
 * @file pump_guard.h
 * @brief Independent safety layer for the pump: runtime limit and stall watchdog.
 *
 * The watering state machine already limits bursts, but a bug or a stalled
 * control task must never leave the pump running. The guard is evaluated
 * from a high priority timer that is independent of the control task:
 *
 *  - Runtime limit: any run longer than @c max_run_ms is cut (not latched).
 *  - Stall watchdog: while the pump runs, the control task must feed the
 *    guard at least every @c wdt_timeout_ms. If it does not, the pump is cut
 *    and a fault is latched until explicitly cleared.
 *
 * Pure logic; the ESP-IDF driver (pump.c) calls it with esp_timer time.
 */
#ifndef PUMP_GUARD_H
#define PUMP_GUARD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PUMP_GUARD_OK = 0,
    PUMP_GUARD_CUT_RUNTIME,  /**< run exceeded the hard limit */
    PUMP_GUARD_CUT_WATCHDOG, /**< control task stopped feeding: fault latched */
} pump_guard_verdict_t;

typedef struct {
    uint32_t max_run_ms;
    uint32_t wdt_timeout_ms;
    bool running;
    uint64_t start_ms;
    uint64_t last_feed_ms;
    bool fault_latched;
    uint32_t watchdog_trips;
    uint32_t runtime_trips;
} pump_guard_t;

void pump_guard_init(pump_guard_t *g, uint32_t max_run_ms, uint32_t wdt_timeout_ms);

/** True if the pump may be switched on (no latched fault). */
bool pump_guard_may_start(const pump_guard_t *g);

/** Record that the pump was switched on. Returns false (and records nothing) if latched. */
bool pump_guard_on_start(pump_guard_t *g, uint64_t now_ms);

/** Record that the pump was switched off. @return run time in ms of the finished run. */
uint32_t pump_guard_on_stop(pump_guard_t *g, uint64_t now_ms);

/** Called by the control task every iteration. */
void pump_guard_feed(pump_guard_t *g, uint64_t now_ms);

/**
 * @brief Evaluate the guard. Call periodically from an independent context.
 *
 * When the verdict is not PUMP_GUARD_OK the caller must cut the pump outputs
 * immediately and then call pump_guard_on_stop().
 */
pump_guard_verdict_t pump_guard_check(pump_guard_t *g, uint64_t now_ms);

/** Clear a latched watchdog fault (operator action or reboot). */
void pump_guard_clear_fault(pump_guard_t *g);

#ifdef __cplusplus
}
#endif

#endif /* PUMP_GUARD_H */
