#include "web.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "bootloader_random.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "nvs.h"

static const char *TAG = "web";
static char ssid[32], pass[11];

static esp_err_t get_index(httpd_req_t *req)
{
    extern const char html[] asm("_binary_index_html_start");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req, html);
}

