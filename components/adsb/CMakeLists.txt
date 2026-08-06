idf_component_register(
    SRCS "src/adsb_client.c"
    INCLUDE_DIRS "include"
    REQUIRES
        net
        cjson
        datastore
        esp_timer
        esp_hw_support
        mbedtls
)
