#include "util_geo.h"
#include "util_misc.h"

double util_deg_to_rad(double d) { return d * (M_PI / 180.0); }
double util_rad_to_deg(double r) { return r * (180.0 / M_PI); }

double geo_haversine_km(double lat1, double lon1, double lat2, double lon2)
{
    double phi1 = util_deg_to_rad(lat1);
    double phi2 = util_deg_to_rad(lat2);
    double dphi = util_deg_to_rad(lat2 - lat1);
    double dlam = util_deg_to_rad(lon2 - lon1);
    double a = sin(dphi / 2) * sin(dphi / 2) +
               cos(phi1) * cos(phi2) * sin(dlam / 2) * sin(dlam / 2);
    double c = 2 * atan2(sqrt(a), sqrt(1 - a));
    return EARTH_RADIUS_KM * c;
}

double geo_bearing_deg(double lat1, double lon1, double lat2, double lon2)
{
    double phi1 = util_deg_to_rad(lat1);
    double phi2 = util_deg_to_rad(lat2);
    double dlam = util_deg_to_rad(lon2 - lon1);
    double y = sin(dlam) * cos(phi2);
    double x = cos(phi1) * sin(phi2) - sin(phi1) * cos(phi2) * cos(dlam);
    double th = atan2(y, x);
    return util_wrap360(util_rad_to_deg(th));
}

void geo_destination(double lat1, double lon1, double bearing_deg,
                     double dist_km, double *out_lat, double *out_lon)
{
    double phi1 = util_deg_to_rad(lat1);
    double lam1 = util_deg_to_rad(lon1);
    double th = util_deg_to_rad(bearing_deg);
    double d = dist_km / EARTH_RADIUS_KM;

    double phi2 = asin(sin(phi1) * cos(d) + cos(phi1) * sin(d) * cos(th));
    double lam2 = lam1 + atan2(sin(th) * sin(d) * cos(phi1),
                               cos(d) - sin(phi1) * sin(phi2));
    if (out_lat) *out_lat = util_rad_to_deg(phi2);
    if (out_lon) *out_lon = util_rad_to_deg(lam2);
}

double util_km_to_mi(double km) { return km / KM_PER_MI; }
double util_km_to_nm(double km) { return km / KM_PER_NM; }
double util_nm_to_km(double nm) { return nm * KM_PER_NM; }
double util_knots_to_kmh(double sn) { return sn * 1.852; }
double util_knots_to_mph(double sn) { return sn * 1.150779; }
