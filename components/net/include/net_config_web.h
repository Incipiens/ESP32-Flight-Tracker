#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

// Register application settings on esp_wifi_manager's shared HTTP server.
esp_err_t net_config_web_register(httpd_handle_t server);
