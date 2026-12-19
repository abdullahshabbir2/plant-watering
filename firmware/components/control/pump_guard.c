/**
 * @file pump_guard.c
 * @brief Pump runtime limit and stall watchdog (pure logic).
 */
#include "pump_guard.h"

#include <stddef.h>
#include <string.h>

void pump_guard_init(pump_guard_t *g, uint32_t max_run_ms, uint32_t wdt_timeout_ms)
{
    if (g != NULL) {
        (void)memset(g, 0, sizeof(*g));
        g->max_run_ms = max_run_ms;
        g->wdt_timeout_ms = wdt_timeout_ms;
    }
}

bool pump_guard_may_start(const pump_guard_t *g)
{
    return (g != NULL) && !g->fault_latched;
}

bool pump_guard_on_start(pump_guard_t *g, uint64_t now_ms)
{
    bool ok = false;
    if (pump_guard_may_start(g)) {
        g->running = true;
        g->start_ms = now_ms;
        g->last_feed_ms = now_ms;
        ok = true;
    }
    return ok;
}

uint32_t pump_guard_on_stop(pump_guard_t *g, uint64_t now_ms)
{
    uint32_t run_ms = 0U;
    if ((g != NULL) && g->running) {
        const uint64_t d = (now_ms > g->start_ms) ? (now_ms - g->start_ms) : 0U;
        run_ms = (d > (uint64_t)UINT32_MAX) ? UINT32_MAX : (uint32_t)d;
        g->running = false;
    }
    return run_ms;
}

void pump_guard_feed(pump_guard_t *g, uint64_t now_ms)
{
    if (g != NULL) {
        g->last_feed_ms = now_ms;
    }
}

pump_guard_verdict_t pump_guard_check(pump_guard_t *g, uint64_t now_ms)
{
    pump_guard_verdict_t v = PUMP_GUARD_OK;

    if ((g != NULL) && g->running) {
        const uint64_t run = (now_ms > g->start_ms) ? (now_ms - g->start_ms) : 0U;
        const uint64_t since_feed = (now_ms > g->last_feed_ms) ? (now_ms - g->last_feed_ms) : 0U;

        if (since_feed > (uint64_t)g->wdt_timeout_ms) {
            g->fault_latched = true;
            g->watchdog_trips++;
            v = PUMP_GUARD_CUT_WATCHDOG;
        } else if (run > (uint64_t)g->max_run_ms) {
            g->runtime_trips++;
            v = PUMP_GUARD_CUT_RUNTIME;
        } else {
            v = PUMP_GUARD_OK;
        }
    }
    return v;
}

void pump_guard_clear_fault(pump_guard_t *g)
{
    if (g != NULL) {
        g->fault_latched = false;
    }
}
