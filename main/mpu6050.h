#pragma once
#include "driver/i2c_master.h"
#include "vib.h"

#define MPU_BURST    64   // most samples one call returns
#define MPU_ERROR    (-1) // no answer on the bus
#define MPU_OVERFLOW (-2) // FIFO filled up: samples were lost and it has been reset

esp_err_t mpu6050_init(i2c_master_bus_handle_t bus);
// Drains up to max samples from the FIFO. Returns the count or an error above.
int mpu6050_read(vib_sample_t *out, int max);
