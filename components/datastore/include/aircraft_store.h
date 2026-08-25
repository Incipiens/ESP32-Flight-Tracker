#pragma once
#include <stddef.h>
#include <stdint.h>
#include "aircraft.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AIRCRAFT_STORE_CAP 96 // plenty for a regional fetch radius
#define AIRCRAFT_TRAIL_CAP 12

// float: ~cm precision, half the RAM of double
typedef struct {
    float lat;
    float lon;
} aircraft_trail_point_t;

void aircraft_store_init(void);
size_t aircraft_store_count(void);

// Copies under the lock.
size_t aircraft_store_snapshot(aircraft_t *out, size_t max);

// Matched by hex. Sets last_seen_ms to now. Returns true if this hex
// wasn't already in the store (first sighting), false on an update.
bool aircraft_store_upsert(const aircraft_t *ac);

void aircraft_store_prune(uint32_t ttl_ms);

// Oldest position first.
size_t aircraft_store_trail_snapshot(const char *hex,
                                     aircraft_trail_point_t *out, size_t max);

#ifdef __cplusplus
}
#endif
