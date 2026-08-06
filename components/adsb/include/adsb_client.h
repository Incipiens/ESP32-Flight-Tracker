#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ADSB_MAX_RADIUS_NM 250 // API limit

esp_err_t adsb_client_init(void);

// Fetch aircraft within radius_nm nautical miles of (lat, lon) from the
// configured datasource and upsert them into the global aircraft store.
// On-ground aircraft are skipped when include_ground is false.
// Returns ESP_OK on any successful (even if empty) fetch.
esp_err_t adsb_client_fetch(double lat, double lon, int radius_nm, bool include_ground);

uint32_t adsb_client_last_fetch_ms(void); // monotonic (esp_timer), 0 if never
bool adsb_client_last_ok(void);
uint32_t adsb_client_last_latency_ms(void);
uint32_t adsb_client_last_bytes(void);

#ifdef __cplusplus
}
#endif
