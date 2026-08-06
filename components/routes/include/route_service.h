#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ROUTE_CODE_MAX 8
#define ROUTE_NAME_MAX 64

typedef enum {
    ROUTE_STATUS_UNKNOWN = 0,
    ROUTE_STATUS_PENDING,
    ROUTE_STATUS_READY,
    ROUTE_STATUS_NOT_FOUND,
} route_status_t;

typedef struct {
    char callsign[9];
    char origin_code[ROUTE_CODE_MAX];
    char origin_name[ROUTE_NAME_MAX];
    char destination_code[ROUTE_CODE_MAX];
    char destination_name[ROUTE_NAME_MAX];
} route_info_t;

esp_err_t route_service_init(void);
void route_service_request(const char *callsign);
route_status_t route_service_get(const char *callsign, route_info_t *out);
// Execute at most one queued lookup. Call only from the networking task.
void route_service_process_pending(void);

#ifdef __cplusplus
}
#endif
