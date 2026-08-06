#include "net_config_web.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_settings.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "net_sntp.h"

static const char *TAG = "web_config";

static char *form_value(char *body, const char *key)
{
    size_t key_len = strlen(key);
    for (char *field = strtok(body, "&"); field; field = strtok(NULL, "&")) {
        if (strncmp(field, key, key_len) == 0 && field[key_len] == '=') {
            return field + key_len + 1;
        }
    }
    return NULL;
}

static bool parse_coordinate(const char *text, double min, double max, double *value)
{
    if (!text || !text[0]) return false;
    errno = 0;
    char *end = NULL;
    double parsed = strtod(text, &end);
    if (errno || end == text || *end != '\0' || parsed < min || parsed > max) return false;
    *value = parsed;
    return true;
}

static bool parse_integer(const char *text, long min, long max, long *value)
{
    if (!text || !text[0]) return false;
    errno = 0;
    char *end = NULL;
    long parsed = strtol(text, &end, 10);
    if (errno || end == text || *end != '\0' || parsed < min || parsed > max) return false;
    *value = parsed;
    return true;
}

static esp_err_t settings_get_handler(httpd_req_t *req)
{
    settings_t settings;
    settings_get(&settings);

    const size_t page_size = 2900;
    char *page = malloc(page_size);
    if (!page) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
    int len = snprintf(page, page_size,
        "<!doctype html><html><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>Flight Tracker Settings</title>"
        "<style>*{box-sizing:border-box}body{margin:0;padding:20px;background:#07111d;color:#dbe9f4;font:16px system-ui,sans-serif}"
        ".card{max-width:460px;margin:auto;padding:22px;background:#101f2d;border:1px solid #284258;border-radius:14px}"
        "h1{margin:0 0 8px;color:#70f0a0;font-size:1.45rem}p{color:#9db2c2;line-height:1.45}"
        ".row{display:grid;grid-template-columns:1fr 1fr;gap:12px}label{display:block;margin:14px 0 5px;color:#a9c4d8;font-size:.9rem}"
        "input{width:100%%;padding:11px;border:1px solid #365269;border-radius:8px;background:#081521;color:white;font-size:1rem}"
        "input[type=checkbox]{width:auto;margin-right:8px}.check{margin-top:16px;color:#dbe9f4}"
        "button{width:100%%;margin-top:20px;padding:12px;border:0;border-radius:8px;background:#25864b;color:white;font-weight:700;font-size:1rem}"
        ".current{padding:10px;background:#081521;border-radius:8px;color:#70f0a0}.links{text-align:center;margin-top:16px}.links a{color:#77bfff}"
        "@media(max-width:420px){.row{grid-template-columns:1fr}}"
        "</style></head><body><main class=card>"
        "<h1>Flight Tracker</h1><p>Set the center point used by the radar and adsb.fi query.</p>"
        "<div class=current>Current: %.6f, %.6f</div>"
        "<form method=post action=/settings><div class=row><div>"
        "<label for=lat>Latitude</label><input id=lat name=lat type=number step=0.000001 min=-90 max=90 required value='%.6f'>"
        "</div><div><label for=lon>Longitude</label><input id=lon name=lon type=number step=0.000001 min=-180 max=180 required value='%.6f'>"
        "</div></div>"
        "<label for=tz>TZ offset (minutes from UTC)</label>"
        "<input id=tz name=tz type=number step=1 min=-840 max=840 required value='%d'>"
        "<label class=check><input name=runways type=checkbox value=1 %s>Show airport runways</label>"
        "<label class=check><input name=trails type=checkbox value=1 %s>Show aircraft trails</label>"
        "<button type=submit>Save radar settings</button></form>"
        "<div class=links><a href='/'>Wi-Fi setup</a></div>"
        "</main></body></html>",
        settings.lat, settings.lon, settings.lat, settings.lon,
        settings.tz_offset_min,
        settings.show_runways ? "checked" : "",
        settings.show_trails ? "checked" : "");

    if (len < 0 || len >= (int)page_size) {
        free(page);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "page overflow");
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    esp_err_t err = httpd_resp_send(req, page, len);
    free(page);
    return err;
}

static esp_err_t settings_post_handler(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len >= 256) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid form");
    }

    char body[256];
    int received = 0;
    while (received < req->content_len) {
        int n = httpd_req_recv(req, body + received, req->content_len - received);
        if (n <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "incomplete form");
        received += n;
    }
    body[received] = '\0';

    // strtok mutates its input, so extract each field from a separate copy.
    char lat_body[256], lon_body[256], tz_body[256];
    snprintf(lat_body, sizeof(lat_body), "%s", body);
    snprintf(lon_body, sizeof(lon_body), "%s", body);
    snprintf(tz_body, sizeof(tz_body), "%s", body);
    char *lat_text = form_value(lat_body, "lat");
    char *lon_text = form_value(lon_body, "lon");
    char *tz_text = form_value(tz_body, "tz");
    double lat, lon;
    if (!parse_coordinate(lat_text, -90.0, 90.0, &lat) ||
        !parse_coordinate(lon_text, -180.0, 180.0, &lon)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid latitude or longitude");
    }
    long tz_offset_min;
    if (!parse_integer(tz_text, -840, 840, &tz_offset_min)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid timezone offset");
    }

    bool show_runways = strstr(body, "runways=1") != NULL;
    bool show_trails = strstr(body, "trails=1") != NULL;
    esp_err_t err = settings_set_location(lat, lon);
    if (err == ESP_OK) err = settings_set_toggle_runways(show_runways);
    if (err == ESP_OK) err = settings_set_toggle_trails(show_trails);
    if (err == ESP_OK) err = settings_set_tz((int)tz_offset_min);
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "save failed");
    net_sntp_set_tz((int)tz_offset_min);
    ESP_LOGI(TAG, "radar center updated to %.6f, %.6f, runways=%s, trails=%s, tz=%ldmin",
             lat, lon, show_runways ? "on" : "off", show_trails ? "on" : "off", tz_offset_min);

    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/settings");
    return httpd_resp_send(req, NULL, 0);
}

esp_err_t net_config_web_register(httpd_handle_t server)
{
    if (!server) return ESP_ERR_INVALID_ARG;
    const httpd_uri_t get = {
        .uri = "/settings",
        .method = HTTP_GET,
        .handler = settings_get_handler,
    };
    const httpd_uri_t post = {
        .uri = "/settings",
        .method = HTTP_POST,
        .handler = settings_post_handler,
    };
    esp_err_t err = httpd_register_uri_handler(server, &get);
    if (err != ESP_OK) return err;
    return httpd_register_uri_handler(server, &post);
}
