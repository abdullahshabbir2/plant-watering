idf_component_register(
    SRCS "settings_logic.c" "settings.c" "app_state.c"
    INCLUDE_DIRS "include"
    REQUIRES control sensors freertos nvs_flash esp_hw_support log)
