idf_component_register(
    SRCS "face_config.c" "watch_face.cpp" "clock_keep.cpp"
    INCLUDE_DIRS "include"
    REQUIRES lvgl__lvgl
    PRIV_REQUIRES amoled_display pcf85063a espressif__cjson nvs_flash system_status)
