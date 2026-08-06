#include "net_sntp.h"

#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "esp_sntp.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "sntp";
static volatile bool s_synced = false;

static void on_sync(struct timeval *tv)
{
    (void)tv;
    s_synced = true;
    ESP_LOGI(TAG, "time synced");
}

void net_sntp_set_tz(int tz_offset_min)
{
    // POSIX TZ signs are reversed: UTC-01 means one hour east of UTC.
    char tz[16];
    int off = tz_offset_min;
    char sign = (off >= 0) ? '-' : '+';
    int ah = abs(off) / 60;
    int am = abs(off) % 60;
    snprintf(tz, sizeof(tz), "UTC%c%02d:%02d", sign, ah, am);
    setenv("TZ", tz, 1);
    tzset();
}

esp_err_t net_sntp_start(int tz_offset_min)
{
    net_sntp_set_tz(tz_offset_min);

    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.smooth_sync = false;
    cfg.sync_cb = on_sync;
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) return err;
    esp_netif_sntp_start();
    err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(15000));
    if (err != ESP_OK) ESP_LOGW(TAG, "initial time sync pending: %s", esp_err_to_name(err));
    return err;
}

bool net_sntp_is_synced(void) { return s_synced; }

void net_sntp_format_clock(char *buf, size_t bufsz)
{
    if (!buf || bufsz < 6) return;
    if (!s_synced) { snprintf(buf, bufsz, "--:--"); return; }
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    snprintf(buf, bufsz, "%02d:%02d", tm.tm_hour, tm.tm_min);
}
