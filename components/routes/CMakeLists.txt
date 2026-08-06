idf_component_register(
    SRCS "src/route_service.c"
    INCLUDE_DIRS "include"
    REQUIRES net cjson esp_timer heap freertos
)
