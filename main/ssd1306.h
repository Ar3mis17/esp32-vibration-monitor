#pragma once
#include "driver/i2c_master.h"

esp_err_t ssd1306_init(i2c_master_bus_handle_t bus);
esp_err_t ssd1306_flush(void); // sends screen_fb
