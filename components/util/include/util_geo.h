#pragma once
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EARTH_RADIUS_KM 6371.0088
#define KM_PER_NM 1.852
#define KM_PER_MI 1.609344
#define FT_PER_M 3.28084

double geo_haversine_km(double lat1, double lon1, double lat2, double lon2);

// Initial bearing, 0=N, clockwise.
double geo_bearing_deg(double lat1, double lon1, double lat2, double lon2);

// bearing_deg clockwise from N, dist_km in km.
void geo_destination(double lat1, double lon1, double bearing_deg,
                     double dist_km, double *out_lat, double *out_lon);

double util_km_to_mi(double km);
double util_km_to_nm(double km);
double util_nm_to_km(double nm);
double util_knots_to_kmh(double kn);
double util_knots_to_mph(double kn);

#ifdef __cplusplus
}
#endif
