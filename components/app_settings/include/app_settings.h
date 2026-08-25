#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SETTINGS_RANGE_COUNT 6
#define SETTINGS_RANGE_DEFAULT 1 // 10 km / ~6 nm

// Out-of-range preset indices are clamped.
int settings_range_km(int preset);

// preset range + 15% margin
int settings_range_fetch_nm(int preset);

typedef struct {
    double lat; // radar + ADS-B query center
    double lon;
    bool units_imperial; // true=mi/ft, false=km/m
    int range_preset;
    bool show_runways;
    bool show_ground;
    bool show_trails;
    uint32_t refresh_ms; // ADS-B poll interval, >= 1000
    int theme; // 0 = dark ATC, 1 = light
    int tz_offset_min; // minutes east of UTC
    uint32_t sleep_timeout_s; // screen sleep after this much touch inactivity; 0 = never
} settings_t;

// Loads from NVS, or defaults on first boot. Call once at startup.
esp_err_t settings_init(void);

// Copies under the lock.
void settings_get(settings_t *out);

// Atomic single-field mutators (lock + save).
esp_err_t settings_set_location(double lat, double lon);
esp_err_t settings_set_range(int preset);
esp_err_t settings_set_units(bool imperial);
esp_err_t settings_set_theme(int theme);
esp_err_t settings_set_toggle_runways(bool on);
esp_err_t settings_set_toggle_ground(bool on);
esp_err_t settings_set_toggle_trails(bool on);
esp_err_t settings_set_refresh(uint32_t ms);
esp_err_t settings_set_tz(int tz_min);
esp_err_t settings_set_sleep_timeout(uint32_t seconds);

#ifdef __cplusplus
}
#endif
