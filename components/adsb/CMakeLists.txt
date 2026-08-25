idf_component_register(
    SRCS "src/adsb_client.c"
    INCLUDE_DIRS "include"
    REQUIRES
        net
        cjson
        datastore
        sdlog
        esp_timer
        esp_hw_support
        mbedtls
)
