/**
 * @file app_state.c
 * @brief Shared live state, event group and control command queue.
 */
#include "app_state.h"

#include <string.h>

#include "freertos/semphr.h"

static SemaphoreHandle_t s_lock;
static EventGroupHandle_t s_events;
static QueueHandle_t s_cmds;
static app_live_t s_live;

void app_state_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_events = xEventGroupCreate();
    s_cmds = xQueueCreate(8, sizeof(ctrl_cmd_t));
    configASSERT(s_lock && s_events && s_cmds);
    memset(&s_live, 0, sizeof(s_live));
    s_live.reservoir_ok = true;
    s_live.pump_pot = (int8_t)WATERING_NO_POT;
    strncpy(s_live.ota_status, "idle", sizeof(s_live.ota_status) - 1U);
}

EventGroupHandle_t app_events(void)
{
    return s_events;
}

void app_state_get(app_live_t *out)
{
    if (out != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        *out = s_live;
        xSemaphoreGive(s_lock);
    }
}

void app_state_update(void (*fn)(app_live_t *live, void *ctx), void *ctx)
{
    if (fn != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        fn(&s_live, ctx);
        xSemaphoreGive(s_lock);
    }
}

bool ctrl_cmd_post(const ctrl_cmd_t *cmd)
{
    return (cmd != NULL) && (xQueueSend(s_cmds, cmd, 0) == pdTRUE);
}

bool ctrl_cmd_receive(ctrl_cmd_t *cmd, TickType_t timeout)
{
    return (cmd != NULL) && (xQueueReceive(s_cmds, cmd, timeout) == pdTRUE);
}
