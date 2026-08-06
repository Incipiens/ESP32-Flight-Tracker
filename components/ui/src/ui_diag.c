#include "ui.h"
#include "ui_internal.h"
#include "ui_theme.h"
#include "aircraft_store.h"
#include "adsb_client.h"
#include "net_wifi.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lvgl.h"

static lv_obj_t *s_body;

void ui_diag_create(lv_obj_t *content)
{
    const ui_palette_t *pal = ui_get_palette();
    lv_obj_t *card = ui_card(content, UI_WIDTH - 24, UI_CONTENT_H - 20);
    lv_obj_align(card, LV_ALIGN_TOP_MID, 0, 6);

    lv_obj_t *title = ui_label(card, UI_FONT_BODY, pal->accent);
    lv_label_set_text(title, "Diagnostics");
    s_body = ui_label(card, UI_FONT_SMALL, pal->text);
    lv_label_set_long_mode(s_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_body, lv_pct(100));
    ui_diag_refresh();
}

void ui_diag_refresh(void)
{
    if (!s_body) return;
    char ip[24] = "not connected";
    (void)net_wifi_get_ip_str(ip, sizeof(ip));
    uint64_t uptime_s = esp_timer_get_time() / 1000000ULL;
    char text[420];
    snprintf(text, sizeof(text),
             "#73B7FF Network#\n"
             "IP: %s\nRSSI: %d dBm\n\n"
             "#73B7FF Memory#\n"
             "Free heap: %u KB\nFree PSRAM: %u KB\nMinimum heap: %u KB\n\n"
             "#73B7FF ADS-B#\n"
             "Aircraft: %u\nLast fetch: %s\nLatency: %u ms\nPayload: %u bytes\n\n"
             "#73B7FF Runtime#\nUptime: %llu:%02llu:%02llu",
             ip, net_wifi_get_rssi(),
             (unsigned)(esp_get_free_heap_size() / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(esp_get_minimum_free_heap_size() / 1024),
             (unsigned)aircraft_store_count(),
             adsb_client_last_ok() ? "OK" : "waiting / failed",
             (unsigned)adsb_client_last_latency_ms(),
             (unsigned)adsb_client_last_bytes(),
             uptime_s / 3600ULL, (uptime_s / 60ULL) % 60ULL, uptime_s % 60ULL);
    lv_label_set_recolor(s_body, true);
    lv_label_set_text(s_body, text);
}
