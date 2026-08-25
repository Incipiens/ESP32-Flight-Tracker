#include "net_wifi.h"
#include "net_config_web.h"
#include "esp_bus.h"
#include "esp_wifi_manager.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "wifi";
static bool s_initialized = false;

esp_err_t net_wifi_init(void)
{
    if (s_initialized) return ESP_OK;
    esp_err_t err = esp_bus_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    wifi_manager_config_t config = {
        .max_retry_per_network = 3,
        .retry_interval_ms = 3000,
        .retry_max_interval_ms = 30000,
        .auto_reconnect = true,
        // Credentials are provisioned at runtime via the FlightTracker-Setup
        // AP / captive portal below and stored by esp_wifi_manager (NVS) -
        // never hardcode a network here, this file is public.
        .default_ap = {
            .ssid = "FlightTracker-Setup",
            .channel = 6,
            .max_connections = 4,
            .ip = "192.168.4.1",
            .netmask = "255.255.255.0",
            .gateway = "192.168.4.1",
            .dhcp_start = "192.168.4.2",
            .dhcp_end = "192.168.4.20",
        },
        .enable_captive_portal = true,
        .stop_ap_on_connect = true,
        .start_ap_on_init = false,
        .http = {
            .enable = true,
            .api_base_path = "/api/wifi",
        },
        .mdns = {
            .enable = true,
            .hostname = "flight-tracker",
            .instance_name = "ESP32 Flight Tracker",
        },
    };
    err = wifi_manager_init(&config);
    if (err == ESP_OK) {
        s_initialized = true;
        esp_err_t web_err = net_config_web_register(wifi_manager_get_httpd());
        if (web_err != ESP_OK) {
            ESP_LOGW(TAG, "application settings page unavailable: %s", esp_err_to_name(web_err));
        }
        ESP_LOGI(TAG, "managed Wi-Fi and captive portal started");
    }
    return err;
}

esp_err_t net_wifi_wait_connected(uint32_t timeout_ms)
{
    return wifi_manager_wait_connected(timeout_ms);
}

esp_err_t net_wifi_start_ap(const char *ssid)
{
    wifi_mgr_ap_config_t config = {0};
    if (wifi_manager_get_ap_config(&config) != ESP_OK) {
        snprintf(config.ip, sizeof(config.ip), "192.168.4.1");
        snprintf(config.netmask, sizeof(config.netmask), "255.255.255.0");
        snprintf(config.gateway, sizeof(config.gateway), "192.168.4.1");
    }
    if (ssid && ssid[0]) snprintf(config.ssid, sizeof(config.ssid), "%s", ssid);
    return wifi_manager_start_ap(&config);
}

bool net_wifi_is_connected(void)
{
    return s_initialized && wifi_manager_is_connected();
}

bool net_wifi_get_ip_str(char *buf, size_t bufsz)
{
    if (!buf || bufsz == 0) return false;
    wifi_status_t status;
    if (!net_wifi_is_connected() || wifi_manager_get_status(&status) != ESP_OK) return false;
    snprintf(buf, bufsz, "%s", status.ip);
    return true;
}

int net_wifi_get_rssi(void)
{
    wifi_status_t status;
    if (!net_wifi_is_connected() || wifi_manager_get_status(&status) != ESP_OK) return 0;
    return status.rssi;
}
