#include "ssd1306.h"

#include <string.h>

#include "esp_check.h"
#include "screen.h"

#define TIMEOUT_MS 100

static const char *TAG = "ssd1306";
static i2c_master_dev_handle_t dev;

esp_err_t ssd1306_init(i2c_master_bus_handle_t bus)
{
    static const uint8_t setup[] = {
        0x00,       // command stream follows
        0xAE,       // display off
        0xD5, 0x80, // clock
        0xA8, 0x3F, // 64 rows
        0xD3, 0x00, 0x40, // no vertical offset
        0x8D, 0x14, // charge pump on, needed at 3.3 V
        0x20, 0x02, // page addressing
        0xA1, 0xC8, // origin top left with the header pins at the top
        0xDA, 0x12, // COM pins for 128x64
        0x81, 0x7F, // contrast
        0xD9, 0xF1, 0xDB, 0x40, // precharge, VCOMH
        0xA4, 0xA6, // show RAM, not inverted
        0xAF,       // display on
    };
    if (!dev) {
        uint8_t addr = i2c_master_probe(bus, 0x3C, TIMEOUT_MS) == ESP_OK ? 0x3C : 0x3D;
        esp_err_t err = i2c_master_probe(bus, addr, TIMEOUT_MS);
        if (err != ESP_OK)
            return err;
        i2c_device_config_t cfg = {.device_address = addr, .scl_speed_hz = 400000};
        ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &dev), TAG, "add device");
    }
    return i2c_master_transmit(dev, setup, sizeof(setup), TIMEOUT_MS);
}

