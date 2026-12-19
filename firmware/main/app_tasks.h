/**
 * @file app_tasks.h
 * @brief Task entry points and priorities.
 *
 * Priorities (higher number runs first):
 *   esp_timer task (22): pump guard callback, independent of everything below
 *   control  (6): state machine, pump outputs, history logging
 *   sensor   (5): probe sampling and float switch debounce
 *   httpd    (5): dashboard / API (ESP-IDF default)
 *   main     (1): LED, setup button, OTA health window
 */
#ifndef APP_TASKS_H
#define APP_TASKS_H

#define SENSOR_TASK_PRIO   5
#define CONTROL_TASK_PRIO  6
#define SENSOR_TASK_STACK  4096
#define CONTROL_TASK_STACK 4096

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/** Set by main before the sensor task starts; the sensor task notifies it per sample. */
extern TaskHandle_t g_control_task;

void sensor_task(void *arg);
void control_task(void *arg);

#endif /* APP_TASKS_H */
