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

#define VIB_FIT_WINDOWS 120 // estimate mean and covariance
#define VIB_CAL_WINDOWS 40  // held out: check the threshold on unseen windows
#define VIB_SETTLE_WINDOWS 8 // ignore the shake from pressing the button
#define VIB_MODEL_VERSION 1 // bump when features or layout change

typedef struct {
    uint32_t version;
    float mean[VIB_FEATS], sd[VIB_FEATS];
    float chol[VIB_FEATS][VIB_FEATS]; // Cholesky factor of the feature correlation
    float threshold;                  // limit on squared Mahalanobis distance
} vib_model_t;

typedef struct {
    int n;
    float mean[VIB_FEATS], cov[VIB_FEATS][VIB_FEATS];
    float worst;
    vib_model_t model;
} vib_trainer_t;

typedef enum { VIB_TRAINING, VIB_TRAINED, VIB_UNSTABLE } vib_train_t;

typedef struct {
    int streak;
    bool on;
} vib_alarm_t;

extern const char *const vib_feat_name[VIB_FEATS];

void vib_init(void);
void vib_analyze(const vib_sample_t win[VIB_N], float fs, vib_result_t *out);

void vib_train_start(vib_trainer_t *t);
vib_train_t vib_train_add(vib_trainer_t *t, const float feat[VIB_FEATS]);
int vib_train_percent(const vib_trainer_t *t);

// Returns squared distance / threshold, so above 1 is anomalous.
// *cause is the feature furthest from its baseline, *sigma its signed z-score.
float vib_score(const vib_model_t *m, const float feat[VIB_FEATS], int *cause, float *sigma);

// Debounce: three windows in a row must disagree with the current state to flip it.
bool vib_alarm_update(vib_alarm_t *a, float score);
