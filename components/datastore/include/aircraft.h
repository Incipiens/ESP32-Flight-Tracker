#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AC_HEX_MAX 7 // 6 hex chars + NUL
#define AC_CALL_MAX 9 // 8 + NUL
#define AC_REG_MAX 9
#define AC_TYPE_MAX 5 // 4 + NUL

// ADS-B emergency codes.
typedef enum {
    AC_EMER_NONE = 0,
    AC_EMER_GENERIC = 1,
    AC_EMER_LIFEGUARD = 2,
    AC_EMER_MINFUEL = 3,
    AC_EMER_NORDO = 4, // 7600: no radio
    AC_EMER_UNLAWFUL = 5, // 7500: hijack
    AC_EMER_DOWNED = 6,
    AC_EMER_RESERVED = 7,
} ac_emergency_t;

// 7500/7600/7700 -> nonzero code, everything else -> 0.
#define AC_EMER_FROM_SQUAWK(sq) \
    ((sq)==7700?1 : (sq)==7600?4 : (sq)==7500?5 : 0)

typedef struct {
    char hex[AC_HEX_MAX];
    char callsign[AC_CALL_MAX];
    char registration[AC_REG_MAX];
    char ac_type[AC_TYPE_MAX];
    int32_t alt_baro_ft; // <0 = ground or unknown
    int32_t alt_geom_ft;
    int32_t gs_knots; // -1 unknown
    int32_t track_deg; // -1 unknown
    int32_t baro_rate_fpm;
    int32_t squawk; // 0 if none
    ac_emergency_t emergency;
    int32_t category; // ICAO category code, 0 unknown
    double lat;
    double lon;
    double dst_nm; // distance from center, NM (from API when present)
    double dir_deg; // bearing from center, deg (from API when present)
    uint32_t last_seen_ms; // monotonic (esp_timer) time of last update
    bool on_ground;
} aircraft_t;

#ifdef __cplusplus
}
#endif
