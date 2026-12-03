// State shared between the acquisition task, the display and the web server.
#pragma once
#include "vib.h"

typedef enum { ST_NO_SENSOR, ST_NO_MODEL, ST_LEARNING, ST_UNSTABLE, ST_HEALTHY, ST_ALARM } state_t;

typedef struct {
    state_t state;
    vib_result_t r;
    float score;       // above 1 is anomalous
    int cause;         // index into vib_feat_name
    float sigma;
    int progress;      // learning, percent
    float fs;          // measured sample rate, Hz
    uint32_t windows;
    uint32_t overflows;
    uint32_t dsp_us;   // time to analyse one window
} status_t;

void app_get_status(status_t *out);
void app_request_learn(void);
