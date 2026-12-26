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
#include "record.h"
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

// Samples, analyses and scores. The FIFO buffers 170 ms and a window takes a few
// milliseconds to analyse, so one task does both and no sample queue is needed.
static void vib_task(void *arg)
{
    static vib_sample_t win[VIB_N];
    static vib_trainer_t trainer;
    static vib_model_t model;
    static status_t s;
    vib_alarm_t alarm = {0};
    int fill = 0;
    bool sensor_ok = false, missing_logged = false;

    app_get_status(&s);
    state_t mode = model_load(&model) ? ST_HEALTHY : ST_NO_MODEL; // resumes when the sensor answers
    int64_t t0 = 0;
    uint32_t counted = 0;

    for (TickType_t wake = xTaskGetTickCount();; xTaskDelayUntil(&wake, pdMS_TO_TICKS(20))) {
        if (!sensor_ok) {
            if (mpu6050_init(bus) != ESP_OK) {
                if (!missing_logged)
                    ESP_LOGW(TAG, "MPU6050 not found on SDA=D21 SCL=D22, retrying");
                missing_logged = true;
                s.state = ST_NO_SENSOR;
                publish(&s);
                vTaskDelay(pdMS_TO_TICKS(500));
                wake = xTaskGetTickCount();
                continue;
            }
            sensor_ok = true;
            missing_logged = false;
            fill = 0;
            t0 = 0;
            if (mode == ST_LEARNING)
                vib_train_start(&trainer); // a gap would spoil the baseline
            wake = xTaskGetTickCount();
        }
        if (atomic_exchange(&learn_requested, false)) {
            vib_train_start(&trainer);
            mode = ST_LEARNING;
            ESP_LOGI(TAG, "learning a new baseline");
        }

        int n, room;
        do {
            room = VIB_N - fill < MPU_BURST ? VIB_N - fill : MPU_BURST;
            n = mpu6050_read(&win[fill], room);
            if (n == MPU_ERROR) {
                ESP_LOGW(TAG, "sensor stopped answering");
                record_gap();
                sensor_ok = false;
                break;
            }
            if (n == MPU_OVERFLOW) {
                s.overflows++;
                record_gap();
                fill = 0;
                t0 = 0;
                break;
            }
            record_push(&win[fill], n);
            fill += n;
            counted += n;

            // The sensor clock is only good to about 1 %. Time it against the
            // ESP32 crystal so the frequency axis is right. Only an emptied FIFO
            // gives an exact count.
            int64_t now = esp_timer_get_time();
            bool drained = n < room;
            if (drained && !t0) {
                t0 = now;
                counted = 0;
            } else if (drained && now - t0 > 10000000) {
                s.fs = counted * 1e6f / (now - t0);
                t0 = now;
                counted = 0;
            }
            if (fill < VIB_N)
                continue;

            vib_analyze(win, s.fs, &s.r);
            memmove(win, win + VIB_HOP, (VIB_N - VIB_HOP) * sizeof(win[0]));
            fill = VIB_N - VIB_HOP;

            if (mode == ST_LEARNING) {
                vib_train_t t = vib_train_add(&trainer, s.r.feat);
                s.progress = vib_train_percent(&trainer);
                if (t == VIB_TRAINED) {
                    model = trainer.model;
                    model_save(&model);
                    alarm = (vib_alarm_t){0};
                    mode = ST_HEALTHY;
                    ESP_LOGI(TAG, "baseline learned, limit %.1f", model.threshold);
                } else if (t == VIB_UNSTABLE) {
                    mode = ST_UNSTABLE;
                    ESP_LOGW(TAG, "baseline rejected: the machine changed while learning");
                }
            } else if (mode == ST_HEALTHY || mode == ST_ALARM) {
                s.score = vib_score(&model, s.r.feat, &s.cause, &s.sigma);
                state_t next = vib_alarm_update(&alarm, s.score) ? ST_ALARM : ST_HEALTHY;
                if (next != mode)
                    ESP_LOGW(TAG, "%s: score %.2f, %s %+.1f sigma", next == ST_ALARM ? "ANOMALY" : "recovered",
                             s.score, vib_feat_name[s.cause], s.sigma);
                mode = next;
            }
            s.dsp_us = esp_timer_get_time() - now;
            s.state = mode;
            s.windows++;
            publish(&s);
            gpio_set_level(PIN_LED, mode == ST_ALARM);
            if (s.windows % 4 == 0)
                ESP_LOGI(TAG, "win=%u state=%d rms=%.2fmg vel=%.2fmm/s peak=%.1fHz score=%.2f fs=%.1fHz dsp=%uus lost=%u",
                         (unsigned)s.windows, s.state, s.r.rms_g * 1000, s.r.vel_mm_s, s.r.peak_hz, s.score, s.fs,
                         (unsigned)s.dsp_us, (unsigned)s.overflows);
        } while (n == room);
    }
}

// Redraws the OLED five times a second and reads the BOOT button:
// tap switches page, holding for a second learns a new baseline.
static void ui_task(void *arg)
{
    const net_info_t *net = arg;
    static status_t s;
    bool oled_ok = false, info_page = false;
    int held = 0;
    for (int tick = 0;; tick++, vTaskDelay(pdMS_TO_TICKS(50))) {
        if (gpio_get_level(PIN_BUTTON) == 0) {
            if (++held == 20) {
                info_page = false;
                app_request_learn();
            }
        } else {
            if (held > 0 && held < 20)
                info_page = !info_page;
            held = 0;
        }
        if (tick % 4)
            continue;
        if (!oled_ok) {
            if (tick % 20)
                continue;
            oled_ok = ssd1306_init(bus) == ESP_OK;
            if (!oled_ok)
                continue;
        }
        app_get_status(&s);
        if (info_page)
            screen_draw_info(&s, net);
        else
            screen_draw_main(&s);
        oled_ok = ssd1306_flush() == ESP_OK;
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_SDA,
        .scl_io_num = PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, // weak helper; the modules carry their own pull-ups
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));
    ESP_ERROR_CHECK(gpio_set_direction(PIN_LED, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_direction(PIN_BUTTON, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(PIN_BUTTON, GPIO_PULLUP_ONLY));

    record_init();
    lock = xSemaphoreCreateMutex();
    vib_init();
    const net_info_t *net = web_start();

    // Wi-Fi runs on core 0, so sampling gets core 1 to itself.
    xTaskCreatePinnedToCore(vib_task, "vib", 6144, NULL, 10, NULL, 1);
    xTaskCreatePinnedToCore(ui_task, "ui", 4096, (void *)net, 3, NULL, 0);
}
