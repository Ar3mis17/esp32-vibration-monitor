# ESP32 Edge Vibration Monitor

A small predictive maintenance node built from an ESP32, an MPU6050 and an OLED. It attaches to a machine such as a fan, pump or motor, learns what its normal vibration looks like, and raises an alarm when that changes. It also reports which frequency band changed, which is the first clue to the cause: imbalance, misalignment and bearing wear each show up at different frequencies.

All of the processing happens on the ESP32. There is no cloud service, no PC and no pre-trained model. The firmware is written in C on ESP-IDF 6.1 and FreeRTOS, and the FFT, the anomaly model and both device drivers are written from scratch.

