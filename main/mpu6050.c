#include "mpu6050.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TIMEOUT_MS 100

enum {
    SMPLRT_DIV = 0x19, CONFIG = 0x1A, ACCEL_CONFIG = 0x1C, ACCEL_CONFIG2 = 0x1D, FIFO_EN = 0x23,
    INT_ENABLE = 0x38, INT_STATUS = 0x3A, USER_CTRL = 0x6A, PWR_MGMT_1 = 0x6B, FIFO_COUNT = 0x72,
    FIFO_DATA = 0x74, WHO_AM_I = 0x75,
};

static const char *TAG = "mpu6050";
static i2c_master_dev_handle_t dev;

static esp_err_t wr(uint8_t reg, uint8_t val)
{
    uint8_t b[] = {reg, val};
    return i2c_master_transmit(dev, b, sizeof(b), TIMEOUT_MS);
}

static esp_err_t rd(uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, buf, len, TIMEOUT_MS);
}

static esp_err_t fifo_restart(void)
{
    ESP_RETURN_ON_ERROR(wr(FIFO_EN, 0), TAG, "fifo");
    ESP_RETURN_ON_ERROR(wr(USER_CTRL, 0x04), TAG, "fifo"); // reset
    ESP_RETURN_ON_ERROR(wr(USER_CTRL, 0x40), TAG, "fifo"); // enable
    return wr(FIFO_EN, 0x08);                              // accelerometer only
}

esp_err_t mpu6050_init(i2c_master_bus_handle_t bus)
{
    if (!dev) {
        uint8_t addr = i2c_master_probe(bus, 0x68, TIMEOUT_MS) == ESP_OK ? 0x68 : 0x69; // AD0 low or high
        esp_err_t err = i2c_master_probe(bus, addr, TIMEOUT_MS);
        if (err != ESP_OK)
            return err;
        i2c_device_config_t cfg = {.device_address = addr, .scl_speed_hz = 400000};
        ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &dev), TAG, "add device");
    }
    uint8_t id;
    ESP_RETURN_ON_ERROR(wr(PWR_MGMT_1, 0x80), TAG, "reset");
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_RETURN_ON_ERROR(rd(WHO_AM_I, &id, 1), TAG, "who am i");
    ESP_RETURN_ON_ERROR(wr(PWR_MGMT_1, 0x01), TAG, "clock");    // gyro PLL, steadier than the RC oscillator
    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_RETURN_ON_ERROR(wr(CONFIG, 0x01), TAG, "dlpf");         // 184 Hz low-pass against aliasing
    ESP_RETURN_ON_ERROR(wr(SMPLRT_DIV, 0), TAG, "rate");        // 1 kHz
    ESP_RETURN_ON_ERROR(wr(ACCEL_CONFIG, 0x10), TAG, "range");  // +-8 g
    if (id != 0x68) // MPU-6500 family, often sold as MPU6050, filters the accelerometer separately
        ESP_RETURN_ON_ERROR(wr(ACCEL_CONFIG2, 0x01), TAG, "dlpf2");
    ESP_RETURN_ON_ERROR(wr(INT_ENABLE, 0x10), TAG, "int");      // latch the overflow flag
    ESP_RETURN_ON_ERROR(fifo_restart(), TAG, "fifo");
    ESP_LOGI(TAG, "ready, WHO_AM_I=0x%02x", id);
    return ESP_OK;
}

int mpu6050_read(vib_sample_t *out, int max)
{
    static uint8_t buf[MPU_BURST * 6];
    uint8_t st, c[2];
    if (rd(INT_STATUS, &st, 1) != ESP_OK || rd(FIFO_COUNT, c, 2) != ESP_OK)
        return MPU_ERROR;
    if (st & 0x10) // samples are no longer aligned to 6 bytes, so start over
        return fifo_restart() == ESP_OK ? MPU_OVERFLOW : MPU_ERROR;

    int n = (c[0] << 8 | c[1]) / 6;
    if (n > max)
        n = max;
    if (n > MPU_BURST)
        n = MPU_BURST;
    if (n == 0)
        return 0;
    if (rd(FIFO_DATA, buf, n * 6) != ESP_OK)
        return MPU_ERROR;
    for (int i = 0; i < n; i++) {
        const uint8_t *b = &buf[i * 6];
        out[i].x = (int16_t)(b[0] << 8 | b[1]) / 4096.0f;
        out[i].y = (int16_t)(b[2] << 8 | b[3]) / 4096.0f;
        out[i].z = (int16_t)(b[4] << 8 | b[5]) / 4096.0f;
    }
    return n;
}
