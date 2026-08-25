#pragma once

#include "esp_err.h"
#include "esp_lcd_types.h"
#include "esp_lcd_touch.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// BSP for the Guition/Sunton JC4832W535 (ESP32-S3, AXS15231B QSPI combo LCD+touch).
// LVGL sees a landscape 480 x 320 screen.
#define BOARD_LCD_H_RES 480
#define BOARD_LCD_V_RES 320

// Initialise the LCD panel, touch, LVGL (via esp_lvgl_port) and backlight.
// On success the LVGL tick task is running on core 1 and the display is on.
esp_err_t board_init(void);

// 0..100; 0 is fully off.
esp_err_t board_backlight_set(uint8_t percent);
void board_backlight_on(void);

#ifdef __cplusplus
}
#endif
