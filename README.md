# ESP32 Edge Vibration Monitor

A small predictive maintenance node built from an ESP32, an MPU6050 and an OLED. It attaches to a machine such as a fan, pump or motor, learns what its normal vibration looks like, and raises an alarm when that changes. It also reports which frequency band changed, which is the first clue to the cause: imbalance, misalignment and bearing wear each show up at different frequencies.

All of the processing happens on the ESP32. There is no cloud service, no PC and no pre-trained model. The firmware is written in C on ESP-IDF 6.1 and FreeRTOS, and the FFT, the anomaly model and both device drivers are written from scratch.

## Parts

| Part | Notes |
|---|---|
| ESP32 DevKit V1 (30 pin) | Any ESP32-WROOM-32 board works |
| MPU6050 module (GY-521) | MPU6500 clones sold as MPU6050 are detected and supported |
| OLED 128x64, 0.96 inch, I2C, SSD1306 | The 4 pin version: GND, VCC, SCL, SDA |
| Breadboard, 8 jumper wires, USB data cable | A charge-only USB cable will not work |

## Wiring

Disconnect USB before wiring. Both modules share the same two I2C lines.

| ESP32 pin | MPU6050 pin | OLED pin | Purpose |
|---|---|---|---|
| **3V3** | VCC | VCC | 3.3 V supply |
| **GND** | GND | GND | Common ground |
| **D21** (GPIO21) | SDA | SDA | I2C data |
| **D22** (GPIO22) | SCL | SCL | I2C clock |
| not connected | XDA, XCL, AD0, INT | | Not used |

