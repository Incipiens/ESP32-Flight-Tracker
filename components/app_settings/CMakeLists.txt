idf_component_register(SRCS "src/app_settings.c" INCLUDE_DIRS "include"
    REQUIRES nvs_flash freertos util sdlog cjson)
