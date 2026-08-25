#pragma once
#include <stdbool.h>
#include "aircraft.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SDLOG_MOUNT_POINT "/sdcard"

// Mounts the onboard microSD (SPI mode). Safe to call with no card
// inserted - logging is silently disabled and everything else still works.
void sdlog_init(void);

bool sdlog_is_mounted(void);

// Appends one CSV row to /sdcard/logs/YYYY-MM-DD.csv for a first-time
// sighting. No-op if the card isn't mounted. Call only when
// aircraft_store_upsert() returned true (new hex), not on every update -
// otherwise every poll re-logs every aircraft still in range.
void sdlog_note_contact(const aircraft_t *ac);

#ifdef __cplusplus
}
#endif
