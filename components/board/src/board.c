#include "board.h"

#include <string.h>
#include "esp_check.h"
#include "driver/ledc.h"
#include "driver/i2c_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_io_i80.h"
#include "esp_lcd_st7796.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_ft5x06.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "esp_lvgl_port_disp.h"
#include "esp_lvgl_port_touch.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include "soc/clk_tree_defs.h"

static const char *TAG = "board";

// Pin map: WT32-SC01 Plus
#define LCD_PIN_DC GPIO_NUM_0
#define LCD_PIN_WR GPIO_NUM_47
#define LCD_PIN_RST GPIO_NUM_4
#define LCD_PIN_CS GPIO_NUM_NC // tied low on this board

// D0..D7 parallel. GPIO46 (D1) is bank-1: LCD_CAM DMA only.

#define LCD_PCLK_HZ (10 * 1000 * 1000) // conservative for board traces
#define LCD_DRAW_BUF_LINES 20 // two small internal DMA buffers
#define LCD_COLOR_BITS 16

#define TOUCH_I2C_PORT 0
#define TOUCH_I2C_SDA GPIO_NUM_6
#define TOUCH_I2C_SCL GPIO_NUM_5
#define TOUCH_I2C_FREQ 400000
#define TOUCH_I2C_ADDR 0x38
// INT pin unreliable here; poll instead.
#define TOUCH_INT_GPIO GPIO_NUM_NC
#define TOUCH_RST_GPIO GPIO_NUM_NC

#define BACKLIGHT_GPIO 45
#define BACKLIGHT_LEDC_CH LEDC_CHANNEL_0
#define BACKLIGHT_LEDC_TMR LEDC_TIMER_0
#define BACKLIGHT_LEDC_MODE LEDC_LOW_SPEED_MODE
#define BACKLIGHT_LEDC_FREQ 5000 // Hz
#define BACKLIGHT_LEDC_RES LEDC_TIMER_8_BIT // 0..255 duty

#define DISP_ROT_SWAP_XY true
#define DISP_ROT_MIRROR_X true
#define DISP_ROT_MIRROR_Y true

// Touch is portrait-mounted: mirror Y only.
#define TOUCH_SWAP_XY true
#define TOUCH_MIRROR_X false
#define TOUCH_MIRROR_Y true

// LCD_CAM swaps bytes in hardware; LVGL must not.
#define DISP_IO_SWAP_BYTES true
#define DISP_LVGL_SWAP_BYTES false

static void touch_adjust_coordinates(esp_lcd_touch_handle_t tp, uint16_t *x, uint16_t *y,
                                     uint16_t *strength, uint8_t *points, uint8_t max_points)
{
    (void)tp;
    (void)y;
    (void)strength;
    // Compensate ~16 px touch offset.
    for (uint8_t i = 0; i < *points && i < max_points; i++) {
        x[i] = x[i] > 16 ? x[i] - 16 : 0;
    }
}

static bool panel_clear_done(esp_lcd_panel_io_handle_t io,
                             esp_lcd_panel_io_event_data_t *edata, void *ctx)
{
    (void)io;
    (void)edata;
    BaseType_t task_woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx, &task_woken);
    return task_woken == pdTRUE;
}

static esp_err_t init_lcd(esp_lcd_panel_io_handle_t *out_io,
                          esp_lcd_panel_handle_t *out_panel)
{
    // Intel 8080 8-bit bus
    esp_lcd_i80_bus_handle_t i80_bus = NULL;
    esp_lcd_i80_bus_config_t bus_cfg = {
        .dc_gpio_num = LCD_PIN_DC,
        .wr_gpio_num = LCD_PIN_WR,
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .data_gpio_nums = {
            GPIO_NUM_9, GPIO_NUM_46, GPIO_NUM_3, GPIO_NUM_8,
            GPIO_NUM_18, GPIO_NUM_17, GPIO_NUM_16, GPIO_NUM_15,
        },
        .bus_width = 8,
        .max_transfer_bytes = BOARD_LCD_H_RES * LCD_DRAW_BUF_LINES * sizeof(uint16_t),
        .dma_burst_size = 64,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_i80_bus(&bus_cfg, &i80_bus), TAG, "i80 bus");

    esp_lcd_panel_io_i80_config_t io_cfg = {
        .cs_gpio_num = LCD_PIN_CS,
        .pclk_hz = LCD_PCLK_HZ,
        .trans_queue_depth = 10,
        .on_color_trans_done = NULL,
        .user_ctx = NULL,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .dc_levels = {
            .dc_idle_level = 0,
            .dc_cmd_level = 0,
            .dc_dummy_level = 0,
            .dc_data_level = 1,
        },
        .flags = {
            .cs_active_high = 0,
            .reverse_color_bits = 0,
            .swap_color_bytes = DISP_IO_SWAP_BYTES,
            .pclk_active_neg = 0,
            .pclk_idle_low = 0,
        },
    };
    esp_lcd_panel_io_handle_t io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i80(i80_bus, &io_cfg, &io), TAG, "panel io");

    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = LCD_PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = LCD_COLOR_BITS,
    };
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7796(io, &panel_cfg, &panel), TAG, "panel");

    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "init");
    // ST7796 needs colour inversion.
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, true), TAG, "invert");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, true), TAG, "disp on");

    *out_io = io;
    *out_panel = panel;
    return ESP_OK;
}

static esp_err_t init_touch(esp_lcd_touch_handle_t *out_tp)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = TOUCH_I2C_PORT,
        .sda_io_num = TOUCH_I2C_SDA,
        .scl_io_num = TOUCH_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .intr_priority = 0,
        .trans_queue_depth = 0,
        .flags = { .enable_internal_pullup = true },
    };
    i2c_master_bus_handle_t bus = NULL;
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &bus), TAG, "i2c bus");

    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_FT5x06_CONFIG();
    io_cfg.dev_addr = TOUCH_I2C_ADDR;
    io_cfg.scl_speed_hz = TOUCH_I2C_FREQ;

    esp_lcd_panel_io_handle_t tp_io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bus, &io_cfg, &tp_io), TAG, "touch io");

    esp_lcd_touch_config_t tp_cfg = {
        // x/y_max are pre-rotation (portrait native).
        .x_max = BOARD_LCD_V_RES,
        .y_max = BOARD_LCD_H_RES,
        .rst_gpio_num = TOUCH_RST_GPIO,
        .int_gpio_num = TOUCH_INT_GPIO,
        .levels = { .reset = 0, .interrupt = 0 },
        .flags = {
            .swap_xy = TOUCH_SWAP_XY,
            .mirror_x = TOUCH_MIRROR_X,
            .mirror_y = TOUCH_MIRROR_Y,
        },
        .process_coordinates = touch_adjust_coordinates,
    };
    esp_lcd_touch_handle_t tp = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_ft5x06(tp_io, &tp_cfg, &tp), TAG, "ft5x06");

    uint8_t chip_id = 0, vendor_id = 0, touch_status = 0;
    esp_err_t chip_err = esp_lcd_panel_io_rx_param(tp_io, 0xA3, &chip_id, 1);
    esp_err_t vendor_err = esp_lcd_panel_io_rx_param(tp_io, 0xA8, &vendor_id, 1);
    esp_err_t status_err = esp_lcd_panel_io_rx_param(tp_io, 0x02, &touch_status, 1);
    ESP_LOGI(TAG, "touch probe: chip=0x%02X(%s) vendor=0x%02X(%s) status=0x%02X(%s)",
             chip_id, esp_err_to_name(chip_err), vendor_id, esp_err_to_name(vendor_err),
             touch_status, esp_err_to_name(status_err));

    *out_tp = tp;
    return ESP_OK;
}

static esp_err_t init_backlight(void)
{
    ledc_timer_config_t tcfg = {
        .speed_mode = BACKLIGHT_LEDC_MODE,
        .duty_resolution = BACKLIGHT_LEDC_RES,
        .timer_num = BACKLIGHT_LEDC_TMR,
        .freq_hz = BACKLIGHT_LEDC_FREQ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&tcfg), TAG, "ledc timer");

    ledc_channel_config_t ccfg = {
        .gpio_num = BACKLIGHT_GPIO,
        .speed_mode = BACKLIGHT_LEDC_MODE,
        .channel = BACKLIGHT_LEDC_CH,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BACKLIGHT_LEDC_TMR,
        .duty = 0,
        .hpoint = 0,
        .flags = { .output_invert = 0 },
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ccfg), TAG, "ledc ch");
    return ESP_OK;
}

esp_err_t board_backlight_set(uint8_t percent)
{
    if (percent > 100) percent = 100;
    uint32_t duty = (uint32_t)percent * (1 << BACKLIGHT_LEDC_RES) / 100;
    if (ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CH, duty) != ESP_OK) return ESP_FAIL;
    if (ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CH) != ESP_OK) return ESP_FAIL;
    return ESP_OK;
}

void board_backlight_on(void) { (void)board_backlight_set(80); }

esp_err_t board_init(void)
{
    ESP_RETURN_ON_ERROR(init_backlight(), TAG, "backlight");

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(init_lcd(&io, &panel), TAG, "lcd");

    // PSRAM->I80 DMA is flaky; clear GRAM from internal RAM.
    const int clear_lines = LCD_DRAW_BUF_LINES;
    const size_t clear_bytes = 320U * clear_lines * sizeof(uint16_t);
    void *clear_buf = esp_lcd_i80_alloc_draw_buffer(io, clear_bytes, MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(clear_buf != NULL, ESP_ERR_NO_MEM, TAG, "clear buffer");
    SemaphoreHandle_t clear_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(clear_done != NULL, ESP_ERR_NO_MEM, TAG, "clear semaphore");
    const esp_lcd_panel_io_callbacks_t clear_callbacks = {
        .on_color_trans_done = panel_clear_done,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(io, &clear_callbacks, clear_done),
                        TAG, "clear callback");
    memset(clear_buf, 0, clear_bytes);
    for (int y = 0; y < 480; y += clear_lines) {
        ESP_RETURN_ON_ERROR(
            esp_lcd_panel_draw_bitmap(panel, 0, y, 320, y + clear_lines, clear_buf),
            TAG, "clear panel");
        ESP_RETURN_ON_FALSE(xSemaphoreTake(clear_done, pdMS_TO_TICKS(1000)) == pdTRUE,
                            ESP_ERR_TIMEOUT, TAG, "clear timeout");
    }
    const esp_lcd_panel_io_callbacks_t no_callbacks = {0};
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(io, &no_callbacks, NULL),
                        TAG, "clear callback release");
    vSemaphoreDelete(clear_done);
    free(clear_buf);

    esp_lcd_touch_handle_t tp = NULL;
    ESP_RETURN_ON_ERROR(init_touch(&tp), TAG, "touch");

    lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_cfg.task_affinity = 1; // LVGL on core 1; networking on core 0
    ESP_RETURN_ON_ERROR(lvgl_port_init(&lvgl_cfg), TAG, "lvgl port");

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = BOARD_LCD_H_RES * LCD_DRAW_BUF_LINES,
        .double_buffer = true,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {
            .swap_xy = DISP_ROT_SWAP_XY,
            .mirror_x = DISP_ROT_MIRROR_X,
            .mirror_y = DISP_ROT_MIRROR_Y,
        },
        .flags = {
            // LCD_CAM needs internal-RAM buffers.
            .buff_dma = true,
            .buff_spiram = false,
            .swap_bytes = DISP_LVGL_SWAP_BYTES,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    ESP_RETURN_ON_FALSE(disp != NULL, ESP_FAIL, TAG, "add disp");

    const lvgl_port_touch_cfg_t touch_cfg = {
        .disp = disp,
        .handle = tp,
    };
    lv_indev_t *indev = lvgl_port_add_touch(&touch_cfg);
    ESP_RETURN_ON_FALSE(indev != NULL, ESP_FAIL, TAG, "add touch");

    board_backlight_on();
    ESP_LOGI(TAG, "WT32-SC01 Plus ready: %dx%d landscape, PSRAM buffers",
             BOARD_LCD_H_RES, BOARD_LCD_V_RES);
    return ESP_OK;
}
