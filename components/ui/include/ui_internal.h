#pragma once
// Shared wiring between the screen modules and the UI orchestrator.
#include "ui.h"
#include "lvgl.h"
#include "aircraft.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_NAV_H 34
#define UI_CONTENT_H (UI_HEIGHT - UI_NAV_H)

/* Each module builds into `content` and owns every widget it creates. */
void ui_radar_create(lv_obj_t *content);
void ui_radar_refresh(void); // snapshot + dead-reckon predict
// Saves the current radar canvas as a BMP to /sdcard/screenshots. No-op
// (returns false) if no SD card is mounted.
bool ui_radar_screenshot(void);

void ui_list_create(lv_obj_t *content);
void ui_list_refresh(void);

void ui_detail_create(lv_obj_t *content);
void ui_detail_show(const char *hex);
void ui_detail_refresh(void);

void ui_settings_create(lv_obj_t *content);

void ui_diag_create(lv_obj_t *content);
void ui_diag_refresh(void);

void ui_setup_create(lv_obj_t *content);

// LVGL task only; don't store the pointer, it is refilled on each call.
size_t ui_snapshot_aircraft(aircraft_t **out);

lv_obj_t *ui_card(lv_obj_t *parent, int32_t w, int32_t h);
lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color);
lv_obj_t *ui_button(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, void *user_data);

#ifdef __cplusplus
}
#endif
