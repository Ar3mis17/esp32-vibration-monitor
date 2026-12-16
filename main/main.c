#include <math.h>
#include <stdatomic.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mpu6050.h"
#include "nvs_flash.h"
#include "screen.h"
#include "ssd1306.h"
#include "web.h"

#define PIN_SDA    GPIO_NUM_21
#define PIN_SCL    GPIO_NUM_22
#define PIN_BUTTON GPIO_NUM_0 // BOOT button
#define PIN_LED    GPIO_NUM_2 // blue LED on the DevKit

static const char *TAG = "monitor";
static i2c_master_bus_handle_t bus;
static SemaphoreHandle_t lock;
static status_t status = {.state = ST_NO_SENSOR, .fs = VIB_FS};
static atomic_bool learn_requested;

void app_get_status(status_t *out)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    *out = status;
    xSemaphoreGive(lock);
}

void app_request_learn(void)
{
    learn_requested = true;
}

static void publish(const status_t *s)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    status = *s;
    xSemaphoreGive(lock);
}

static bool model_load(vib_model_t *m)
{
    nvs_handle_t h;
    size_t len = sizeof(*m);
    if (nvs_open("vib", NVS_READONLY, &h) != ESP_OK)
        return false;
    bool ok = nvs_get_blob(h, "model", m, &len) == ESP_OK && len == sizeof(*m) && m->version == VIB_MODEL_VERSION;
    nvs_close(h);
    return ok;
}

static void model_save(const vib_model_t *m)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("vib", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, "model", m, sizeof(*m));
        if (err == ESP_OK)
            err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK)
        ESP_LOGE(TAG, "baseline not saved, it will be lost on reset: %s", esp_err_to_name(err));
}

