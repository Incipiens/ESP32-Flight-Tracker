#include "sdlog.h"
#include "esp_vfs_fat.h"
#include "driver/spi_common.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"
#include <sys/stat.h>
#include <time.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "sdlog";

// SD slot on the JC3248W535 family: standard SPI-mode wiring shared by the
// Sunton/Guition ESP32-S3 boards this codebase targets (CS/MOSI/SCK/MISO =
// 10/11/12/13). The LCD's QSPI bus already owns SPI2_HOST (see board.c), so
// this uses SPI3_HOST to avoid a conflict.
#define SD_PIN_CS   GPIO_NUM_10
#define SD_PIN_MOSI GPIO_NUM_11
#define SD_PIN_SCK  GPIO_NUM_12
#define SD_PIN_MISO GPIO_NUM_13
#define SD_SPI_HOST SPI3_HOST
#define MOUNT_POINT SDLOG_MOUNT_POINT

static bool s_mounted = false;
static sdmmc_card_t *s_card = NULL;

void sdlog_init(void)
{
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = SD_PIN_MOSI,
        .miso_io_num = SD_PIN_MISO,
        .sclk_io_num = SD_PIN_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };
    esp_err_t err = spi_bus_initialize(SD_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "spi bus init failed: %s - SD logging disabled", esp_err_to_name(err));
        return;
    }

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SD_SPI_HOST;
    sdspi_device_config_t slot_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_cfg.gpio_cs = SD_PIN_CS;
    slot_cfg.host_id = SD_SPI_HOST;

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 3,
        .allocation_unit_size = 16 * 1024,
    };

    err = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot_cfg, &mount_cfg, &s_card);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no SD card / mount failed (%s) - logging disabled", esp_err_to_name(err));
        return;
    }

    s_mounted = true;
    ESP_LOGI(TAG, "SD mounted: %s, %llu MB", s_card->cid.name,
             (unsigned long long)s_card->csd.capacity * s_card->csd.sector_size / (1024 * 1024));

    struct stat st;
    if (stat(MOUNT_POINT "/logs", &st) != 0) mkdir(MOUNT_POINT "/logs", 0777);
}

bool sdlog_is_mounted(void) { return s_mounted; }

void sdlog_note_contact(const aircraft_t *ac)
{
    if (!s_mounted || !ac) return;

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);

    char path[64];
    snprintf(path, sizeof(path), MOUNT_POINT "/logs/%04d-%02d-%02d.csv",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);

    struct stat st;
    bool is_new_file = (stat(path, &st) != 0);

    FILE *f = fopen(path, "a");
    if (!f) {
        ESP_LOGW(TAG, "open %s failed", path);
        return;
    }
    if (is_new_file) {
        fputs("time,hex,callsign,type,alt_ft,gs_kt,lat,lon\n", f);
    }
    char timebuf[9];
    strftime(timebuf, sizeof(timebuf), "%H:%M:%S", &tmv);
    fprintf(f, "%s,%s,%s,%s,%ld,%ld,%.5f,%.5f\n",
            timebuf, ac->hex, ac->callsign, ac->ac_type,
            (long)ac->alt_baro_ft, (long)ac->gs_knots, ac->lat, ac->lon);
    fclose(f);
}
