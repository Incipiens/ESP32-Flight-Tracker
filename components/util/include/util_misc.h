#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

double util_deg_to_rad(double d);
double util_rad_to_deg(double r);
double util_wrap360(double deg); // -> [0,360)

void util_fmt_altitude(int alt_ft, bool imperial, char *buf, int bufsz);
void util_fmt_speed(int gs_knots, bool imperial, char *buf, int bufsz);
void util_fmt_distance_km(double km, bool imperial, char *buf, int bufsz);
void util_fmt_bearing(double deg, char *buf, int bufsz);

#ifdef __cplusplus
}
#endif
