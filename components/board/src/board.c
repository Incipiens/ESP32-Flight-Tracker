#include "board.h"

#include <string.h>
#include "esp_check.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_axs15231b.h"
#include "esp_lcd_touch.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "esp_lvgl_port_disp.h"
#include "esp_lvgl_port_touch.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "lvgl.h"

static const char *TAG = "board";

// Pin map: Guition/Sunton JC4832W535 (ESP32-S3, 320x480 IPS, AXS15231B QSPI combo LCD+touch).
// GPIO26-37 are wired to this module's octal PSRAM - never use them for anything else.
#define LCD_SPI_HOST     SPI2_HOST
#define LCD_PIN_CS       GPIO_NUM_45
#define LCD_PIN_PCLK     GPIO_NUM_47
#define LCD_PIN_DATA0    GPIO_NUM_21
#define LCD_PIN_DATA1    GPIO_NUM_48
#define LCD_PIN_DATA2    GPIO_NUM_40
#define LCD_PIN_DATA3    GPIO_NUM_39
#define LCD_PIN_RST      GPIO_NUM_NC // no separate reset line on this board

#define LCD_DRAW_BUF_LINES 20 // internal DMA buffer lines for LVGL
#define LCD_COLOR_BITS 16

#define TOUCH_I2C_PORT 0
#define TOUCH_I2C_SDA GPIO_NUM_4
#define TOUCH_I2C_SCL GPIO_NUM_8
#define TOUCH_I2C_FREQ 400000
// Touch chip is the same AXS15231B combo IC, at I2C addr 0x3B (confirmed via live bus scan).
#define TOUCH_INT_GPIO GPIO_NUM_NC
#define TOUCH_RST_GPIO GPIO_NUM_NC

#define BACKLIGHT_GPIO 1 // safe pin, outside the reserved 26-37 PSRAM range
#define BACKLIGHT_LEDC_CH LEDC_CHANNEL_0
#define BACKLIGHT_LEDC_TMR LEDC_TIMER_0
#define BACKLIGHT_LEDC_MODE LEDC_LOW_SPEED_MODE
#define BACKLIGHT_LEDC_FREQ 5000 // Hz
#define BACKLIGHT_LEDC_RES LEDC_TIMER_8_BIT // 0..255 duty

// LVGL core itself rotates indev points to match lv_display_set_rotation()
// (lv_display_rotate_point(), called from lv_indev.c) - the touch driver
// must hand LVGL raw, native-orientation (portrait) coordinates, unrotated
// and unmirrored, and LVGL does the 90-degree transform. All prior swap/
// mirror tuning here was fighting that transform, not complementing it.
#define TOUCH_SWAP_XY false
#define TOUCH_MIRROR_X false
#define TOUCH_MIRROR_Y false

// Explicit AXS15231B init sequence, copied verbatim from Espressif's own
// QSPI test app (esp_lcd_axs15231b test_apps/main/test_esp_lcd_axs15231b.c).
// The driver's built-in default init_cmds (used when vendor_config.init_cmds
// is NULL) targets a different AXS15231B panel variant and leaves this glass
// dark even though every SPI transaction succeeds - this exact array is what
// that test proves lights up a QSPI AXS15231B panel on these same pins.
static const axs15231b_lcd_init_cmd_t s_axs15231b_init_cmds[] = {
    {0xBB, (uint8_t []){0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5A, 0xA5}, 8, 0},
    {0xA0, (uint8_t []){0xC0, 0x10, 0x00, 0x02, 0x00, 0x00, 0x04, 0x3F, 0x20, 0x05, 0x3F, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00}, 17, 0},
    {0xA2, (uint8_t []){0x30, 0x3C, 0x24, 0x14, 0xD0, 0x20, 0xFF, 0xE0, 0x40, 0x19, 0x80, 0x80, 0x80, 0x20, 0xf9, 0x10, 0x02, 0xff, 0xff, 0xF0, 0x90, 0x01, 0x32, 0xA0, 0x91, 0xE0, 0x20, 0x7F, 0xFF, 0x00, 0x5A}, 31, 0},
    {0xD0, (uint8_t []){0xE0, 0x40, 0x51, 0x24, 0x08, 0x05, 0x10, 0x01, 0x20, 0x15, 0x42, 0xC2, 0x22, 0x22, 0xAA, 0x03, 0x10, 0x12, 0x60, 0x14, 0x1E, 0x51, 0x15, 0x00, 0x8A, 0x20, 0x00, 0x03, 0x3A, 0x12}, 30, 0},
    {0xA3, (uint8_t []){0xA0, 0x06, 0xAa, 0x00, 0x08, 0x02, 0x0A, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x55, 0x55}, 22, 0},
    {0xC1, (uint8_t []){0x31, 0x04, 0x02, 0x02, 0x71, 0x05, 0x24, 0x55, 0x02, 0x00, 0x41, 0x00, 0x53, 0xFF, 0xFF, 0xFF, 0x4F, 0x52, 0x00, 0x4F, 0x52, 0x00, 0x45, 0x3B, 0x0B, 0x02, 0x0d, 0x00, 0xFF, 0x40}, 30, 0},
    {0xC3, (uint8_t []){0x00, 0x00, 0x00, 0x50, 0x03, 0x00, 0x00, 0x00, 0x01, 0x80, 0x01}, 11, 0},
    {0xC4, (uint8_t []){0x00, 0x24, 0x33, 0x80, 0x00, 0xea, 0x64, 0x32, 0xC8, 0x64, 0xC8, 0x32, 0x90, 0x90, 0x11, 0x06, 0xDC, 0xFA, 0x00, 0x00, 0x80, 0xFE, 0x10, 0x10, 0x00, 0x0A, 0x0A, 0x44, 0x50}, 29, 0},
    {0xC5, (uint8_t []){0x18, 0x00, 0x00, 0x03, 0xFE, 0x3A, 0x4A, 0x20, 0x30, 0x10, 0x88, 0xDE, 0x0D, 0x08, 0x0F, 0x0F, 0x01, 0x3A, 0x4A, 0x20, 0x10, 0x10, 0x00}, 23, 0},
    {0xC6, (uint8_t []){0x05, 0x0A, 0x05, 0x0A, 0x00, 0xE0, 0x2E, 0x0B, 0x12, 0x22, 0x12, 0x22, 0x01, 0x03, 0x00, 0x3F, 0x6A, 0x18, 0xC8, 0x22}, 20, 0},
    {0xC7, (uint8_t []){0x50, 0x32, 0x28, 0x00, 0xa2, 0x80, 0x8f, 0x00, 0x80, 0xff, 0x07, 0x11, 0x9c, 0x67, 0xff, 0x24, 0x0c, 0x0d, 0x0e, 0x0f}, 20, 0},
    {0xC9, (uint8_t []){0x33, 0x44, 0x44, 0x01}, 4, 0},
    {0xCF, (uint8_t []){0x2C, 0x1E, 0x88, 0x58, 0x13, 0x18, 0x56, 0x18, 0x1E, 0x68, 0x88, 0x00, 0x65, 0x09, 0x22, 0xC4, 0x0C, 0x77, 0x22, 0x44, 0xAA, 0x55, 0x08, 0x08, 0x12, 0xA0, 0x08}, 27, 0},
    {0xD5, (uint8_t []){0x40, 0x8E, 0x8D, 0x01, 0x35, 0x04, 0x92, 0x74, 0x04, 0x92, 0x74, 0x04, 0x08, 0x6A, 0x04, 0x46, 0x03, 0x03, 0x03, 0x03, 0x82, 0x01, 0x03, 0x00, 0xE0, 0x51, 0xA1, 0x00, 0x00, 0x00}, 30, 0},
    {0xD6, (uint8_t []){0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE, 0x93, 0x00, 0x01, 0x83, 0x07, 0x07, 0x00, 0x07, 0x07, 0x00, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x00, 0x84, 0x00, 0x20, 0x01, 0x00}, 30, 0},
    {0xD7, (uint8_t []){0x03, 0x01, 0x0b, 0x09, 0x0f, 0x0d, 0x1E, 0x1F, 0x18, 0x1d, 0x1f, 0x19, 0x40, 0x8E, 0x04, 0x00, 0x20, 0xA0, 0x1F}, 19, 0},
    {0xD8, (uint8_t []){0x02, 0x00, 0x0a, 0x08, 0x0e, 0x0c, 0x1E, 0x1F, 0x18, 0x1d, 0x1f, 0x19}, 12, 0},
    {0xD9, (uint8_t []){0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F}, 12, 0},
    {0xDD, (uint8_t []){0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F}, 12, 0},
    {0xDF, (uint8_t []){0x44, 0x73, 0x4B, 0x69, 0x00, 0x0A, 0x02, 0x90}, 8,  0},
    {0xE0, (uint8_t []){0x3B, 0x28, 0x10, 0x16, 0x0c, 0x06, 0x11, 0x28, 0x5c, 0x21, 0x0D, 0x35, 0x13, 0x2C, 0x33, 0x28, 0x0D}, 17, 0},
    {0xE1, (uint8_t []){0x37, 0x28, 0x10, 0x16, 0x0b, 0x06, 0x11, 0x28, 0x5C, 0x21, 0x0D, 0x35, 0x14, 0x2C, 0x33, 0x28, 0x0F}, 17, 0},
    {0xE2, (uint8_t []){0x3B, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x35, 0x44, 0x32, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0D}, 17, 0},
    {0xE3, (uint8_t []){0x37, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x35, 0x44, 0x32, 0x0C, 0x14, 0x14, 0x36, 0x32, 0x2F, 0x0F}, 17, 0},
    {0xE4, (uint8_t []){0x3B, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x39, 0x44, 0x2E, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0D}, 17, 0},
    {0xE5, (uint8_t []){0x37, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x39, 0x44, 0x2E, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0F}, 17, 0},
    {0xA4, (uint8_t []){0x85, 0x85, 0x95, 0x82, 0xAF, 0xAA, 0xAA, 0x80, 0x10, 0x30, 0x40, 0x40, 0x20, 0xFF, 0x60, 0x30}, 16, 0},
    {0xA4, (uint8_t []){0x85, 0x85, 0x95, 0x85}, 4, 0},
    {0xBB, (uint8_t []){0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, 8, 0},
    {0x13, (uint8_t []){0x00}, 0, 0},
    {0x11, (uint8_t []){0x00}, 0, 120},
    {0x2C, (uint8_t []){0x00, 0x00, 0x00, 0x00}, 4, 0},
};

static esp_err_t init_lcd(esp_lcd_panel_io_handle_t *out_io,
                          esp_lcd_panel_handle_t *out_panel)
{
    const spi_bus_config_t bus_cfg = AXS15231B_PANEL_BUS_QSPI_CONFIG(
        LCD_PIN_PCLK, LCD_PIN_DATA0, LCD_PIN_DATA1, LCD_PIN_DATA2, LCD_PIN_DATA3,
        BOARD_LCD_H_RES * LCD_DRAW_BUF_LINES * sizeof(uint16_t));
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO), TAG, "spi bus");

    esp_lcd_panel_io_spi_config_t io_cfg = AXS15231B_PANEL_IO_QSPI_CONFIG(LCD_PIN_CS, NULL, NULL);
    // The driver macro defaults to spi_mode 3, but the known-working reference for this
    // exact panel/pins (Arduino_GFX's Arduino_ESP32QSPI, confirmed lighting up this glass)
    // uses SPI_MODE0. Mode 3 has the panel silently ignore every command (no SPI error,
    // "send init commands success" logs fine) while producing a black screen.
    io_cfg.spi_mode = 0;
    // Macro default is 40MHz QSPI. Under sustained load (continuous full-frame
    // flushes + WiFi active) this produced random speckled pixel noise - a
    // signal-integrity symptom, not a coordinate/logic bug (confirmed: noise
    // was patternless, not banded/shifted). Drop to 20MHz for margin.
    io_cfg.pclk_hz = 20 * 1000 * 1000;
    // Macro default is trans_queue_depth=10. esp_lcd_panel_io_tx_color()'s
    // internal chunking (spi_trans_max_bytes, see max_transfer_sz above)
    // queues each chunk async - with depth 10 that's up to 10 chunk
    // transactions (~19200B each) alive at once, each needing an internal
    // DMA-capable bounce/descriptor allocation since our LVGL buffer is
    // SPIRAM-only. That was exhausting WiFi's internal DMA-capable RAM at
    // boot (ESP_ERR_NO_MEM boot-loop in wifi_init, confirmed empirically:
    // present at depth 10, gone at depth 1). Depth 1 serializes chunks -
    // still correct (CS held active across the split, one completion
    // callback), just synchronous instead of pipelined.
    io_cfg.trans_queue_depth = 1;
    esp_lcd_panel_io_handle_t io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_SPI_HOST, &io_cfg, &io),
                        TAG, "panel io");

    const axs15231b_vendor_config_t vendor_cfg = {
        .init_cmds = s_axs15231b_init_cmds,
        .init_cmds_size = sizeof(s_axs15231b_init_cmds) / sizeof(s_axs15231b_init_cmds[0]),
        .flags = {
            .use_qspi_interface = 1,
        },
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = LCD_PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = LCD_COLOR_BITS,
        .vendor_config = (void *)&vendor_cfg,
    };
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_axs15231b(io, &panel_cfg, &panel), TAG, "panel");

    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "init");
    // esp_lcd_axs15231b v2.1.0 bug: the function wired into base.disp_on_off is
    // panel_axs15231b_disp_off(panel, off) - its bool is "off" (true=DISPOFF),
    // not the new-API "on_off" (true=ON) that esp_lcd_panel_disp_on_off()
    // expects. Passing true here sends DISPOFF, not DISPON - blanks the panel
    // even though every subsequent draw_bitmap succeeds. Pass false to get ON.
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, false), TAG, "disp on");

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

    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_AXS15231B_CONFIG();
    io_cfg.scl_speed_hz = TOUCH_I2C_FREQ;

    esp_lcd_panel_io_handle_t tp_io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bus, &io_cfg, &tp_io), TAG, "touch io");

    esp_lcd_touch_config_t tp_cfg = {
        // LVGL core (lv_display_rotate_point(), lv_indev.c) rotates indev
        // points itself to match lv_display_set_rotation(LV_DISPLAY_ROTATION_90)
        // in board_init(). So this config must describe the touch sensor's
        // native, PRE-rotation (portrait) space, not the rotated landscape
        // logical screen - x_max/y_max are the panel's native portrait res.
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
    };
    esp_lcd_touch_handle_t tp = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_axs15231b(tp_io, &tp_cfg, &tp), TAG, "axs15231b touch");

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
    board_backlight_on(); // must be on BEFORE the probe below, or it draws to a dark panel

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(init_lcd(&io, &panel), TAG, "lcd");

    esp_lcd_touch_handle_t tp = NULL;
    ESP_RETURN_ON_ERROR(init_touch(&tp), TAG, "touch");

    lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_cfg.task_affinity = 1; // LVGL on core 1; networking on core 0
    ESP_RETURN_ON_ERROR(lvgl_port_init(&lvgl_cfg), TAG, "lvgl port");

    // esp_lcd_axs15231b's hardware swap_xy (MADCTL) is broken - it renders a black
    // screen (see espressif/esp-iot-solution#579). Native portrait orientation with
    // no hardware rotation flags is not enough on its own: esp_lvgl_port's rotation
    // handler calls esp_lcd_panel_swap_xy() on any lv_display_set_rotation() != 0
    // unless flags.sw_rotate is set, in which case it returns early and instead
    // rotates via its own SW/PPA draw-buffer path. Must set sw_rotate here or the
    // broken hardware call still fires.
    // esp_lcd_axs15231b never sends RASET in QSPI mode - only the CASET (x)
    // window is real addressing; row position comes from the panel's own
    // internal write pointer auto-advancing through GRAM as pixels stream in
    // (RAMWR resets it to the top, RAMWRC continues from where it left off).
    // That only produces a correct image if every flush is one uninterrupted
    // top-to-bottom write of the WHOLE screen, in order - LVGL's normal
    // partial/dirty-rect flushing (arbitrary sub-rects, arbitrary order)
    // corrupts the image on this panel (confirmed: white block + garbled
    // remainder). full_refresh forces every redraw to cover the whole
    // screen; buffer_size = full frame makes each flush() call a single
    // full-screen write. The esp_lvgl_port lvgl9 backend hands that whole
    // buffer to esp_lcd_panel_draw_bitmap() in ONE call regardless
    // (trans_size is an lvgl8-only field here, a no-op).
    // esp_lcd_panel_io_tx_color()'s own internal chunking already splits
    // any transfer at spi_trans_max_bytes (== max_transfer_sz passed to
    // spi_bus_initialize() above, 19200 bytes here) with CS held active
    // across pieces, bounce-copying each 19200B chunk if the source buffer
    // isn't DMA-capable - buff_dma=true is unnecessary (and was found to
    // starve WiFi's internal DMA-capable RAM by making the whole 300KB
    // buffer persistently DMA-capable instead of just each small chunk).
    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = (uint32_t)BOARD_LCD_V_RES * BOARD_LCD_H_RES,
        .double_buffer = false,
        .hres = BOARD_LCD_V_RES,
        .vres = BOARD_LCD_H_RES,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {
            .swap_xy = false,
            .mirror_x = false,
            .mirror_y = false,
        },
        .flags = {
            .buff_dma = false,
            .buff_spiram = true,
            // Whole screen rendering as a single uniform wrong color (with
            // text still legible on top) is the classic RGB565 byte-order
            // symptom: LVGL's native RGB565 buffer is little-endian
            // in-memory, this panel's SPI wire format is big-endian, and
            // nothing was swapping bytes before handing pixels to the QSPI
            // driver.
            .swap_bytes = true,
            .full_refresh = true,
            .sw_rotate = true,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    ESP_RETURN_ON_FALSE(disp != NULL, ESP_FAIL, TAG, "add disp");
    lvgl_port_lock(0);
    lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_90);
    lvgl_port_unlock();

    const lvgl_port_touch_cfg_t touch_cfg = {
        .disp = disp,
        .handle = tp,
    };
    lv_indev_t *indev = lvgl_port_add_touch(&touch_cfg);
    ESP_RETURN_ON_FALSE(indev != NULL, ESP_FAIL, TAG, "add touch");
    // This panel's touch controller is noisy: raw coordinates drift by
    // 20-30px over the course of a single press-and-hold (confirmed via
    // logging - e.g. x drifting 447->421 during one tap). LVGL's default
    // scroll/drag threshold is ~10px, so every tap was being reclassified
    // as a drag/scroll instead of a click, and nav buttons never fired.
    // Raise the threshold well above the observed jitter.
    lv_indev_set_scroll_limit(indev, 40);


    board_backlight_on();
    ESP_LOGI(TAG, "JC4832W535 ready: %dx%d landscape",
             BOARD_LCD_H_RES, BOARD_LCD_V_RES);
    return ESP_OK;
}
