# ESP32 Edge Vibration Monitor

[![ci](https://github.com/Ar3mis17/esp32-vibration-monitor/actions/workflows/ci.yml/badge.svg)](https://github.com/Ar3mis17/esp32-vibration-monitor/actions/workflows/ci.yml)

A small predictive maintenance node built from an ESP32, an MPU6050 and an OLED. It attaches to a machine such as a fan, pump or motor, learns what its normal vibration looks like, and raises an alarm when that changes. It also reports which frequency band changed, which is the first clue to the cause: imbalance, misalignment and bearing wear each show up at different frequencies.

All of the processing happens on the ESP32. There is no cloud service, no PC and no pre-trained model. The firmware is written in C on ESP-IDF 6.1 and FreeRTOS, and the FFT, the anomaly model and both device drivers are written from scratch.

![OLED pages: no baseline, learning, healthy and anomaly](docs/oled.png)

*OLED pages, rendered by the firmware's own drawing code from simulated vibration.*

## Parts

| Part | Notes |
|---|---|
| ESP32 DevKit V1 (30 pin) | Any ESP32-WROOM-32 board works |
| MPU6050 module (GY-521) | MPU6500 clones sold as MPU6050 are detected and supported |
| OLED 128x64, 0.96 inch, I2C, SSD1306 | The 4 pin version: GND, VCC, SCL, SDA |
| Breadboard, 8 jumper wires, USB data cable | A charge-only USB cable will not work |

## Wiring

Disconnect USB before wiring. Both modules share the same two I2C lines.

![Wiring diagram](docs/wiring.svg)

| ESP32 pin | MPU6050 pin | OLED pin | Purpose |
|---|---|---|---|
| **3V3** | VCC | VCC | 3.3 V supply |
| **GND** | GND | GND | Common ground |
| **D21** (GPIO21) | SDA | SDA | I2C data |
| **D22** (GPIO22) | SCL | SCL | I2C clock |
| not connected | XDA, XCL, AD0, INT | | Not used |

1. The DevKit has a single 3V3 pin, so run 3V3 and GND to the breadboard power rails and feed both modules from there.
2. Read the labels on the OLED before connecting it. Some modules have VCC and GND in the opposite order, and swapping them can destroy the display.
3. Use 3V3 and not VIN. VIN carries 5 V from USB, and the OLED module may then pull the I2C lines above what the ESP32 pins accept.
4. No extra resistors are needed. Both modules carry I2C pull-ups.
5. Keep the wires short, below about 20 cm, because the bus runs at 400 kHz.

The two modules can share the bus because their addresses differ: 0x68 for the MPU6050 and 0x3C for the OLED. The BOOT button and the blue LED used by this project are already on the board.

**Mounting.** The sensor must move with the machine. Fix it firmly to the housing, close to a bearing, with screws or thin double-sided tape. Foam tape and loose wires absorb the vibration you want to measure. Mount it only on the outside of the machine and never near rotating parts or exposed mains.

