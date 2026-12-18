#ifndef THEME_API_H
#define THEME_API_H

#include "esp_http_server.h"

#define DEFAULT_THEME "dark"
#define DEFAULT_COLORS "{ "\
        "\"--primary-color\":\"#FFAC46\", "\
        "\"--primary-color-text\":\"#16100B\", "\
        "\"--highlight-bg\":\"#FFAC46\", "\
        "\"--highlight-text-color\":\"#16100B\", "\
        "\"--focus-ring\":\"0 0 0 0.2rem rgba(255,172,70,0.2)\", "\
        "\"--slider-bg\":\"#dee2e6\", "\
        "\"--slider-range-bg\":\"#FFAC46\", "\
        "\"--slider-handle-bg\":\"#FFAC46\", "\
        "\"--progressbar-bg\":\"#dee2e6\", "\
        "\"--progressbar-value-bg\":\"#FFAC46\", "\
        "\"--checkbox-border\":\"#FFAC46\", "\
        "\"--checkbox-bg\":\"#FFAC46\", "\
        "\"--checkbox-hover-bg\":\"#FFC177\", "\
        "\"--button-bg\":\"#FFAC46\", "\
        "\"--button-hover-bg\":\"#FFC177\", "\
        "\"--button-focus-shadow\":\"0 0 0 2px #ffffff, 0 0 0 4px #FFAC46\", "\
        "\"--togglebutton-bg\":\"#FFAC46\", "\
        "\"--togglebutton-border\":\"1px solid #FFAC46\", "\
        "\"--togglebutton-hover-bg\":\"#FFC177\", "\
        "\"--togglebutton-hover-border\":\"1px solid #FFC177\", "\
        "\"--togglebutton-text-color\":\"#16100B\" "\
        "}"

// Register theme API endpoints
esp_err_t register_theme_api_endpoints(httpd_handle_t server, void* ctx);

#endif // THEME_API_H
