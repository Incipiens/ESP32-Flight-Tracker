#include "util_geo.h"
#include "util_misc.h"
#include <stdio.h>
#include <string.h>

double util_wrap360(double deg)
{
    deg = fmod(deg, 360.0);
    if (deg < 0) deg += 360.0;
    return deg;
}

void util_fmt_altitude(int alt_ft, bool imperial, char *buf, int bufsz)
{
    if (alt_ft < 0) { snprintf(buf, bufsz, "GND"); return; }
    if (imperial) {
        snprintf(buf, bufsz, "%dft", alt_ft);
    } else {
        int m = (int)(alt_ft / FT_PER_M + 0.5);
        snprintf(buf, bufsz, "%dm", m);
    }
}

void util_fmt_speed(int gs_knots, bool imperial, char *buf, int bufsz)
{
    if (gs_knots < 0) { snprintf(buf, bufsz, "--"); return; }
    if (imperial) {
        snprintf(buf, bufsz, "%dmph", (int)util_knots_to_mph(gs_knots));
    } else {
        snprintf(buf, bufsz, "%dkm/h", (int)util_knots_to_kmh(gs_knots));
    }
}

void util_fmt_distance_km(double km, bool imperial, char *buf, int bufsz)
{
    if (imperial) {
        double mi = util_km_to_mi(km);
        if (mi < 0.2) snprintf(buf, bufsz, "%.0fft", km * 1000.0 * FT_PER_M);
        else snprintf(buf, bufsz, "%.1fmi", mi);
    } else {
        if (km < 1.0) snprintf(buf, bufsz, "%dm", (int)(km * 1000 + 0.5));
        else snprintf(buf, bufsz, "%.1fkm", km);
    }
}

void util_fmt_bearing(double deg, char *buf, int bufsz)
{
    const char *card[] = {"N","NNE","NE","ENE","E","ESE","SE","SSE",
                          "S","SSW","SW","WSW","W","WNW","NW","NNW"};
    int idx = (int)((util_wrap360(deg) + 11.25) / 22.5) & 15;
    snprintf(buf, bufsz, "%d°%s", (int)util_wrap360(deg), card[idx]);
}
