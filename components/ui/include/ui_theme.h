#pragma once
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    lv_color_t bg;
    lv_color_t panel; // sidebar / cards
    lv_color_t grid; // radar rings + crosshair
    lv_color_t accent; // primary highlight (cyan/blue)
    lv_color_t text;
    lv_color_t text_dim;
    lv_color_t aircraft;
    lv_color_t track; // speed vector
    lv_color_t emergency;
    lv_color_t runway;
    lv_color_t coast; // coastline overlay
    // marker tint by altitude band: <10k, 10-20k, 20-30k, >30k ft
    lv_color_t alt_band[4];
    const char *label_hex; // field-label tint for LVGL recolor markup
} ui_palette_t;

extern const ui_palette_t ui_palette_dark;
extern const ui_palette_t ui_palette_light;

const ui_palette_t *ui_get_palette(void);
void ui_apply_theme(int theme); // 0 dark, 1 light

// font shortcuts (Montserrat sizes enabled in sdkconfig)
#define UI_FONT_TITLE (&lv_font_montserrat_20)
#define UI_FONT_BODY (&lv_font_montserrat_16)
#define UI_FONT_SMALL (&lv_font_montserrat_14)

#ifdef __cplusplus
}
#endif
