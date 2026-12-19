/**
 * @file web_server.c
 * @brief Dashboard, JSON API and token check.
 */
#include "web_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include "app_state.h"
#include "calib.h"
#include "history.h"
#include "ota.h"
#include "settings.h"
#include "sdkconfig.h"
#include "wifi_prov.h"

#define MAX_BODY    1024U
#define HISTORY_MAX 6048U /* six weeks at the default 10 min period */
#define CHUNK_SIZE  1024U

static const char *TAG = "web";

extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");
extern const uint8_t chart_js_start[] asm("_binary_chart_umd_min_js_start");
extern const uint8_t chart_js_end[] asm("_binary_chart_umd_min_js_end");

static httpd_handle_t s_server;

/* Linker symbols bracket each embedded file; compute the length via integers. */
static ssize_t embedded_len(const uint8_t *start, const uint8_t *end)
{
    return (ssize_t)((uintptr_t)end - (uintptr_t)start);
}

/* ---------- helpers ---------- */

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (txt == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_sendstr(req, txt);
    cJSON_free(txt);
    return err;
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *msg)
{
    char buf[160];
    (void)snprintf(buf, sizeof(buf), "{\"error\":\"%s\"}", msg);
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, buf);
}

static bool authorized(httpd_req_t *req)
{
    char hdr[64];
    app_settings_t s;
    bool ok = false;

    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) == ESP_OK) {
        settings_get(&s);
        ok = (strncmp(hdr, "Bearer ", 7U) == 0) && settings_token_equal(&hdr[7], s.api_token);
    }
    return ok;
}

/* Read and parse a JSON body. On failure an error response has been sent. */
static cJSON *read_json(httpd_req_t *req)
{
    char *buf;
    int got = 0;

    if ((req->content_len == 0U) || (req->content_len > MAX_BODY)) {
        (void)send_error(req, "400 Bad Request", "body must be 1..1024 bytes of JSON");
        return NULL;
    }
    buf = malloc(req->content_len + 1U);
    if (buf == NULL) {
        (void)send_error(req, "500 Internal Server Error", "out of memory");
        return NULL;
    }
    while (got < (int)req->content_len) {
        const int r = httpd_req_recv(req, &buf[got], req->content_len - (size_t)got);
        if (r <= 0) {
            free(buf);
            (void)send_error(req, "400 Bad Request", "read failed");
            return NULL;
        }
        got += r;
    }
    buf[got] = '\0';
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        (void)send_error(req, "400 Bad Request", "invalid JSON object");
        return NULL;
    }
    return root;
}

static int json_pot(const cJSON *root)
{
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(root, "pot");
    int pot = -1;
    if (cJSON_IsNumber(p) && (p->valuedouble >= 1.0) &&
        (p->valuedouble <= (double)WATERING_MAX_POTS)) {
        pot = p->valueint - 1;
    }
    return pot;
}

#define REQUIRE_AUTH(req)                                                                          \
    do {                                                                                           \
        if (!authorized(req)) {                                                                    \
            httpd_resp_set_hdr((req), "WWW-Authenticate", "Bearer");                               \
            return send_error((req), "401 Unauthorized", "missing or wrong API token");            \
        }                                                                                          \
    } while (0)

/* ---------- static files ---------- */

static esp_err_t index_get(httpd_req_t *req)
{
    if (wifi_prov_portal_active() && !wifi_prov_has_credentials()) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "/setup");
        return httpd_resp_send(req, NULL, 0);
    }
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, (const char *)index_html_start,
                           embedded_len(index_html_start, index_html_end));
}

static esp_err_t chart_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/javascript");
    httpd_resp_set_hdr(req, "Cache-Control", "public, max-age=604800");
    return httpd_resp_send(req, (const char *)chart_js_start,
                           embedded_len(chart_js_start, chart_js_end));
}

static esp_err_t health_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "ok");
}

/* ---------- status ---------- */

static esp_err_t status_get(httpd_req_t *req)
{
    app_live_t live;
    app_settings_t s;
    app_state_get(&live);
    settings_get(&s);

    cJSON *root = cJSON_CreateObject();
    const esp_app_desc_t *app = esp_app_get_description();
    cJSON_AddStringToObject(root, "fw", app->version);
    cJSON_AddNumberToObject(root, "uptime_s", (double)(esp_timer_get_time() / 1000000LL));
    cJSON_AddBoolToObject(root, "time_synced", live.time_synced);
    if (live.time_synced) {
        cJSON_AddNumberToObject(root, "time", (double)time(NULL));
    } else {
        cJSON_AddNullToObject(root, "time");
    }
    cJSON_AddNumberToObject(root, "heap_free", (double)esp_get_free_heap_size());

    cJSON *wifi = cJSON_AddObjectToObject(root, "wifi");
    cJSON_AddBoolToObject(wifi, "connected", live.wifi_connected);
    cJSON_AddBoolToObject(wifi, "portal", live.portal_active);
    cJSON_AddStringToObject(wifi, "ip", live.ip);
    cJSON_AddNumberToObject(wifi, "rssi", live.rssi);

    cJSON_AddBoolToObject(root, "reservoir_ok", live.reservoir_ok);
    cJSON_AddBoolToObject(root, "dry_run_lockout", live.dry_run_lockout);

    cJSON *pump = cJSON_AddObjectToObject(root, "pump");
    cJSON_AddBoolToObject(pump, "running", live.pump_running);
    if (live.pump_pot >= 0) {
        cJSON_AddNumberToObject(pump, "pot", live.pump_pot + 1);
    } else {
        cJSON_AddNullToObject(pump, "pot");
    }
    cJSON_AddBoolToObject(pump, "fault", live.pump_fault);
    cJSON_AddNumberToObject(pump, "watchdog_trips", live.pump_watchdog_trips);

    cJSON *pots = cJSON_AddArrayToObject(root, "pots");
    for (uint8_t p = 0U; p < WATERING_MAX_POTS; p++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", p + 1U);
        if (live.moisture_valid[p]) {
            cJSON_AddNumberToObject(o, "moisture", live.moisture[p]);
        } else {
            cJSON_AddNullToObject(o, "moisture");
        }
        cJSON_AddNumberToObject(o, "raw_mv", live.raw_mv[p]);
        cJSON_AddStringToObject(o, "sensor", calib_status_str(live.calib_status[p]));
        cJSON_AddBoolToObject(o, "calibrated", calib_is_user_set(p));
        cJSON_AddStringToObject(o, "state", watering_state_str(live.pot_state[p]));
        cJSON_AddNumberToObject(o, "low", s.pot[p].low_pct);
        cJSON_AddNumberToObject(o, "high", s.pot[p].high_pct);
        cJSON_AddNumberToObject(o, "used_today_ml", live.used_today_ml[p]);
        cJSON_AddNumberToObject(o, "daily_cap_ml", s.pot[p].daily_cap_ml);
        cJSON_AddNumberToObject(o, "bursts_today", live.bursts_today[p]);
        if (live.last_watered_unix[p] > 0) {
            cJSON_AddNumberToObject(o, "last_watered", (double)live.last_watered_unix[p]);
        } else {
            cJSON_AddNullToObject(o, "last_watered");
        }
        cJSON_AddStringToObject(o, "last_stop", watering_stop_str(live.last_stop[p]));
        cJSON_AddItemToArray(pots, o);
    }

    cJSON *hist = cJSON_AddObjectToObject(root, "history");
    cJSON_AddNumberToObject(hist, "records", history_count());
    cJSON_AddNumberToObject(hist, "capacity", history_capacity());
    cJSON_AddNumberToObject(hist, "period_s", s.log_period_s);

    cJSON *ota = cJSON_AddObjectToObject(root, "ota");
    cJSON_AddNumberToObject(ota, "progress", live.ota_progress);
    cJSON_AddStringToObject(ota, "status", live.ota_status);
    return send_json(req, root);
}

/* ---------- history ---------- */

typedef struct {
    httpd_req_t *req;
    char buf[CHUNK_SIZE];
    size_t len;
    uint32_t cutoff;
    bool cutoff_valid;
    uint32_t count;
    uint32_t max;
    bool failed;
} hist_ctx_t;

static void hist_flush(hist_ctx_t *c)
{
    if ((c->len > 0U) && !c->failed) {
        c->failed = (httpd_resp_send_chunk(c->req, c->buf, (ssize_t)c->len) != ESP_OK);
    }
    c->len = 0U;
}

static bool hist_cb(const hist_record_t *r, void *user)
{
    hist_ctx_t *c = user;
    char line[112];
    char m[3][5];

    if (c->cutoff_valid && ((r->flags & HIST_F_TIME_VALID) != 0U) && (r->ts < c->cutoff)) {
        return false;
    }
    for (size_t p = 0U; p < HIST_POTS; p++) {
        if (r->moisture[p] <= 100U) {
            (void)snprintf(m[p], sizeof(m[p]), "%u", r->moisture[p]);
        } else {
            (void)snprintf(m[p], sizeof(m[p]), "null");
        }
    }
    const int n = snprintf(line, sizeof(line), "%s[%u,%s,%s,%s,%u,%u,%u,%u]",
                           (c->count > 0U) ? "," : "", (unsigned)r->ts, m[0], m[1], m[2],
                           r->water_ml[0], r->water_ml[1], r->water_ml[2], r->flags);
    if ((n > 0) && ((size_t)n < sizeof(line))) {
        if ((c->len + (size_t)n) > sizeof(c->buf)) {
            hist_flush(c);
        }
        (void)memcpy(&c->buf[c->len], line, (size_t)n);
        c->len += (size_t)n;
    }
    c->count++;
    return !c->failed && (c->count < c->max);
}

static esp_err_t history_get(httpd_req_t *req)
{
    char query[64];
    char val[12];
    uint32_t hours = 24U;
    app_live_t live;
    hist_ctx_t *c = calloc(1U, sizeof(hist_ctx_t));

    if (c == NULL) {
        return send_error(req, "500 Internal Server Error", "out of memory");
    }
    if ((httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) &&
        (httpd_query_key_value(query, "hours", val, sizeof(val)) == ESP_OK)) {
        const long h = strtol(val, NULL, 10);
        hours = ((h >= 1L) && (h <= 24L * 60L)) ? (uint32_t)h : 24U;
    }
    app_state_get(&live);
    c->req = req;
    c->max = HISTORY_MAX;
    c->cutoff_valid = live.time_synced;
    if (live.time_synced) {
        c->cutoff = (uint32_t)time(NULL) - (hours * 3600U);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    (void)httpd_resp_sendstr_chunk(req, "{\"order\":\"newest_first\","
                                        "\"fields\":[\"ts\",\"m1\",\"m2\",\"m3\",\"w1\",\"w2\","
                                        "\"w3\",\"flags\"],\"records\":[");
    (void)history_foreach_newest(hist_cb, c);
    hist_flush(c);
    (void)httpd_resp_sendstr_chunk(req, "]}");
    const esp_err_t err = httpd_resp_sendstr_chunk(req, NULL);
    free(c);
    return err;
}

/* ---------- config ---------- */

static cJSON *settings_to_json(const app_settings_t *s)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "sample_period_s", s->sample_period_s);
    cJSON_AddNumberToObject(root, "log_period_s", s->log_period_s);
    cJSON_AddStringToObject(root, "tz", s->tz);
    cJSON_AddStringToObject(root, "hostname", s->hostname);
    cJSON_AddStringToObject(root, "ota_url", s->ota_url);
    cJSON *pots = cJSON_AddArrayToObject(root, "pots");
    for (size_t p = 0U; p < WATERING_MAX_POTS; p++) {
        const pot_config_t *c = &s->pot[p];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddBoolToObject(o, "enabled", c->enabled);
        cJSON_AddNumberToObject(o, "low", c->low_pct);
        cJSON_AddNumberToObject(o, "high", c->high_pct);
        cJSON_AddNumberToObject(o, "max_pump_s", (double)c->max_pump_ms / 1000.0);
        cJSON_AddNumberToObject(o, "soak_min", (double)c->soak_ms / 60000.0);
        cJSON_AddNumberToObject(o, "daily_cap_ml", c->daily_cap_ml);
        cJSON_AddNumberToObject(o, "flow_ml_per_s", (double)c->flow_ul_per_s / 1000.0);
        cJSON_AddItemToArray(pots, o);
    }
    return root;
}

static bool num_in(const cJSON *o, const char *key, double lo, double hi, double *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (v == NULL) {
        return true; /* absent: keep current value */
    }
    if (!cJSON_IsNumber(v) || (v->valuedouble < lo) || (v->valuedouble > hi)) {
        return false;
    }
    *out = v->valuedouble;
    return true;
}

static bool str_into(const cJSON *o, const char *key, char *dst, size_t cap)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (v == NULL) {
        return true;
    }
    if (!cJSON_IsString(v) || (strlen(v->valuestring) >= cap)) {
        return false;
    }
    (void)snprintf(dst, cap, "%s", v->valuestring);
    return true;
}

static bool merge_settings(const cJSON *in, app_settings_t *s)
{
    double v;
    bool ok = true;

    v = s->sample_period_s;
    ok = ok && num_in(in, "sample_period_s", 5, 3600, &v);
    s->sample_period_s = (uint16_t)v;
    v = s->log_period_s;
    ok = ok && num_in(in, "log_period_s", 60, 3600, &v);
    s->log_period_s = (uint16_t)v;
    ok = ok && str_into(in, "tz", s->tz, sizeof(s->tz));
    ok = ok && str_into(in, "hostname", s->hostname, sizeof(s->hostname));
    ok = ok && str_into(in, "ota_url", s->ota_url, sizeof(s->ota_url));

    const cJSON *pots = cJSON_GetObjectItemCaseSensitive(in, "pots");
    if (pots != NULL) {
        if (!cJSON_IsArray(pots) || (cJSON_GetArraySize(pots) > (int)WATERING_MAX_POTS)) {
            return false;
        }
        int idx = 0;
        const cJSON *o = NULL;
        cJSON_ArrayForEach(o, pots)
        {
            pot_config_t *c = &s->pot[idx];
            if (!cJSON_IsObject(o)) {
                return false;
            }
            const cJSON *en = cJSON_GetObjectItemCaseSensitive(o, "enabled");
            if (en != NULL) {
                if (!cJSON_IsBool(en)) {
                    return false;
                }
                c->enabled = cJSON_IsTrue(en);
            }
            v = c->low_pct;
            ok = ok && num_in(o, "low", 1, 99, &v);
            c->low_pct = (uint8_t)v;
            v = c->high_pct;
            ok = ok && num_in(o, "high", 2, 100, &v);
            c->high_pct = (uint8_t)v;
            v = (double)c->max_pump_ms / 1000.0;
            ok = ok && num_in(o, "max_pump_s", 0.5, 10, &v);
            c->max_pump_ms = (uint32_t)(v * 1000.0);
            v = (double)c->soak_ms / 60000.0;
            ok = ok && num_in(o, "soak_min", 0.2, 1440, &v);
            c->soak_ms = (uint32_t)(v * 60000.0);
            v = c->daily_cap_ml;
            ok = ok && num_in(o, "daily_cap_ml", 10, 20000, &v);
            c->daily_cap_ml = (uint32_t)v;
            v = (double)c->flow_ul_per_s / 1000.0;
            ok = ok && num_in(o, "flow_ml_per_s", 0.1, 100, &v);
            c->flow_ul_per_s = (uint32_t)(v * 1000.0);
            idx++;
        }
    }
    return ok;
}

static esp_err_t config_get(httpd_req_t *req)
{
    app_settings_t s;
    settings_get(&s);
    return send_json(req, settings_to_json(&s));
}

static esp_err_t config_post(httpd_req_t *req)
{
    REQUIRE_AUTH(req);
    cJSON *in = read_json(req);
    if (in == NULL) {
        return ESP_OK;
    }
    app_settings_t s;
    char why[64];
    settings_get(&s);
    const bool merged = merge_settings(in, &s);
    cJSON_Delete(in);
    if (!merged) {
        return send_error(req, "400 Bad Request", "field missing, wrong type or out of range");
    }
    if (!settings_apply(&s, why, sizeof(why))) {
        return send_error(req, "400 Bad Request", why);
    }
    (void)setenv("TZ", s.tz, 1);
    tzset();
    const ctrl_cmd_t cmd = {.type = CTRL_CMD_RELOAD_SETTINGS};
    (void)ctrl_cmd_post(&cmd);
    ESP_LOGI(TAG, "settings updated");
    return send_json(req, settings_to_json(&s));
}

/* ---------- actions ---------- */

static esp_err_t calibrate_post(httpd_req_t *req)
{
    REQUIRE_AUTH(req);
    cJSON *in = read_json(req);
    if (in == NULL) {
        return ESP_OK;
    }
    const int pot = json_pot(in);
    const cJSON *pt = cJSON_GetObjectItemCaseSensitive(in, "point");
    const bool dry = cJSON_IsString(pt) && (strcmp(pt->valuestring, "dry") == 0);
    const bool wet = cJSON_IsString(pt) && (strcmp(pt->valuestring, "wet") == 0);
    cJSON_Delete(in);
    if ((pot < 0) || (!dry && !wet)) {
        return send_error(req, "400 Bad Request", "need pot 1..3 and point dry|wet");
    }

    /* Ask for a fresh reading and wait for it. */
    EventGroupHandle_t ev = app_events();
    xEventGroupClearBits(ev, EVT_SENSORS_FRESH);
    xEventGroupSetBits(ev, EVT_SAMPLE_NOW);
    const EventBits_t bits =
        xEventGroupWaitBits(ev, EVT_SENSORS_FRESH, pdFALSE, pdTRUE, pdMS_TO_TICKS(3000));
    if ((bits & EVT_SENSORS_FRESH) == 0U) {
        return send_error(req, "503 Service Unavailable", "sensor read timed out");
    }
    app_live_t live;
    app_state_get(&live);
    const uint16_t mv = live.raw_mv[pot];
    const esp_err_t err = calib_capture((uint8_t)pot, dry, mv);
    if (err != ESP_OK) {
        return send_error(req, "409 Conflict",
                          "capture rejected: dry must be at least 300 mV above wet");
    }
    const calib_point_t c = calib_get((uint8_t)pot);
    cJSON *out = cJSON_CreateObject();
    cJSON_AddNumberToObject(out, "pot", pot + 1);
    cJSON_AddNumberToObject(out, "captured_mv", mv);
    cJSON_AddNumberToObject(out, "dry_mv", c.dry_mv);
    cJSON_AddNumberToObject(out, "wet_mv", c.wet_mv);
    return send_json(req, out);
}

static esp_err_t water_post(httpd_req_t *req)
{
    REQUIRE_AUTH(req);
    cJSON *in = read_json(req);
    if (in == NULL) {
        return ESP_OK;
    }
    const int pot = json_pot(in);
    const cJSON *sec = cJSON_GetObjectItemCaseSensitive(in, "seconds");
    const bool ok = (pot >= 0) && cJSON_IsNumber(sec) && (sec->valuedouble >= 0.5) &&
                    (sec->valuedouble <= 10.0);
    const uint32_t ms = ok ? (uint32_t)(sec->valuedouble * 1000.0) : 0U;
    cJSON_Delete(in);
    if (!ok) {
        return send_error(req, "400 Bad Request", "need pot 1..3 and seconds 0.5..10");
    }
    const ctrl_cmd_t cmd = {.type = CTRL_CMD_MANUAL_WATER, .pot = (uint8_t)pot, .arg = ms};
    if (!ctrl_cmd_post(&cmd)) {
        return send_error(req, "503 Service Unavailable", "control queue full");
    }
    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"queued\":true}");
}

static esp_err_t fault_clear_post(httpd_req_t *req)
{
    REQUIRE_AUTH(req);
    const ctrl_cmd_t cmd = {.type = CTRL_CMD_CLEAR_FAULTS};
    (void)ctrl_cmd_post(&cmd);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"cleared\":true}");
}

static esp_err_t ota_post(httpd_req_t *req)
{
    REQUIRE_AUTH(req);
    app_settings_t s;
    char url[SETTINGS_URL_LEN];
    settings_get(&s);
    (void)snprintf(url, sizeof(url), "%s", s.ota_url);
    if (req->content_len > 0U) {
        cJSON *in = read_json(req);
        if (in == NULL) {
            return ESP_OK;
        }
        const cJSON *u = cJSON_GetObjectItemCaseSensitive(in, "url");
        if (cJSON_IsString(u) && (strlen(u->valuestring) < sizeof(url))) {
            (void)snprintf(url, sizeof(url), "%s", u->valuestring);
        }
        cJSON_Delete(in);
    }
    const esp_err_t err = ota_start(url);
    if (err == ESP_ERR_INVALID_STATE) {
        return send_error(req, "409 Conflict", "update already running");
    }
    if (err != ESP_OK) {
        return send_error(req, "400 Bad Request", "https URL required");
    }
    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"started\":true}");
}

#if CONFIG_PW_DEBUG_ENDPOINTS
static esp_err_t debug_stall_post(httpd_req_t *req)
{
    REQUIRE_AUTH(req);
    cJSON *in = read_json(req);
    if (in == NULL) {
        return ESP_OK;
    }
    const cJSON *sec = cJSON_GetObjectItemCaseSensitive(in, "seconds");
    const bool ok = cJSON_IsNumber(sec) && (sec->valuedouble > 0.0) && (sec->valuedouble <= 10.0);
    const uint32_t ms = ok ? (uint32_t)(sec->valuedouble * 1000.0) : 0U;
    cJSON_Delete(in);
    if (!ok) {
        return send_error(req, "400 Bad Request", "seconds 0..10");
    }
    const ctrl_cmd_t cmd = {.type = CTRL_CMD_DEBUG_STALL, .arg = ms};
    (void)ctrl_cmd_post(&cmd);
    httpd_resp_set_status(req, "202 Accepted");
    return httpd_resp_sendstr(req, "{\"stalling\":true}");
}
#endif

/* ---------- server ---------- */

esp_err_t web_server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 20;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.lru_purge_enable = true;
    cfg.stack_size = 8192;
    cfg.max_open_sockets = 6;

    ESP_RETURN_ON_ERROR(httpd_start(&s_server, &cfg), TAG, "httpd_start");

    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = index_get},
        {.uri = "/index.html", .method = HTTP_GET, .handler = index_get},
        {.uri = "/chart.umd.min.js", .method = HTTP_GET, .handler = chart_get},
        {.uri = "/api/health", .method = HTTP_GET, .handler = health_get},
        {.uri = "/api/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/api/history", .method = HTTP_GET, .handler = history_get},
        {.uri = "/api/config", .method = HTTP_GET, .handler = config_get},
        {.uri = "/api/config", .method = HTTP_POST, .handler = config_post},
        {.uri = "/api/calibrate", .method = HTTP_POST, .handler = calibrate_post},
        {.uri = "/api/water", .method = HTTP_POST, .handler = water_post},
        {.uri = "/api/fault/clear", .method = HTTP_POST, .handler = fault_clear_post},
        {.uri = "/api/ota", .method = HTTP_POST, .handler = ota_post},
    };
    for (size_t i = 0U; i < (sizeof(uris) / sizeof(uris[0])); i++) {
        ESP_RETURN_ON_ERROR(httpd_register_uri_handler(s_server, &uris[i]), TAG, "uri %s",
                            uris[i].uri);
    }
#if CONFIG_PW_DEBUG_ENDPOINTS
    static const httpd_uri_t dbg = {
        .uri = "/api/debug/stall", .method = HTTP_POST, .handler = debug_stall_post};
    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(s_server, &dbg), TAG, "debug uri");
    ESP_LOGW(TAG, "debug endpoints enabled: not for production");
#endif
    ESP_RETURN_ON_ERROR(wifi_prov_register_http(s_server), TAG, "portal handlers");
    ESP_LOGI(TAG, "HTTP server on port %d", cfg.server_port);
    return ESP_OK;
}

httpd_handle_t web_server_handle(void)
{
    return s_server;
}
