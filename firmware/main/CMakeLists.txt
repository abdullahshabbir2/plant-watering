idf_component_register(
    SRCS "main.c" "sensor_task.c" "control_task.c"
    INCLUDE_DIRS "."
    REQUIRES core sensors control storage net nvs_flash esp_timer esp_event esp_driver_gpio
             esp_system app_update esp_wifi)
