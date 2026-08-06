#include "net_http.h"

#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"

static const char *TAG = "net_http";

#define NET_HTTP_INITIAL_CAP 8192

// PSRAM first for transient bodies, internal RAM as fallback
static char *buf_alloc(size_t n)
{
    char *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    return p ? p : malloc(n);
}

static char *buf_realloc(char *p, size_t n)
{
    char *q = heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM);
    return q ? q : realloc(p, n);
}

char *net_http_get(const char *host, const char *path, uint32_t timeout_ms,
                   const char *user_agent, size_t max_len,
                   size_t *out_len, int *out_status)
{
    if (out_len) *out_len = 0;
    if (out_status) *out_status = 0;
    if (!host || !path) return NULL;

    esp_http_client_config_t cfg = {
        .host = host,
        .path = path,
        .transport_type = HTTP_TRANSPORT_OVER_SSL,
        .timeout_ms = (int)timeout_ms,
        .user_agent = user_agent,
        .disable_auto_redirect = false,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return NULL;

    esp_err_t err = esp_http_client_open(cli, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s open failed: %s", host, esp_err_to_name(err));
        esp_http_client_cleanup(cli);
        return NULL;
    }
    (void)esp_http_client_fetch_headers(cli);

    size_t cap = NET_HTTP_INITIAL_CAP;
    if (cap > max_len + 1) cap = max_len + 1;
    char *buf = buf_alloc(cap);
    if (!buf) {
        esp_http_client_close(cli);
        esp_http_client_cleanup(cli);
        return NULL;
    }

    size_t len = 0;
    while (len < max_len) {
        if (len + 1 >= cap) {
            size_t ncap = cap * 2;
            if (ncap > max_len + 1) ncap = max_len + 1;
            if (ncap <= cap) break;
            char *grown = buf_realloc(buf, ncap);
            if (!grown) break;
            buf = grown;
            cap = ncap;
        }
        int r = esp_http_client_read(cli, buf + len, cap - len - 1);
        if (r <= 0) break;
        len += (size_t)r;
    }
    buf[len] = '\0';

    int status = esp_http_client_get_status_code(cli);
    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);

    if (out_len) *out_len = len;
    if (out_status) *out_status = status;
    return buf;
}
