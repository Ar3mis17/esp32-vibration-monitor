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

typedef struct {
    float spec[VIB_BIN_HI];  // mean-square acceleration per bin, g^2, summed over axes
    float feat[VIB_FEATS];
    float rms_g;
    float vel_mm_s;          // velocity RMS, 10 to 199 Hz
    float peak_hz;
    float kurtosis;          // E|a|^4 / (E|a|^2)^2
    float crest;
} vib_result_t;

extern const char *const vib_feat_name[VIB_FEATS];

void vib_init(void);
void vib_analyze(const vib_sample_t win[VIB_N], float fs, vib_result_t *out);

