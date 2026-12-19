set(WEB_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../web")

idf_component_register(
    SRCS "captive_dns.c" "http_util.c" "dns_server.c" "wifi_prov.c" "web_server.c" "ota.c"
    INCLUDE_DIRS "include"
    REQUIRES core sensors control storage esp_wifi esp_netif esp_event esp_http_server
             esp_http_client esp_https_ota app_update esp_app_format json nvs_flash lwip
             esp_timer mbedtls log
    EMBED_FILES "${WEB_DIR}/index.html" "${WEB_DIR}/vendor/chart.umd.min.js")
