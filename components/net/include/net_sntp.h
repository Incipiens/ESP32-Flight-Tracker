#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

bool net_sntp_is_synced(void);

// Minutes east of UTC. Applies to the process TZ immediately.
void net_sntp_set_tz(int tz_offset_min);

// Minutes east of UTC.
esp_err_t net_sntp_start(int tz_offset_min);

// Writes local time as HH:MM.
void net_sntp_format_clock(char *buf, size_t bufsz);

#ifdef __cplusplus
}
#endif
