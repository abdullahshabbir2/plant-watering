idf_component_register(
    SRCS "median.c" "calib_math.c" "calib.c" "soil.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_adc esp_driver_gpio nvs_flash freertos log)
