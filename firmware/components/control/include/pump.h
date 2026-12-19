/**
 * @file pump.h
 * @brief Pump and valve MOSFET driver with an independent hardware-time guard.
 *
 * One shared 5 V pump feeds three pots through one solenoid valve each. A run
 * always opens exactly one valve before starting the pump and stops the pump
 * before closing the valve, so the pump never dead-heads against closed valves.
 *
 * Safety: an esp_timer callback (dispatched from the high priority esp_timer
 * task, independent of the control task) evaluates pump_guard every 100 ms and
 * cuts every output on a runtime overrun or a stalled control task.
 */
#ifndef PUMP_H
#define PUMP_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PUMP_VALVES 3U

typedef struct {
    bool running;
    int8_t pot;         /**< valve open, -1 if none */
    bool fault_latched; /**< stall watchdog tripped */
    bool inhibited;     /**< blocked (OTA in progress) */
    uint32_t watchdog_trips;
    uint32_t runtime_trips;
    uint32_t last_run_ms;
} pump_status_t;

/** Drive every output low, then start the guard timer. */
esp_err_t pump_init(void);

/**
 * @brief Open the valve of @p pot and start the pump.
 * Blocks for the valve opening delay (~100 ms). Refused while a fault is
 * latched or the driver is inhibited.
 */
esp_err_t pump_run(uint8_t pot);

/** Stop the pump, then close the valve. @return run time of this run in ms. */
uint32_t pump_stop(void);

/** Control task heartbeat; must be called at least every CONFIG_PW_PUMP_WDT_MS. */
void pump_feed(void);

void pump_get_status(pump_status_t *out);
void pump_clear_fault(void);
/** Inhibit stops the pump immediately and refuses new runs until released. */
void pump_inhibit(bool inhibit);

#ifdef __cplusplus
}
#endif

#endif /* PUMP_H */
