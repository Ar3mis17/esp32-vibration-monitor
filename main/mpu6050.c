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

