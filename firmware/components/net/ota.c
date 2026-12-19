/**
 * @file ota.c
 * @brief esp_https_ota with certificate bundle, version checks and rollback.
 */
#include "ota.h"

#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_state.h"

static const char *TAG = "ota";

static char s_url[192];
static volatile bool s_busy;
static bool s_pending;

typedef struct {
    uint8_t progress;
    const char *status;
} ota_update_t;

static void apply_ota(app_live_t *live, void *ctx)
{
    const ota_update_t *u = ctx;
    live->ota_progress = u->progress;
    (void)snprintf(live->ota_status, sizeof(live->ota_status), "%s", u->status);
}

static void report(uint8_t progress, const char *status)
{
    ota_update_t u = {.progress = progress, .status = status};
    app_state_update(apply_ota, &u);
}

static void inhibit_pump(bool on)
{
    const ctrl_cmd_t cmd = {.type = CTRL_CMD_INHIBIT, .pot = 0U, .arg = on ? 1U : 0U};
    (void)ctrl_cmd_post(&cmd);
}

bool ota_boot_check(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    const esp_app_desc_t *app = esp_app_get_description();

    if ((running != NULL) && (esp_ota_get_state_partition(running, &state) == ESP_OK)) {
        s_pending = (state == ESP_OTA_IMG_PENDING_VERIFY);
    }
    ESP_LOGI(TAG, "running %s v%s from %s%s", app->project_name, app->version,
             (running != NULL) ? running->label : "?", s_pending ? " (pending verify)" : "");
    return s_pending;
}

void ota_confirm(bool healthy)
{
    if (!s_pending) {
        return;
    }
    if (healthy) {
        if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
            ESP_LOGI(TAG, "new image passed the health check, rollback cancelled");
            s_pending = false;
        }
    } else {
        ESP_LOGE(TAG, "new image failed the health check, rolling back");
        (void)esp_ota_mark_app_invalid_rollback_and_reboot();
    }
}

static esp_err_t validate_header(esp_https_ota_handle_t h)
{
    esp_app_desc_t incoming;
    const esp_app_desc_t *running = esp_app_get_description();

    ESP_RETURN_ON_ERROR(esp_https_ota_get_img_desc(h, &incoming), TAG, "image header");
    ESP_RETURN_ON_FALSE(
        strncmp(incoming.project_name, running->project_name, sizeof(incoming.project_name)) == 0,
        ESP_ERR_INVALID_VERSION, TAG, "image is for project '%s'", incoming.project_name);
    ESP_RETURN_ON_FALSE(strncmp(incoming.version, running->version, sizeof(incoming.version)) != 0,
                        ESP_ERR_INVALID_VERSION, TAG, "version %s already running",
                        incoming.version);
    ESP_LOGI(TAG, "updating %s -> %s", running->version, incoming.version);
    return ESP_OK;
}

static void ota_task(void *arg)
{
    (void)arg;
    esp_https_ota_handle_t h = NULL;
    esp_err_t err;

    inhibit_pump(true);
    vTaskDelay(pdMS_TO_TICKS(500)); /* let the control task stop the pump cleanly */
    report(0U, "downloading");

    const esp_http_client_config_t http = {
        .url = s_url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .keep_alive_enable = true,
    };
    const esp_https_ota_config_t cfg = {.http_config = &http};

    err = esp_https_ota_begin(&cfg, &h);
    if (err == ESP_OK) {
        err = validate_header(h);
    }
    while (err == ESP_OK) {
        err = esp_https_ota_perform(h);
        if (err != ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
            break;
        }
        const int total = esp_https_ota_get_image_size(h);
        const int done = esp_https_ota_get_image_len_read(h);
        if (total > 0) {
            report((uint8_t)((done * 100) / total), "downloading");
        }
        err = ESP_OK;
    }
    if ((err == ESP_OK) && !esp_https_ota_is_complete_data_received(h)) {
        err = ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK) {
        err = esp_https_ota_finish(h);
        h = NULL;
    } else if (h != NULL) {
        (void)esp_https_ota_abort(h);
    } else {
        /* begin failed */
    }

    if (err == ESP_OK) {
        report(100U, "installed, rebooting");
        ESP_LOGI(TAG, "update installed, rebooting into the new slot");
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
    }
    ESP_LOGE(TAG, "update failed: %s", esp_err_to_name(err));
    report(0U, esp_err_to_name(err));
    inhibit_pump(false);
    s_busy = false;
    vTaskDelete(NULL);
}

esp_err_t ota_start(const char *url)
{
    ESP_RETURN_ON_FALSE((url != NULL) && (strncmp(url, "https://", 8U) == 0) &&
                            (strlen(url) < sizeof(s_url)),
                        ESP_ERR_INVALID_ARG, TAG, "https URL required");
    ESP_RETURN_ON_FALSE(!s_busy, ESP_ERR_INVALID_STATE, TAG, "update already running");
    s_busy = true;
    (void)snprintf(s_url, sizeof(s_url), "%s", url);
    if (xTaskCreate(ota_task, "ota", 8192, NULL, 3, NULL) != pdPASS) {
        s_busy = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool ota_in_progress(void)
{
    return s_busy;
}
