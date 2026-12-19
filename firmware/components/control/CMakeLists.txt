idf_component_register(
    SRCS "watering.c" "pump_guard.c" "pump.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_gpio esp_timer freertos log)
