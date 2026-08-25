#include "adsb_client.h"

#include <string.h>
#include <stdlib.h>
#include "aircraft.h"
#include "aircraft_store.h"
#include "sdlog.h"
#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "net_http.h"

static const char *TAG = "adsb";

static uint32_t s_last_fetch_ms = 0;
static uint32_t s_last_latency_ms = 0;
static uint32_t s_last_bytes = 0;
static bool s_last_ok = false;

#define ADSB_HOST "opendata.adsb.fi"
#define ADSB_PATH_FMT "/api/v3/lat/%.5f/lon/%.5f/dist/%d"

static const char *trim(char *s)
{
    if (!s) return "";
    while (*s == ' ' || *s == '\t') s++;
    int n = strlen(s);
    while (n > 0 && (s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\n'||s[n-1]=='\r')) s[--n]='\0';
    return s;
}

static void copy_str(char *dst, size_t dstsz, const cJSON *obj, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (dstsz) dst[0] = '\0';
    if (cJSON_IsString(v) && v->valuestring) {
        const char *t = trim(v->valuestring);
        snprintf(dst, dstsz, "%s", t);
    }
}

static int parse_alt(const cJSON *obj, const char *key, bool *is_ground)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    *is_ground = false;
    if (!v) return -1;
    if (cJSON_IsString(v)) {
        if (strcasecmp(v->valuestring, "ground") == 0) { *is_ground = true; return 0; }
        return atoi(v->valuestring);
    }
    if (cJSON_IsNumber(v)) return v->valueint;
    return -1;
}

static int parse_squawk(const cJSON *obj)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, "squawk");
    if (cJSON_IsString(v) && v->valuestring) return (int)strtol(v->valuestring, NULL, 10);
    if (cJSON_IsNumber(v)) return v->valueint;
    return 0;
}

static int parse_emerg(const cJSON *obj)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, "emergency");
    if (cJSON_IsString(v) && v->valuestring) {
        const char *e = v->valuestring;
        if (!strcasecmp(e,"generic")) return AC_EMER_GENERIC;
        if (!strcasecmp(e,"lifeguard")) return AC_EMER_LIFEGUARD;
        if (!strcasecmp(e,"minfuel")) return AC_EMER_MINFUEL;
        if (!strcasecmp(e,"nordo")) return AC_EMER_NORDO;
        if (!strcasecmp(e,"unlawful")) return AC_EMER_UNLAWFUL;
        if (!strcasecmp(e,"downed")) return AC_EMER_DOWNED;
        if (!strcasecmp(e,"reserved")) return AC_EMER_RESERVED;
    }
    int sq = parse_squawk(obj);
    int from_sq = AC_EMER_FROM_SQUAWK(sq);
    return from_sq ? from_sq : AC_EMER_NONE;
}

static int category_code(const cJSON *obj)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, "category");
    if (cJSON_IsString(v) && v->valuestring) {
        const char *c = v->valuestring;
        if (c[0]=='A' || c[0]=='B' || c[0]=='C' || c[0]=='D') return c[0]*256 + c[1];
    }
    return 0;
}

static int parse_ac(const cJSON *ac, aircraft_t *out)
{
    memset(out, 0, sizeof(*out));
    copy_str(out->hex, AC_HEX_MAX, ac, "hex");
    if (out->hex[0] == '\0') return -1;
    copy_str(out->callsign, AC_CALL_MAX, ac, "flight");
    copy_str(out->registration, AC_REG_MAX, ac, "r");
    copy_str(out->ac_type, AC_TYPE_MAX, ac, "t");

    bool gnd = false;
    out->alt_baro_ft = parse_alt(ac, "alt_baro", &gnd);
    out->on_ground = gnd;
    bool g2 = false;
    out->alt_geom_ft = parse_alt(ac, "alt_geom", &g2);

    const cJSON *gs = cJSON_GetObjectItemCaseSensitive(ac, "gs");
    out->gs_knots = cJSON_IsNumber(gs) ? (int)(gs->valuedouble + 0.5) : -1;
    const cJSON *tr = cJSON_GetObjectItemCaseSensitive(ac, "track");
    out->track_deg = cJSON_IsNumber(tr) ? (int)(tr->valuedouble + 0.5) : -1;
    const cJSON *br = cJSON_GetObjectItemCaseSensitive(ac, "baro_rate");
    out->baro_rate_fpm = cJSON_IsNumber(br) ? br->valueint : 0;
    out->squawk = parse_squawk(ac);
    out->emergency = parse_emerg(ac);
    out->category = category_code(ac);

    const cJSON *lat = cJSON_GetObjectItemCaseSensitive(ac, "lat");
    const cJSON *lon = cJSON_GetObjectItemCaseSensitive(ac, "lon");
    out->lat = cJSON_IsNumber(lat) ? lat->valuedouble : 0;
    out->lon = cJSON_IsNumber(lon) ? lon->valuedouble : 0;

    // Relative-to-query fields, if the API provided them.
    const cJSON *dst = cJSON_GetObjectItemCaseSensitive(ac, "dst");
    out->dst_nm = cJSON_IsNumber(dst) ? dst->valuedouble : -1;
    const cJSON *dir = cJSON_GetObjectItemCaseSensitive(ac, "dir");
    out->dir_deg = cJSON_IsNumber(dir) ? dir->valuedouble : -1;
    return 0;
}

esp_err_t adsb_client_fetch(double lat, double lon, int radius_nm, bool include_ground)
{
    if (radius_nm < 1) radius_nm = 1;
    if (radius_nm > ADSB_MAX_RADIUS_NM) radius_nm = ADSB_MAX_RADIUS_NM;

    char path[96];
    snprintf(path, sizeof(path), ADSB_PATH_FMT, lat, lon, radius_nm);

    size_t len = 0;
    int status = 0;
    uint64_t t0 = esp_timer_get_time();
    char *buf = net_http_get(ADSB_HOST, path, 8000, "esp32-flight-tracker",
                             512 * 1024, &len, &status);
    s_last_latency_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    s_last_bytes = len;
    if (!buf) {
        ESP_LOGW(TAG, "fetch failed");
        s_last_ok = false;
        return ESP_FAIL;
    }
    if (status < 200 || status >= 300) {
        ESP_LOGW(TAG, "HTTP %d (%u bytes)", status, (unsigned)len);
        free(buf);
        s_last_ok = false;
        s_last_fetch_ms = (uint32_t)(esp_timer_get_time() / 1000);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_ParseWithLength(buf, len);
    free(buf);
    if (!root) {
        ESP_LOGW(TAG, "json parse fail (%u bytes)", (unsigned)len);
        s_last_ok = false;
        s_last_fetch_ms = (uint32_t)(esp_timer_get_time() / 1000);
        return ESP_FAIL;
    }

    const cJSON *ac = cJSON_GetObjectItemCaseSensitive(root, "ac");
    int count = 0;
    if (cJSON_IsArray(ac)) {
        cJSON *e;
        cJSON_ArrayForEach(e, ac) {
            if (!cJSON_IsObject(e)) continue;
            aircraft_t a;
            if (parse_ac(e, &a) != 0) continue;
            if (a.on_ground && !include_ground) continue;
            if (aircraft_store_upsert(&a)) sdlog_note_contact(&a);
            count++;
        }
    }
    cJSON_Delete(root);

    s_last_ok = true;
    s_last_fetch_ms = (uint32_t)(esp_timer_get_time() / 1000);
    ESP_LOGI(TAG, "fetched %d aircraft in %ums (%uB) r=%dnm",
             count, (unsigned)s_last_latency_ms, (unsigned)len, radius_nm);
    return ESP_OK;
}

esp_err_t adsb_client_init(void) { s_last_ok = false; return ESP_OK; }
uint32_t adsb_client_last_fetch_ms(void) { return s_last_fetch_ms; }
bool adsb_client_last_ok(void) { return s_last_ok; }
uint32_t adsb_client_last_latency_ms(void) { return s_last_latency_ms; }
uint32_t adsb_client_last_bytes(void) { return s_last_bytes; }
