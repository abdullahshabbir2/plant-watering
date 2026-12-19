/**
 * @file wifi_prov.c
 * @brief Station mode, SoftAP captive portal provisioning and SNTP time sync.
 */
#include "wifi_prov.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"

#include "app_state.h"
#include "dns_server.h"
#include "http_util.h"
#include "settings.h"

#define FALLBACK_PORTAL_US (120LL * 1000000LL)
#define MAX_BACKOFF_S      60U
#define AP_IP_A            192U
#define AP_IP_B            168U
#define AP_IP_C            4U
#define AP_IP_D            1U

static const char *TAG = "wifi";
static const char *NS = "wifi";

static esp_netif_t *s_sta;
static esp_netif_t *s_ap;
static bool s_have_creds;
static bool s_portal;
static uint32_t s_attempt;
static esp_timer_handle_t s_retry_timer;
static esp_timer_handle_t s_fallback_timer;
static esp_timer_handle_t s_reboot_timer;
static char s_ap_ssid[24];

/* ---------- credential storage ---------- */

static bool creds_load(char ssid[33], char pass[65])
{
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        size_t ls = 33U;
        size_t lp = 65U;
        ok = (nvs_get_str(h, "ssid", ssid, &ls) == ESP_OK) &&
             (nvs_get_str(h, "pass", pass, &lp) == ESP_OK) && (ssid[0] != '\0');
        nvs_close(h);
    }
    return ok;
}

static esp_err_t creds_save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "nvs open");
    esp_err_t err = nvs_set_str(h, "ssid", ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(h, "pass", pass);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t wifi_prov_forget(void)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NS, NVS_READWRITE, &h), TAG, "nvs open");
    esp_err_t err = nvs_erase_all(h);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    s_have_creds = false;
    return err;
}

bool wifi_prov_has_credentials(void)
{
    return s_have_creds;
}

bool wifi_prov_portal_active(void)
{
    return s_portal;
}

/* ---------- live state helpers ---------- */

typedef struct {
    bool connected;
    bool portal;
    const char *ip;
} net_update_t;

static void apply_net(app_live_t *live, void *ctx)
{
    const net_update_t *u = ctx;
    live->wifi_connected = u->connected;
    live->portal_active = u->portal;
    if (u->ip != NULL) {
        (void)snprintf(live->ip, sizeof(live->ip), "%s", u->ip);
    } else if (!u->connected) {
        live->ip[0] = '\0';
        live->rssi = 0;
    } else {
        /* keep */
    }
}

static void publish(bool connected, const char *ip)
{
    net_update_t u = {.connected = connected, .portal = s_portal, .ip = ip};
    app_state_update(apply_net, &u);
    if (connected) {
        xEventGroupSetBits(app_events(), EVT_WIFI_CONNECTED);
    } else {
        xEventGroupClearBits(app_events(), EVT_WIFI_CONNECTED);
    }
}

/* ---------- portal ---------- */

static void start_portal(void)
{
    if (s_portal) {
        return;
    }
    uint8_t mac[6];
    (void)esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    (void)snprintf(s_ap_ssid, sizeof(s_ap_ssid), "PlantWater-%02X%02X", mac[4], mac[5]);

    wifi_config_t ap = {0};
    (void)snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "%s", s_ap_ssid);
    ap.ap.ssid_len = (uint8_t)strlen(s_ap_ssid);
    ap.ap.channel = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_OPEN; /* setup only; closed again after provisioning */

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    const uint8_t ip[4] = {AP_IP_A, AP_IP_B, AP_IP_C, AP_IP_D};
    (void)dns_server_start(ip);
    s_portal = true;
    xEventGroupSetBits(app_events(), EVT_PORTAL_ACTIVE);
    publish(false, NULL);
    ESP_LOGW(TAG, "setup portal open: join \"%s\" and browse to http://192.168.4.1/setup",
             s_ap_ssid);
}

static void stop_portal(void)
{
    if (s_portal) {
        dns_server_stop();
        (void)esp_wifi_set_mode(WIFI_MODE_STA);
        s_portal = false;
        xEventGroupClearBits(app_events(), EVT_PORTAL_ACTIVE);
        ESP_LOGI(TAG, "setup portal closed");
    }
}

/* ---------- station ---------- */

static void retry_cb(void *arg)
{
    (void)arg;
    if (s_have_creds) {
        (void)esp_wifi_connect();
    }
}

static void fallback_cb(void *arg)
{
    (void)arg;
    if ((xEventGroupGetBits(app_events()) & EVT_WIFI_CONNECTED) == 0U) {
        ESP_LOGW(TAG, "network unreachable for 2 min, opening the setup portal as well");
        start_portal();
    }
}

static void reboot_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_START) {
            if (s_have_creds) {
                (void)esp_wifi_connect();
            }
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            const wifi_event_sta_disconnected_t *d = data;
            publish(false, NULL);
            if (s_have_creds) {
                uint32_t delay_s = 1U << ((s_attempt < 6U) ? s_attempt : 6U);
                if (delay_s > MAX_BACKOFF_S) {
                    delay_s = MAX_BACKOFF_S;
                }
                s_attempt++;
                ESP_LOGW(TAG, "disconnected (reason %d), retry %u in %u s", d->reason,
                         (unsigned)s_attempt, (unsigned)delay_s);
                (void)esp_timer_stop(s_retry_timer);
                (void)esp_timer_start_once(s_retry_timer, (uint64_t)delay_s * 1000000ULL);
            }
        } else if (id == WIFI_EVENT_AP_STACONNECTED) {
            ESP_LOGI(TAG, "client joined the setup AP");
        } else {
            /* ignored */
        }
    } else if ((base == IP_EVENT) && (id == IP_EVENT_STA_GOT_IP)) {
        const ip_event_got_ip_t *e = data;
        char ip[16];
        (void)snprintf(ip, sizeof(ip), IPSTR, IP2STR(&e->ip_info.ip));
        s_attempt = 0U;
        (void)esp_timer_stop(s_fallback_timer);
        stop_portal();
        publish(true, ip);
        ESP_LOGI(TAG, "connected, ip %s", ip);
    } else {
        /* ignored */
    }
}

static void on_time_sync(struct timeval *tv)
{
    (void)tv;
    xEventGroupSetBits(app_events(), EVT_TIME_SYNCED);
    ESP_LOGI(TAG, "time synchronised");
}

esp_err_t wifi_prov_start(const char *hostname, const char *tz)
{
    char ssid[33] = {0};
    char pass[65] = {0};

    s_sta = esp_netif_create_default_wifi_sta();
    s_ap = esp_netif_create_default_wifi_ap();
    ESP_RETURN_ON_FALSE((s_sta != NULL) && (s_ap != NULL), ESP_FAIL, TAG, "netif");
    if (hostname != NULL) {
        (void)esp_netif_set_hostname(s_sta, hostname);
    }

    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "init");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "storage");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                            on_wifi_event, NULL, NULL),
                        TAG, "wifi handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                            on_wifi_event, NULL, NULL),
                        TAG, "ip handler");

    const esp_timer_create_args_t retry = {.callback = retry_cb, .name = "wifi_retry"};
    const esp_timer_create_args_t fallback = {.callback = fallback_cb, .name = "wifi_fallback"};
    const esp_timer_create_args_t reboot = {.callback = reboot_cb, .name = "wifi_reboot"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&retry, &s_retry_timer), TAG, "timer");
    ESP_RETURN_ON_ERROR(esp_timer_create(&fallback, &s_fallback_timer), TAG, "timer");
    ESP_RETURN_ON_ERROR(esp_timer_create(&reboot, &s_reboot_timer), TAG, "timer");

    s_have_creds = creds_load(ssid, pass);
    if (s_have_creds) {
        wifi_config_t sta = {0};
        /* Fields are fixed size and need not be NUL terminated at full length. */
        memcpy(sta.sta.ssid, ssid, strnlen(ssid, sizeof(sta.sta.ssid)));
        memcpy(sta.sta.password, pass, strnlen(pass, sizeof(sta.sta.password)));
        sta.sta.threshold.authmode = (pass[0] != '\0') ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        sta.sta.pmf_cfg.capable = true;
        ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
        ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &sta), TAG, "config");
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
        (void)esp_timer_start_once(s_fallback_timer, FALLBACK_PORTAL_US);
        ESP_LOGI(TAG, "connecting to \"%s\"", ssid);
    } else {
        ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_APSTA), TAG, "mode");
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
        start_portal();
    }
    memset(pass, 0, sizeof(pass));

    if (tz != NULL) {
        (void)setenv("TZ", tz, 1);
        tzset();
    }
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    sntp.sync_cb = on_time_sync;
    ESP_RETURN_ON_ERROR(esp_netif_sntp_init(&sntp), TAG, "sntp");
    return ESP_OK;
}

/* ---------- HTTP: setup page ---------- */

static const char SETUP_HTML[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Plant watering setup</title><style>"
    "body{font-family:system-ui,sans-serif;max-width:420px;margin:2em auto;padding:0 1em}"
    "input,select,button{width:100%;padding:.6em;margin:.3em 0 1em;font-size:1em;"
    "box-sizing:border-box}button{background:#2e7d32;color:#fff;border:0;border-radius:4px}"
    "</style></head><body><h2>Plant watering setup</h2>"
    "<form method=post action=/setup/save>"
    "<label>Network</label><select id=s onchange=\"n.value=this.value\">"
    "<option value=''>scanning...</option></select>"
    "<label>SSID</label><input id=n name=ssid maxlength=32 required>"
    "<label>Password</label><input name=pass type=password maxlength=63>"
    "<button>Save and reboot</button></form><script>"
    "fetch('/setup/scan').then(r=>r.json()).then(l=>{const s=document.getElementById('s');"
    "s.innerHTML='<option value=\"\">choose...</option>';l.forEach(a=>{const o="
    "document.createElement('option');o.value=a.ssid;o.textContent=a.ssid+' ('+a.rssi+' dBm)';"
    "s.appendChild(o);});});</script></body></html>";

static esp_err_t setup_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, SETUP_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t scan_get(httpd_req_t *req)
{
    uint16_t n = 16U;
    wifi_ap_record_t recs[16];
    char item[96];
    char esc[72];

    httpd_resp_set_type(req, "application/json");
    if ((esp_wifi_scan_start(NULL, true) != ESP_OK) ||
        (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK)) {
        return httpd_resp_sendstr(req, "[]");
    }
    (void)httpd_resp_sendstr_chunk(req, "[");
    for (uint16_t i = 0U; i < n; i++) {
        /* JSON string escaping for quotes and backslashes; drop control chars. */
        size_t o = 0U;
        for (const char *p = (const char *)recs[i].ssid; (*p != '\0') && (o + 2U < sizeof(esc));
             p++) {
            if ((*p == '"') || (*p == '\\')) {
                esc[o++] = '\\';
                esc[o++] = *p;
            } else if ((unsigned char)*p >= 0x20U) {
                esc[o++] = *p;
            } else {
                /* skip */
            }
        }
        esc[o] = '\0';
        (void)snprintf(item, sizeof(item), "%s{\"ssid\":\"%s\",\"rssi\":%d}", (i > 0U) ? "," : "",
                       esc, recs[i].rssi);
        (void)httpd_resp_sendstr_chunk(req, item);
    }
    (void)httpd_resp_sendstr_chunk(req, "]");
    return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t save_post(httpd_req_t *req)
{
    char body[256];
    char ssid[33];
    char pass[65];

    if ((req->content_len == 0U) || (req->content_len >= sizeof(body))) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad form");
    }
    int got = 0;
    while (got < (int)req->content_len) {
        const int r = httpd_req_recv(req, &body[got], req->content_len - (size_t)got);
        if (r <= 0) {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "read failed");
        }
        got += r;
    }
    body[got] = '\0';
    if (!http_form_get(body, "ssid", ssid, sizeof(ssid)) || (ssid[0] == '\0') ||
        !http_form_get(body, "pass", pass, sizeof(pass))) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid required");
    }
    const size_t pl = strlen(pass);
    if ((pl != 0U) && ((pl < 8U) || (pl > 63U))) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "WPA2 password: 8 to 63 chars");
    }
    if (creds_save(ssid, pass) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "save failed");
    }
    memset(pass, 0, sizeof(pass));

    app_settings_t s;
    char page[1024];
    char ssid_html[200];
    settings_get(&s);
    (void)http_html_escape(ssid, ssid_html, sizeof(ssid_html));
    (void)snprintf(page, sizeof(page),
                   "<!doctype html><html><head><meta charset=utf-8>"
                   "<meta name=viewport content='width=device-width,initial-scale=1'></head>"
                   "<body style='font-family:system-ui;max-width:420px;margin:2em auto'>"
                   "<h2>Saved</h2><p>Rebooting and joining <b>%s</b>.</p>"
                   "<p>Then open <b>http://%s/</b> (the DHCP host name) or the address your router "
                   "assigns. The serial log prints it too.</p>"
                   "<p>API token for changes from the dashboard (keep it private):</p>"
                   "<pre style='word-break:break-all'>%s</pre></body></html>",
                   ssid_html, s.hostname, s.api_token);
    httpd_resp_set_type(req, "text/html");
    (void)httpd_resp_sendstr(req, page);
    ESP_LOGI(TAG, "credentials saved for \"%s\", rebooting", ssid);
    (void)esp_timer_start_once(s_reboot_timer, 3000000ULL);
    return ESP_OK;
}

/* Any unknown URL while the portal is open (OS connectivity probes) goes to /setup. */
static esp_err_t not_found(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    if (s_portal) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/setup");
        return httpd_resp_send(req, NULL, 0);
    }
    return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
}

esp_err_t wifi_prov_register_http(httpd_handle_t server)
{
    static const httpd_uri_t uris[] = {
        {.uri = "/setup", .method = HTTP_GET, .handler = setup_get},
        {.uri = "/setup/scan", .method = HTTP_GET, .handler = scan_get},
        {.uri = "/setup/save", .method = HTTP_POST, .handler = save_post},
    };
    for (size_t i = 0U; i < (sizeof(uris) / sizeof(uris[0])); i++) {
        ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &uris[i]), TAG, "uri");
    }
    return httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, not_found);
}
