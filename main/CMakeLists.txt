idf_component_register(
    SRCS "src/main.c"
    INCLUDE_DIRS "include"
    REQUIRES board app_settings datastore adsb sdlog routes net ui nvs_flash esp_lvgl_port
)
