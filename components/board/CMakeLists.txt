idf_component_register(
    SRCS "src/board.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_lcd
        esp_lcd_axs15231b
        esp_lcd_touch
        esp_lvgl_port
        lvgl
        esp_driver_ledc
        esp_driver_i2c
        esp_driver_spi
        driver
)
