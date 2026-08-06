idf_component_register(
    SRCS "src/board.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_lcd
        esp_lcd_st7796
        esp_lcd_touch
        esp_lcd_touch_ft5x06
        esp_lvgl_port
        lvgl
        esp_driver_ledc
        esp_driver_i2c
        driver
)
