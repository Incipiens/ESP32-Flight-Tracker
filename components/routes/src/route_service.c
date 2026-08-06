#include "route_service.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "net_http.h"

#define ROUTE_CACHE_SIZE 16
#define ROUTE_READY_TTL_MS (2U * 60U * 60U * 1000U)
#define ROUTE_MISS_TTL_MS (30U * 60U * 1000U)
// re-arm PENDING entries past this age (the 1-slot queue can drop them)
#define ROUTE_PENDING_TTL_MS (30U * 1000U)
#define ROUTE_HOST "api.adsbdb.com"

static const char *TAG = "routes";

typedef struct {
    route_info_t info;
    route_status_t status;
    uint32_t updated_ms;
} cache_entry_t;

static cache_entry_t *s_cache;
static char s_pending[9];
static SemaphoreHandle_t s_lock;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool normalize_callsign(const char *input, char output[9])
{
    size_t n = 0;
    if (!input) return false;
    while (*input && n < 8) {
        unsigned char c = (unsigned char)*input++;
        if (isspace(c)) continue;
        if (!isalnum(c)) return false;
        output[n++] = (char)toupper(c);
    }
    output[n] = '\0';
    return n >= 3 && strcmp(output, "00000000") != 0;
}

static int find_entry_locked(const char *callsign)
{
    for (int i = 0; i < ROUTE_CACHE_SIZE; i++) {
        if (s_cache[i].info.callsign[0] && strcmp(s_cache[i].info.callsign, callsign) == 0) return i;
    }
    return -1;
}

static int allocate_entry_locked(void)
{
    int oldest = 0;
    for (int i = 0; i < ROUTE_CACHE_SIZE; i++) {
        if (!s_cache[i].info.callsign[0]) return i;
        if (s_cache[i].updated_ms < s_cache[oldest].updated_ms) oldest = i;
    }
    return oldest;
}

esp_err_t route_service_init(void)
{
    if (s_lock && s_cache) return ESP_OK;
    s_cache = heap_caps_calloc(ROUTE_CACHE_SIZE, sizeof(*s_cache), MALLOC_CAP_SPIRAM);
    if (!s_cache) s_cache = calloc(ROUTE_CACHE_SIZE, sizeof(*s_cache));
    if (!s_cache) return ESP_ERR_NO_MEM;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) {
        free(s_cache);
        s_cache = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void route_service_request(const char *callsign)
{
    char normalized[9];
    if (!s_lock || !normalize_callsign(callsign, normalized)) return;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    int index = find_entry_locked(normalized);
    uint32_t now = now_ms();
    if (index >= 0) {
        cache_entry_t *entry = &s_cache[index];
        uint32_t ttl = entry->status == ROUTE_STATUS_NOT_FOUND ? ROUTE_MISS_TTL_MS : ROUTE_READY_TTL_MS;
        if ((entry->status == ROUTE_STATUS_PENDING &&
             now - entry->updated_ms < ROUTE_PENDING_TTL_MS) ||
            ((entry->status == ROUTE_STATUS_READY || entry->status == ROUTE_STATUS_NOT_FOUND) &&
             now - entry->updated_ms < ttl)) {
            xSemaphoreGive(s_lock);
            return;
        }
    } else {
        index = allocate_entry_locked();
    }

    memset(&s_cache[index], 0, sizeof(s_cache[index]));
    snprintf(s_cache[index].info.callsign, sizeof(s_cache[index].info.callsign), "%s", normalized);
    s_cache[index].status = ROUTE_STATUS_PENDING;
    s_cache[index].updated_ms = now;
    snprintf(s_pending, sizeof(s_pending), "%s", normalized);
    xSemaphoreGive(s_lock);
}

route_status_t route_service_get(const char *callsign, route_info_t *out)
{
    char normalized[9];
    if (!s_lock || !normalize_callsign(callsign, normalized)) return ROUTE_STATUS_NOT_FOUND;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    int index = find_entry_locked(normalized);
    route_status_t status = index >= 0 ? s_cache[index].status : ROUTE_STATUS_UNKNOWN;
    if (index >= 0 && out) *out = s_cache[index].info;
    xSemaphoreGive(s_lock);
    return status;
}

static void copy_json_string(char *dst, size_t size, const cJSON *object, const char *key)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    snprintf(dst, size, "%s", cJSON_IsString(value) && value->valuestring ? value->valuestring : "");
}

static bool parse_airport(const cJSON *airport, char *code, size_t code_size,
                          char *name, size_t name_size)
{
    if (!cJSON_IsObject(airport)) return false;
    copy_json_string(code, code_size, airport, "iata_code");
    if (!code[0]) copy_json_string(code, code_size, airport, "icao_code");
    copy_json_string(name, name_size, airport, "name");
    return code[0] || name[0];
}

static route_status_t fetch_route(const char *callsign, route_info_t *result)
{
    char path[48];
    snprintf(path, sizeof(path), "/v0/callsign/%s", callsign);
    size_t length = 0;
    int status_code = 0;
    char *body = net_http_get(ROUTE_HOST, path, 7000, "ESP32FlightTracker/1.0",
                              8192, &length, &status_code);
    if (!body) {
        ESP_LOGW(TAG, "%s lookup failed", callsign);
        return ROUTE_STATUS_UNKNOWN;
    }

    if (status_code != 200) {
        free(body);
        return status_code == 404 ? ROUTE_STATUS_NOT_FOUND : ROUTE_STATUS_UNKNOWN;
    }

    cJSON *root = cJSON_ParseWithLength(body, length);
    free(body);
    if (!root) return ROUTE_STATUS_UNKNOWN;
    const cJSON *response = cJSON_GetObjectItemCaseSensitive(root, "response");
    const cJSON *route = cJSON_IsObject(response)
        ? cJSON_GetObjectItemCaseSensitive(response, "flightroute") : NULL;
    const cJSON *origin = cJSON_IsObject(route)
        ? cJSON_GetObjectItemCaseSensitive(route, "origin") : NULL;
    const cJSON *destination = cJSON_IsObject(route)
        ? cJSON_GetObjectItemCaseSensitive(route, "destination") : NULL;

    memset(result, 0, sizeof(*result));
    snprintf(result->callsign, sizeof(result->callsign), "%s", callsign);
    bool valid = parse_airport(origin, result->origin_code, sizeof(result->origin_code),
                               result->origin_name, sizeof(result->origin_name)) &&
                 parse_airport(destination, result->destination_code, sizeof(result->destination_code),
                               result->destination_name, sizeof(result->destination_name));
    cJSON_Delete(root);
    return valid ? ROUTE_STATUS_READY : ROUTE_STATUS_NOT_FOUND;
}

void route_service_process_pending(void)
{
    if (!s_lock) return;
    char callsign[9];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    snprintf(callsign, sizeof(callsign), "%s", s_pending);
    s_pending[0] = '\0';
    xSemaphoreGive(s_lock);
    if (!callsign[0]) return;

    route_info_t result;
    route_status_t status = fetch_route(callsign, &result);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    int index = find_entry_locked(callsign);
    if (index >= 0) {
        if (status == ROUTE_STATUS_READY) s_cache[index].info = result;
        s_cache[index].status = status;
        s_cache[index].updated_ms = now_ms();
        // Network errors may be retried when this detail page is refreshed.
        if (status == ROUTE_STATUS_UNKNOWN) s_cache[index].updated_ms = 0;
    }
    xSemaphoreGive(s_lock);

    if (status == ROUTE_STATUS_READY) {
        ESP_LOGI(TAG, "%s: %s to %s", callsign, result.origin_code, result.destination_code);
    }
}
