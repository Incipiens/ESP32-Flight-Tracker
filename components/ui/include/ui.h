#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "aircraft.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_WIDTH 480
#define UI_HEIGHT 320

// The preset table itself lives in app_settings; display formatting only.
const char *ui_range_label(int preset, bool imperial);

typedef enum {
    UI_SCREEN_RADAR = 0,
    UI_SCREEN_LIST,
    UI_SCREEN_DETAIL,
    UI_SCREEN_SETTINGS,
    UI_SCREEN_DIAGNOSTICS,
    UI_SCREEN_SETUP,
} ui_screen_t;

// Build every screen, apply the saved theme, show the radar.
esp_err_t ui_init(void);

void ui_show_screen(ui_screen_t s);
void ui_show_detail(const char *hex);

// Re-snapshot the store + redraw the active data screens.
// Safe to call from the LVGL task or while the lock is held.
void ui_refresh_data(void);

// High-frequency (~10 Hz) tick: clock, dead-reckoned radar redraw, status.
void ui_tick(void);

// Top-of-sidebar status line, e.g. "offline" / "reconnecting".
void ui_set_status(const char *msg);

// Transient toast.
void ui_notify(const char *msg);

// Rebuild all widgets using the currently saved palette.
void ui_reload_theme(void);

#ifdef __cplusplus
}
#endif
