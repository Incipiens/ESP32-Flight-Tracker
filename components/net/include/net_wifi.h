#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Start the managed Wi-Fi client, captive portal, DNS, Web UI and reconnect logic.
esp_err_t net_wifi_init(void);

esp_err_t net_wifi_wait_connected(uint32_t timeout_ms);

esp_err_t net_wifi_start_ap(const char *ssid);

bool net_wifi_is_connected(void);
bool net_wifi_get_ip_str(char *buf, size_t bufsz);
int net_wifi_get_rssi(void);

#ifdef __cplusplus
}
#endif
