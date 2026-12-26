#include "record.h"

#include <string.h>

#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "mpu6050.h"

static uint32_t next_index; // running sample number: a jump tells the PC that samples are missing
static int64_t send_until;

void record_init(void)
{
    // The driver sends from a buffer in the background, so sampling never waits for the PC.
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 256, 2048, 0, NULL, 0));
    uart_vfs_dev_use_driver(UART_NUM_0); // log text shares the port, so it goes through the driver too
}

void record_gap(void)
{
    next_index++;
}

// Block: A5 5A, count, 0, index (u32), count * int16 x, y, z, CRC32 of all before it. Little endian.
void record_push(const vib_sample_t *v, int n)
{
    uint8_t c;
    while (uart_read_bytes(UART_NUM_0, &c, 1, 0) == 1)
        if (c == 'r') // repeated by the PC, so streaming ends by itself if the PC goes away
            send_until = esp_timer_get_time() + 2000000;

    if (n > 0 && esp_timer_get_time() < send_until) {
        uint8_t b[8 + MPU_BURST * 6 + 4] = {0xA5, 0x5A, n};
        memcpy(b + 4, &next_index, 4);
        for (int i = 0; i < n; i++) {
            // Undoes the scaling in mpu6050_read() exactly: 4096 is a power of two.
            const int16_t raw[3] = {v[i].x * 4096, v[i].y * 4096, v[i].z * 4096};
            memcpy(b + 8 + i * 6, raw, 6);
        }
        size_t len = 8 + n * 6;
        uint32_t crc = esp_rom_crc32_le(0, b, len);
        memcpy(b + len, &crc, 4);
        uart_write_bytes(UART_NUM_0, b, len + 4);
    }
    next_index += n;
}
