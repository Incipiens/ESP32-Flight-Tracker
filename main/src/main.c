#include "board.h"
#include "app_settings.h"
#include "aircraft_store.h"
#include "adsb_client.h"
#include "sdlog.h"
#include "route_service.h"
#include "net_sntp.h"
#include "net_wifi.h"
#include "ui.h"

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_lvgl_port.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";
static void ui_status_async(const char *message, ui_screen_t screen)
{
    if (!lvgl_port_lock(1000)) return;
    if (message) ui_set_status(message);
    ui_show_screen(screen);
    lvgl_port_unlock();
}

static void network_task(void *arg)
{
    (void)arg;
    settings_t settings;
    ui_status_async("Connecting to Wi-Fi", UI_SCREEN_RADAR);
    esp_err_t err = net_wifi_wait_connected(30000);
    while (err != ESP_OK) {
        // esp_wifi_manager owns the setup AP, DNS, scan UI and credentials.
        ui_status_async("Open FlightTracker-Setup", UI_SCREEN_SETUP);
        err = net_wifi_wait_connected(5000);
    }

    settings_get(&settings);
    err = net_sntp_start(settings.tz_offset_min);
    ui_status_async(err == ESP_OK ? "Connected" : "Waiting for network time",
                    UI_SCREEN_RADAR);

    unsigned consecutive_fetch_failures = 0;
    for (;;) {
        settings_get(&settings);
        if (net_wifi_is_connected() && net_sntp_is_synced()) {
            int fetch_nm = settings_range_fetch_nm(settings.range_preset);
            err = adsb_client_fetch(settings.lat, settings.lon, fetch_nm,
                                    settings.show_ground);
            if (err == ESP_OK) {
                consecutive_fetch_failures = 0;
                // prune after a fresh fetch; keep the last picture during an outage
                uint32_t ttl = settings.refresh_ms * 6;
                if (ttl < 60000) ttl = 60000;
                aircraft_store_prune(ttl);
            } else if (++consecutive_fetch_failures == 3) {
                if (lvgl_port_lock(1000)) {
                    ui_set_status("ADS-B temporarily unavailable");
                    lvgl_port_unlock();
                }
            }
            route_service_process_pending();
        }

        if (lvgl_port_lock(1000)) {
            ui_refresh_data();
            lvgl_port_unlock();
        }

        uint32_t wait_ms = settings.refresh_ms;
        if (wait_ms < 1000) wait_ms = 1000;
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    ESP_ERROR_CHECK(esp_netif_init());
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) ESP_ERROR_CHECK(err);

    sdlog_init(); // no card / mount failure just disables logging, not fatal
    ESP_ERROR_CHECK(settings_init()); // may restore from SD backup if NVS is empty
    aircraft_store_init();
    ESP_ERROR_CHECK(adsb_client_init());
    ESP_ERROR_CHECK(route_service_init());
    ESP_ERROR_CHECK(board_init());

    if (lvgl_port_lock(1000)) {
        ESP_ERROR_CHECK(ui_init());
        lvgl_port_unlock();
    }

    ESP_ERROR_CHECK(net_wifi_init());
    BaseType_t task_ok = xTaskCreatePinnedToCore(
        network_task, "network", 10 * 1024, NULL, 5, NULL, 0);
    ESP_ERROR_CHECK(task_ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    ESP_LOGI(TAG, "Flight Tracker started: UI core 1, network core 0");
}
