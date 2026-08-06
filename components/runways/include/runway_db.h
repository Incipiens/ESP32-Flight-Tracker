#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float le_lat;
    float le_lon;
    float he_lat;
    float he_lon;
} runway_strip_t;

typedef struct {
    char ident[8];
    float lat;
    float lon;
    uint16_t first_strip;
    uint16_t strip_count;
} runway_airport_t;

extern const runway_strip_t runway_db_strips[];
extern const size_t runway_db_strip_count;
extern const runway_airport_t runway_db_airports[];
extern const size_t runway_db_airport_count;

#ifdef __cplusplus
}
#endif
