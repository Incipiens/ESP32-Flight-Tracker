#include "ui.h"
#include "ui_internal.h"
#include "ui_theme.h"
#include "app_settings.h"
#include "lvgl.h"

void ui_setup_create(lv_obj_t *content)
{
    const ui_palette_t *pal = ui_get_palette();
    lv_obj_t *card = ui_card(content, UI_WIDTH - 36, UI_CONTENT_H - 30);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, -2);

    lv_obj_t *title = ui_label(card, UI_FONT_TITLE, pal->accent);
    lv_label_set_text(title, "Flight Tracker setup");

    lv_obj_t *body = ui_label(card, UI_FONT_BODY, pal->text);
    lv_label_set_recolor(body, true);
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(body, lv_pct(100));
    lv_label_set_text(body,
        "1. Join Wi-Fi #7FFF7F FlightTracker-Setup#\n"
        "2. Open #73B7FF http://192.168.4.1/#\n"
        "3. Select your network and enter its password\n\n"
        "Radar location: #73B7FF http://192.168.4.1/settings#\n"
        "On your LAN: #73B7FF http://flight-tracker.local/settings#\n\n"
        "Coordinates are saved to storage and are used immediately.");

    settings_t s; settings_get(&s);
    char loc[80];
    snprintf(loc, sizeof(loc), "Current center: %.5f, %.5f", s.lat, s.lon);
    lv_obj_t *where = ui_label(card, UI_FONT_SMALL, pal->text_dim);
    lv_label_set_text(where, loc);
}
