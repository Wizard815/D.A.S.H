idf_component_register(
    SRCS "face_config.c" "watch_face.cpp"
    INCLUDE_DIRS "include"
    REQUIRES lvgl__lvgl
    PRIV_REQUIRES espressif__cjson nvs_flash system_status)
