/**
 * @file app_state.h
 * @brief Live state shared between tasks, the event group and the control command queue.
 *
 * Writers update the snapshot under a mutex; readers (web server) copy it out.
 * The web server never touches the control state machine directly: it posts
 * commands to the control task through a queue.
 */
#ifndef APP_STATE_H
#define APP_STATE_H

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"

#include "calib_math.h"
#include "watering.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Event group bits */
#define EVT_WIFI_CONNECTED BIT0
#define EVT_TIME_SYNCED    BIT1
#define EVT_SENSORS_FRESH  BIT2 /**< sensor task published a new reading */
#define EVT_FAST_SAMPLE    BIT3 /**< control task asks for 1 s sampling (pump running) */
#define EVT_CONTROL_ALIVE  BIT4 /**< control task completed at least one cycle */
#define EVT_PORTAL_ACTIVE  BIT5
#define EVT_SAMPLE_NOW     BIT6 /**< take a reading immediately (calibration) */

typedef struct {
    /* sensors */
    uint16_t raw_mv[WATERING_MAX_POTS];
    uint8_t moisture[WATERING_MAX_POTS];
    bool moisture_valid[WATERING_MAX_POTS];
    calib_status_t calib_status[WATERING_MAX_POTS];
    bool reservoir_ok;
    uint32_t sensor_reads;
    uint32_t sensor_errors;
    int64_t last_sample_us;
    /* control */
    pot_state_t pot_state[WATERING_MAX_POTS];
    uint32_t used_today_ml[WATERING_MAX_POTS];
    uint32_t bursts_today[WATERING_MAX_POTS];
    int64_t last_watered_unix[WATERING_MAX_POTS];
    stop_reason_t last_stop[WATERING_MAX_POTS];
    bool pump_running;
    int8_t pump_pot;
    bool pump_fault;
    uint32_t pump_watchdog_trips;
    bool dry_run_lockout;
    uint32_t history_records;
    /* network */
    bool wifi_connected;
    bool portal_active;
    bool time_synced;
    int8_t rssi;
    char ip[16];
    /* OTA */
    uint8_t ota_progress;
    char ota_status[48];
} app_live_t;

typedef enum {
    CTRL_CMD_MANUAL_WATER = 0, /**< pot, arg = milliseconds */
    CTRL_CMD_RELOAD_SETTINGS,  /**< settings changed, re-apply pot configs */
    CTRL_CMD_CLEAR_FAULTS,     /**< clear latched pump watchdog fault */
    CTRL_CMD_INHIBIT,          /**< arg 1: stop and block the pump (OTA in progress) */
    CTRL_CMD_DEBUG_STALL,      /**< test builds only: block the control task for arg ms */
} ctrl_cmd_type_t;

typedef struct {
    ctrl_cmd_type_t type;
    uint8_t pot;
    uint32_t arg;
} ctrl_cmd_t;

void app_state_init(void);
EventGroupHandle_t app_events(void);

/** Copy the current snapshot. */
void app_state_get(app_live_t *out);

/** Run @p fn with exclusive access to the snapshot. Keep it short. */
void app_state_update(void (*fn)(app_live_t *live, void *ctx), void *ctx);

/** Post a command to the control task (non blocking). */
bool ctrl_cmd_post(const ctrl_cmd_t *cmd);
/** Control task side: receive with timeout. */
bool ctrl_cmd_receive(ctrl_cmd_t *cmd, TickType_t timeout);

#ifdef __cplusplus
}
#endif

#endif /* APP_STATE_H */
