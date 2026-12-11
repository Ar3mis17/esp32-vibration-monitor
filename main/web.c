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

static const char *const state_name[] = {
    "NO_SENSOR", "NO_MODEL", "LEARNING", "UNSTABLE", "HEALTHY", "ALARM",
};

static esp_err_t get_index(httpd_req_t *req)
{
    extern const char html[] asm("_binary_index_html_start");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req, html);
}

static esp_err_t get_status(httpd_req_t *req)
{
    // httpd serves one request at a time, so static buffers are safe here.
    static status_t s;
    static char buf[2048];
    app_get_status(&s);
    int n = snprintf(buf, sizeof(buf),
                     "{\"w\":%u,\"state\":\"%s\",\"progress\":%d,\"score\":%.3f,\"cause\":\"%s\","
                     "\"sigma\":%.1f,\"rms\":%.3f,\"vel\":%.3f,\"peak\":%.2f,\"kurt\":%.2f,"
                     "\"crest\":%.2f,\"fs\":%.2f,\"dsp_us\":%u,\"lost\":%u,\"k0\":%d,\"df\":%.4f,\"spec\":[",
                     (unsigned)s.windows, state_name[s.state], s.progress, s.score, vib_feat_name[s.cause],
                     s.sigma, s.r.rms_g * 1000, s.r.vel_mm_s, s.r.peak_hz, s.r.kurtosis, s.r.crest, s.fs,
                     (unsigned)s.dsp_us, (unsigned)s.overflows, VIB_BIN_LO, s.fs / VIB_N);
    // 100 bins of at most 9 characters fit in what is left of the buffer.
    for (int k = VIB_BIN_LO; k < VIB_BIN_HI; k++)
        n += snprintf(buf + n, sizeof(buf) - n, "%s%.3f", k > VIB_BIN_LO ? "," : "", sqrtf(s.r.spec[k]) * 1000);
    n += snprintf(buf + n, sizeof(buf) - n, "]}");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, buf, n);
}

static esp_err_t post_learn(httpd_req_t *req)
{
    app_request_learn();
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static void load_or_make_key(void)
{
    // No 0/O or 1/l: people have to read this off a small screen.
    static const char set[] = "abcdefghijkmnpqrstuvwxyz23456789"; // 32 symbols
    nvs_handle_t h;
    size_t len = sizeof(pass);
    ESP_ERROR_CHECK(nvs_open("wifi", NVS_READWRITE, &h));
    if (nvs_get_str(h, "key", pass, &len) != ESP_OK || strlen(pass) != sizeof(pass) - 1) {
        bootloader_random_enable(); // true entropy while the radio is still off
        for (size_t i = 0; i < sizeof(pass) - 1; i++)
            pass[i] = set[esp_random() % 32]; // 50 bits in total
        bootloader_random_disable();
        pass[sizeof(pass) - 1] = 0;
        ESP_ERROR_CHECK(nvs_set_str(h, "key", pass));
        ESP_ERROR_CHECK(nvs_commit(h));
    }
    nvs_close(h);
}

const net_info_t *web_start(void)
{
    load_or_make_key();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));

    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP));
    snprintf(ssid, sizeof(ssid), "VibMonitor-%02X%02X", mac[4], mac[5]);
    wifi_config_t cfg = {.ap = {.channel = 6, .max_connection = 4, .authmode = WIFI_AUTH_WPA2_PSK}};
    memcpy(cfg.ap.ssid, ssid, strlen(ssid) + 1);
    memcpy(cfg.ap.password, pass, sizeof(pass));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    httpd_handle_t srv;
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.lru_purge_enable = true; // a phone that walked away must not hold a socket forever
    ESP_ERROR_CHECK(httpd_start(&srv, &hc));
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = get_index},
        {.uri = "/api/status", .method = HTTP_GET, .handler = get_status},
        {.uri = "/api/learn", .method = HTTP_POST, .handler = post_learn},
    };
    for (int i = 0; i < 3; i++)
        ESP_ERROR_CHECK(httpd_register_uri_handler(srv, &uris[i]));

    static net_info_t net = {ssid, pass};
    // Reading this port needs the same physical access as reading the OLED.
    ESP_LOGI(TAG, "dashboard: join %s, key %s, open http://192.168.4.1", ssid, pass);
    return &net;
}
