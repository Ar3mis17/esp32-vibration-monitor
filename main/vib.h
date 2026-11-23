// Vibration analysis and on-device anomaly model.
// Plain C with no ESP-IDF dependency, so test/test_vib.c runs it on a PC.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define VIB_N       512     // FFT length, 512 ms at 1 kHz
#define VIB_HOP     256     // 50 % overlap: one result every 256 ms
#define VIB_FS      1000.0f // nominal sample rate, Hz
#define VIB_BIN_LO  3       // first analysed bin (5.9 Hz)
#define VIB_BIN_HI  103     // one past the last analysed bin (199 Hz)
#define VIB_FEATS   8

typedef struct {
    float x, y, z; // g
} vib_sample_t;

