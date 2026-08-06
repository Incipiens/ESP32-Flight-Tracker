#include "ui_theme.h"
#include "app_settings.h"
#include "lvgl.h"

const ui_palette_t ui_palette_dark = {
    .bg = LV_COLOR_MAKE(4, 8, 18),
    .panel = LV_COLOR_MAKE(14, 22, 40),
    .grid = LV_COLOR_MAKE(30, 110, 70),
    .accent = LV_COLOR_MAKE(80, 170, 255),
    .text = LV_COLOR_MAKE(210, 226, 255),
    .text_dim = LV_COLOR_MAKE(110, 130, 165),
    .aircraft = LV_COLOR_MAKE(255, 80, 80),
    .track = LV_COLOR_MAKE(255, 90, 220),
    .emergency = LV_COLOR_MAKE(255, 40, 40),
    .runway = LV_COLOR_MAKE(90, 200, 210),
    .coast = LV_COLOR_MAKE(55, 95, 125),
    .alt_band = {LV_COLOR_MAKE(255, 170, 40), LV_COLOR_MAKE(180, 225, 70),
                 LV_COLOR_MAKE(120, 200, 255), LV_COLOR_MAKE(175, 130, 255)},
    .label_hex = "8AF",
};

const ui_palette_t ui_palette_light = {
    .bg = LV_COLOR_MAKE(225, 230, 240),
    .panel = LV_COLOR_MAKE(240, 243, 250),
    .grid = LV_COLOR_MAKE(60, 120, 90),
    .accent = LV_COLOR_MAKE(20, 90, 180),
    .text = LV_COLOR_MAKE(20, 28, 45),
    .text_dim = LV_COLOR_MAKE(110, 120, 140),
    .aircraft = LV_COLOR_MAKE(200, 30, 30),
    .track = LV_COLOR_MAKE(150, 30, 150),
    .emergency = LV_COLOR_MAKE(220, 0, 0),
    .runway = LV_COLOR_MAKE(20, 130, 140),
    .coast = LV_COLOR_MAKE(140, 155, 175),
    .alt_band = {LV_COLOR_MAKE(190, 110, 0), LV_COLOR_MAKE(95, 145, 20),
                 LV_COLOR_MAKE(45, 130, 215), LV_COLOR_MAKE(105, 60, 190)},
    .label_hex = "145AB4",
};

static const ui_palette_t *s_pal = &ui_palette_dark;

const ui_palette_t *ui_get_palette(void) { return s_pal; }

void ui_apply_theme(int theme)
{
    s_pal = (theme == 1) ? &ui_palette_light : &ui_palette_dark;
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, s_pal->bg, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
}
