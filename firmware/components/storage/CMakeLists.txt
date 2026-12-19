idf_component_register(
    SRCS "history_ring.c" "history.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_partition freertos log)
