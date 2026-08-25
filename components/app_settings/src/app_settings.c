#include "app_settings.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs_flash.h"
#include "util_geo.h"
#include "sdlog.h"
#include "cJSON.h"

static const char *TAG = "settings";
#define NVS_NS "flights"
#define SD_BACKUP_PATH SDLOG_MOUNT_POINT "/settings.json"

// default: Amsterdam Schiphol, so the radar is populated on first boot
#define DEFAULT_LAT 52.3105
#define DEFAULT_LON 4.7683

static settings_t s_set;
static SemaphoreHandle_t s_lock = NULL;

static const int s_ranges_km[SETTINGS_RANGE_COUNT] = {5, 10, 25, 50, 100, 250};

int settings_range_km(int preset)
{
    if (preset < 0) preset = 0;
    if (preset >= SETTINGS_RANGE_COUNT) preset = SETTINGS_RANGE_COUNT - 1;
    return s_ranges_km[preset];
}

int settings_range_fetch_nm(int preset)
{
    // fetch 15% beyond the ring edge
    double nm = util_km_to_nm(settings_range_km(preset)) * 1.15;
    int out = (int)(nm + 0.5);
    return out < 1 ? 1 : out;
}

static void apply_defaults(settings_t *s)
{
    memset(s, 0, sizeof(*s));
    s->lat = DEFAULT_LAT;
    s->lon = DEFAULT_LON;
    s->units_imperial = false;
    s->range_preset = SETTINGS_RANGE_DEFAULT;
    s->show_runways = true;
    s->show_ground = false;
    s->show_trails = true;
    s->refresh_ms = 5000;
    s->theme = 0;
    s->tz_offset_min = 0;
    s->sleep_timeout_s = 0; // never sleep by default
}

static void rd_blob_d(nvs_handle_t h, const char *key, double *val)
{
    size_t n = sizeof(double);
    (void)nvs_get_blob(h, key, val, &n);
}
static void wr_blob_d(nvs_handle_t h, const char *key, double val)
{
    (void)nvs_set_blob(h, key, &val, sizeof(double));
}
static void rd_u8(nvs_handle_t h, const char *key, uint8_t *val)
{
    uint8_t v; if (nvs_get_u8(h, key, &v) == ESP_OK) *val = v;
}
static void wr_u8(nvs_handle_t h, const char *key, uint8_t val)
{
    (void)nvs_set_u8(h, key, val);
}
static void rd_i8(nvs_handle_t h, const char *key, int8_t *val)
{
    int8_t v; if (nvs_get_i8(h, key, &v) == ESP_OK) *val = v;
}
static void wr_i8(nvs_handle_t h, const char *key, int8_t val)
{
    (void)nvs_set_i8(h, key, val);
}
static void rd_u32(nvs_handle_t h, const char *key, uint32_t *val)
{
    uint32_t v; if (nvs_get_u32(h, key, &v) == ESP_OK) *val = v;
}
static void wr_u32(nvs_handle_t h, const char *key, uint32_t val)
{
    (void)nvs_set_u32(h, key, val);
}

static void write_sd_backup(const settings_t *s)
{
    if (!sdlog_is_mounted()) return;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "lat", s->lat);
    cJSON_AddNumberToObject(root, "lon", s->lon);
    cJSON_AddBoolToObject(root, "units_imperial", s->units_imperial);
    cJSON_AddNumberToObject(root, "range_preset", s->range_preset);
    cJSON_AddBoolToObject(root, "show_runways", s->show_runways);
    cJSON_AddBoolToObject(root, "show_ground", s->show_ground);
    cJSON_AddBoolToObject(root, "show_trails", s->show_trails);
    cJSON_AddNumberToObject(root, "refresh_ms", s->refresh_ms);
    cJSON_AddNumberToObject(root, "theme", s->theme);
    cJSON_AddNumberToObject(root, "tz_offset_min", s->tz_offset_min);
    cJSON_AddNumberToObject(root, "sleep_timeout_s", s->sleep_timeout_s);
    char *text = cJSON_PrintUnformatted(root);
    if (text) {
        FILE *f = fopen(SD_BACKUP_PATH, "w");
        if (f) {
            fputs(text, f);
            fclose(f);
        } else {
            ESP_LOGW(TAG, "sd backup write failed");
        }
        cJSON_free(text);
    }
    cJSON_Delete(root);
}

// Only called when NVS had nothing (first boot / freshly erased). Returns
// true if the SD file existed and was parsed - caller re-persists into NVS.
static bool read_sd_backup(settings_t *s)
{
    if (!sdlog_is_mounted()) return false;
    FILE *f = fopen(SD_BACKUP_PATH, "r");
    if (!f) return false;
    char buf[512];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) return false;
    cJSON *j;
#define GET_NUM(key, field) \
    if ((j = cJSON_GetObjectItemCaseSensitive(root, key)) && cJSON_IsNumber(j)) s->field = j->valuedouble
#define GET_BOOL(key, field) \
    if ((j = cJSON_GetObjectItemCaseSensitive(root, key)) && cJSON_IsBool(j)) s->field = cJSON_IsTrue(j)
    GET_NUM("lat", lat);
    GET_NUM("lon", lon);
    GET_BOOL("units_imperial", units_imperial);
    GET_NUM("range_preset", range_preset);
    GET_BOOL("show_runways", show_runways);
    GET_BOOL("show_ground", show_ground);
    GET_BOOL("show_trails", show_trails);
    GET_NUM("refresh_ms", refresh_ms);
    GET_NUM("theme", theme);
    GET_NUM("tz_offset_min", tz_offset_min);
    GET_NUM("sleep_timeout_s", sleep_timeout_s);
#undef GET_NUM
#undef GET_BOOL
    cJSON_Delete(root);
    return true;
}

// Returns false when NVS had no saved settings yet (first boot, or the
// namespace was wiped) - s is left at apply_defaults() in that case.
static bool load_locked(settings_t *s)
{
    apply_defaults(s);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    rd_blob_d(h, "lat", &s->lat);
    rd_blob_d(h, "lon", &s->lon);
    uint8_t u8 = s->units_imperial; rd_u8(h, "imp", &u8); s->units_imperial = u8;
    u8 = s->show_runways; rd_u8(h, "rwy", &u8); s->show_runways = u8;
    u8 = s->show_ground; rd_u8(h, "gnd", &u8); s->show_ground = u8;
    u8 = s->show_trails; rd_u8(h, "trl", &u8); s->show_trails = u8;
    int8_t i8 = (int8_t)s->range_preset;
    rd_i8(h, "rng", &i8); if (i8 >= 0) s->range_preset = i8;
    i8 = (int8_t)s->theme; rd_i8(h, "thm", &i8); s->theme = i8;
    rd_u32(h, "rfsh", &s->refresh_ms);
    int16_t tz = 0; size_t tn = sizeof(tz);
    if (nvs_get_blob(h, "tz", &tz, &tn) == ESP_OK) s->tz_offset_min = tz;
    rd_u32(h, "slp", &s->sleep_timeout_s);
    nvs_close(h);
    return true;
}

static esp_err_t save_locked(const settings_t *s)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    wr_blob_d(h, "lat", s->lat);
    wr_blob_d(h, "lon", s->lon);
    wr_u8(h, "imp", s->units_imperial ? 1 : 0);
    wr_u8(h, "rwy", s->show_runways ? 1 : 0);
    wr_u8(h, "gnd", s->show_ground ? 1 : 0);
    wr_u8(h, "trl", s->show_trails ? 1 : 0);
    wr_i8(h, "rng", (int8_t)s->range_preset);
    wr_i8(h, "thm", (int8_t)s->theme);
    wr_u32(h, "rfsh", s->refresh_ms);
    int16_t tz = (int16_t)s->tz_offset_min;
    nvs_set_blob(h, "tz", &tz, sizeof(tz));
    wr_u32(h, "slp", s->sleep_timeout_s);
    err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) ESP_LOGE(TAG, "nvs commit failed: %s", esp_err_to_name(err));
    write_sd_backup(s); // best-effort, mirrors NVS so a re-flash/erase can recover
    return err;
}

esp_err_t settings_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool had_nvs = load_locked(&s_set);
    if (!had_nvs && read_sd_backup(&s_set)) {
        ESP_LOGI(TAG, "NVS was empty, restored settings from SD backup");
        save_locked(&s_set);
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "loaded: %.4f,%.4f range=%d imperial=%d",
             s_set.lat, s_set.lon, s_set.range_preset, s_set.units_imperial);
    return ESP_OK;
}

void settings_get(settings_t *out)
{
    if (!s_lock || !out) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_set;
    xSemaphoreGive(s_lock);
}

static esp_err_t save_and_release(void)
{
    esp_err_t e = save_locked(&s_set);
    xSemaphoreGive(s_lock);
    return e;
}

esp_err_t settings_set_location(double lat, double lon)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.lat = lat;
    s_set.lon = lon;
    return save_and_release();
}

esp_err_t settings_set_range(int preset)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.range_preset = preset;
    return save_and_release();
}

esp_err_t settings_set_units(bool imperial)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.units_imperial = imperial;
    return save_and_release();
}

esp_err_t settings_set_theme(int theme)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.theme = theme;
    return save_and_release();
}

esp_err_t settings_set_toggle_runways(bool on)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.show_runways = on;
    return save_and_release();
}

esp_err_t settings_set_toggle_ground(bool on)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.show_ground = on;
    return save_and_release();
}

esp_err_t settings_set_toggle_trails(bool on)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.show_trails = on;
    return save_and_release();
}

esp_err_t settings_set_refresh(uint32_t ms)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.refresh_ms = (ms < 1000) ? 1000 : ms;
    return save_and_release();
}

esp_err_t settings_set_tz(int tz_min)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.tz_offset_min = tz_min;
    return save_and_release();
}

esp_err_t settings_set_sleep_timeout(uint32_t seconds)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_set.sleep_timeout_s = seconds;
    return save_and_release();
}
