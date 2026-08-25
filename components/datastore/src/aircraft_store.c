#include "aircraft_store.h"

#include <string.h>
#include <math.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

typedef struct {
    aircraft_trail_point_t point[AIRCRAFT_TRAIL_CAP];
    uint8_t count;
} trail_t;

static aircraft_t s_store[AIRCRAFT_STORE_CAP];
static trail_t s_trails[AIRCRAFT_STORE_CAP];
static size_t s_count = 0;
static SemaphoreHandle_t s_lock = NULL;

static bool lock_take(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    return xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE;
}
static void lock_give(void) { xSemaphoreGive(s_lock); }

static int find_idx(const char *hex)
{
    for (size_t i = 0; i < s_count; i++)
        if (strncmp(s_store[i].hex, hex, AC_HEX_MAX) == 0) return (int)i;
    return -1;
}

void aircraft_store_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    lock_take();
    s_count = 0;
    memset(s_trails, 0, sizeof(s_trails));
    lock_give();
}

size_t aircraft_store_count(void)
{
    size_t n = 0;
    if (lock_take()) { n = s_count; lock_give(); }
    return n;
}

size_t aircraft_store_snapshot(aircraft_t *out, size_t max)
{
    size_t n = 0;
    if (lock_take()) {
        n = (s_count < max) ? s_count : max;
        memcpy(out, s_store, n * sizeof(aircraft_t));
        lock_give();
    }
    return n;
}

bool aircraft_store_upsert(const aircraft_t *ac)
{
    if (!ac || ac->hex[0] == '\0') return false;
    if (!lock_take()) return false;
    int idx = find_idx(ac->hex);
    bool is_new = (idx < 0);
    aircraft_t *dst;
    size_t store_idx;
    if (idx >= 0) {
        store_idx = (size_t)idx;
        dst = &s_store[store_idx];
    } else if (s_count < AIRCRAFT_STORE_CAP) {
        store_idx = s_count++;
        dst = &s_store[store_idx];
        memset(&s_trails[store_idx], 0, sizeof(s_trails[store_idx]));
    } else {
        // full: evict farthest; unknown distance ranks last
        size_t victim = 0;
        double worst = -1;
        for (size_t i = 0; i < s_count; i++) {
            double d = (s_store[i].dst_nm < 0) ? 1e9 : s_store[i].dst_nm;
            if (d > worst) { worst = d; victim = i; }
        }
        double incoming = (ac->dst_nm < 0) ? 1e9 : ac->dst_nm;
        if (incoming >= worst) {
            lock_give();
            return false;
        }
        store_idx = victim;
        dst = &s_store[store_idx];
        memset(&s_trails[store_idx], 0, sizeof(s_trails[store_idx]));
    }
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    trail_t *trail = &s_trails[store_idx];
    bool append = ac->lat != 0 && ac->lon != 0;
    if (append && trail->count > 0) {
        aircraft_trail_point_t *last = &trail->point[trail->count - 1];
        append = fabs((double)last->lat - ac->lat) > 0.00001 ||
                 fabs((double)last->lon - ac->lon) > 0.00001;
    }
    if (append) {
        if (trail->count == AIRCRAFT_TRAIL_CAP) {
            memmove(&trail->point[0], &trail->point[1],
                    (AIRCRAFT_TRAIL_CAP - 1) * sizeof(trail->point[0]));
            trail->count--;
        }
        trail->point[trail->count++] = (aircraft_trail_point_t){(float)ac->lat, (float)ac->lon};
    }
    *dst = *ac;
    dst->last_seen_ms = now;
    lock_give();
    return is_new;
}

void aircraft_store_prune(uint32_t ttl_ms)
{
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (!lock_take()) return;
    size_t w = 0;
    for (size_t r = 0; r < s_count; r++) {
        if ((now - s_store[r].last_seen_ms) <= ttl_ms) {
            if (w != r) {
                s_store[w] = s_store[r];
                s_trails[w] = s_trails[r];
            }
            w++;
        }
    }
    s_count = w;
    lock_give();
}

size_t aircraft_store_trail_snapshot(const char *hex,
                                     aircraft_trail_point_t *out, size_t max)
{
    if (!hex || !out || max == 0) return 0;
    size_t n = 0;
    if (lock_take()) {
        int idx = find_idx(hex);
        if (idx >= 0) {
            n = s_trails[idx].count < max ? s_trails[idx].count : max;
            memcpy(out, s_trails[idx].point, n * sizeof(*out));
        }
        lock_give();
    }
    return n;
}
