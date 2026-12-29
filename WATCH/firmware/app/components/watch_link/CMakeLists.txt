idf_component_register(
    SRCS "link_frame.c" "link_ble.c" "watch_link.cpp"
    INCLUDE_DIRS "include"
    REQUIRES lvgl__lvgl
    PRIV_REQUIRES espressif__cjson bt nvs_flash watch_face system_status)
