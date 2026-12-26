#include "vib.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265f
#define G_MM_S2 9806.65f

// Edges in FFT bins (1.95 Hz each). Chosen so 25, 50, 100 and 150 Hz fall
// inside a band; a tone sitting on an edge would flicker between two bands.
static const int band_edge[] = {VIB_BIN_LO, 10, 20, 36, 60, 80, VIB_BIN_HI};
#define BANDS 6
#define F_CENTROID 6
#define F_IMPULSE 7

const char *const vib_feat_name[VIB_FEATS] = {
    "6-20Hz", "20-39Hz", "39-70Hz", "70-117Hz", "117-156Hz", "156-199Hz", "freq shift", "impulse",
};

// Changes smaller than this are normal machine drift, however steady the baseline was.
static const float sd_floor[VIB_FEATS] = {.05f, .05f, .05f, .05f, .05f, .05f, .25f, .05f};

// 99.9 % prediction limit of Hotelling's T^2 for 8 features and 120 training windows:
// p(n+1)(n-1) / (n(n-p)) * F(0.999; p, n-p)
#define T2_LIMIT 30.6f

static float cos_t[VIB_N / 2], sin_t[VIB_N / 2], hann[VIB_N];

void vib_init(void)
{
    for (int i = 0; i < VIB_N / 2; i++) {
        cos_t[i] = cosf(2 * PI * i / VIB_N);
        sin_t[i] = sinf(2 * PI * i / VIB_N);
    }
    for (int i = 0; i < VIB_N; i++)
        hann[i] = 0.5f - 0.5f * cosf(2 * PI * i / VIB_N);
}

// In-place radix-2 decimation-in-time FFT.
static void fft(float *re, float *im)
{
    for (int i = 1, j = 0; i < VIB_N; i++) {
        int bit = VIB_N >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= VIB_N; len <<= 1) {
        int half = len / 2, step = VIB_N / len;
        for (int i = 0; i < VIB_N; i += len) {
            for (int k = 0; k < half; k++) {
                int a = i + k, b = a + half;
                float wr = cos_t[k * step], wi = -sin_t[k * step];
                float tr = re[b] * wr - im[b] * wi;
                float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }
}

// Adds the one-sided power of both real signals packed in re + j*im.
// |X[k]|^2 + |Y[k]|^2 = (|Z[k]|^2 + |Z[N-k]|^2) / 2, so no unpacking is needed.
static void add_power(float *re, float *im, float *spec)
{
    const float scale = 1.0f / (0.375f * VIB_N * VIB_N); // Hann: sum(w^2) = 3N/8
    fft(re, im);
    for (int k = 1; k < VIB_BIN_HI; k++) {
        int m = VIB_N - k;
        spec[k] += scale * (re[k] * re[k] + im[k] * im[k] + re[m] * re[m] + im[m] * im[m]);
    }
}

void vib_analyze(const vib_sample_t win[VIB_N], float fs, vib_result_t *out)
{
    static float re[VIB_N], im[VIB_N], zr[VIB_N], zi[VIB_N];
    const float tiny = 1e-12f; // keeps log and division finite if the sensor freezes

    float mx = 0, my = 0, mz = 0;
    for (int i = 0; i < VIB_N; i++) {
        mx += win[i].x;
        my += win[i].y;
        mz += win[i].z;
    }
    mx /= VIB_N;
    my /= VIB_N;
    mz /= VIB_N;

    // Subtracting the mean removes gravity, whatever way up the sensor is mounted.
    float m2 = 0, m4 = 0, peak2 = 0;
    for (int i = 0; i < VIB_N; i++) {
        float x = win[i].x - mx, y = win[i].y - my, z = win[i].z - mz;
        float a2 = x * x + y * y + z * z;
        m2 += a2;
        m4 += a2 * a2;
        if (a2 > peak2)
            peak2 = a2;
        re[i] = x * hann[i];
        im[i] = y * hann[i];
        zr[i] = z * hann[i];
        zi[i] = 0;
    }
    m2 = m2 / VIB_N + tiny;
    m4 = m4 / VIB_N + tiny * tiny;
    out->rms_g = sqrtf(m2);
    out->kurtosis = m4 / (m2 * m2);
    out->crest = sqrtf(peak2 / m2);

    memset(out->spec, 0, sizeof(out->spec));
    add_power(re, im, out->spec);
    add_power(zr, zi, out->spec);

    const float *p = out->spec;
    const float df = fs / VIB_N;
    float total = tiny, moment = 0, vel2 = 0;
    int top = VIB_BIN_LO;
    for (int b = 0; b < BANDS; b++) {
        float e = tiny;
        for (int k = band_edge[b]; k < band_edge[b + 1]; k++) {
            float f = k * df;
            e += p[k];
            moment += k * p[k];
            if (f >= 10)
                vel2 += p[k] / (4 * PI * PI * f * f);
            if (p[k] > p[top])
                top = k;
        }
        total += e;
        out->feat[b] = logf(e);
    }
    out->feat[F_CENTROID] = moment / total; // in bins, so refining fs does not shift it
    out->feat[F_IMPULSE] = logf(out->kurtosis);
    out->vel_mm_s = sqrtf(vel2) * G_MM_S2;

    // Parabola through the log peak gives sub-bin frequency resolution.
    float shift = 0;
    if (top + 1 < VIB_BIN_HI) {
        float a = logf(p[top - 1] + tiny), b = logf(p[top] + tiny), c = logf(p[top + 1] + tiny);
        float curve = a - 2 * b + c;
        if (curve < -1e-6f)
            shift = 0.5f * (a - c) / curve;
        if (shift < -1 || shift > 1)
            shift = 0;
    }
    out->peak_hz = (top + shift) * df;
}

void vib_train_start(vib_trainer_t *t)
{
    memset(t, 0, sizeof(*t));
    t->n = -VIB_SETTLE_WINDOWS;
}

int vib_train_percent(const vib_trainer_t *t)
{
    return t->n <= 0 ? 0 : 100 * t->n / (VIB_FIT_WINDOWS + VIB_CAL_WINDOWS);
}

static void fit(vib_trainer_t *t)
{
    vib_model_t *m = &t->model;
    m->version = VIB_MODEL_VERSION;
    m->threshold = T2_LIMIT;
    for (int i = 0; i < VIB_FEATS; i++) {
        m->mean[i] = t->mean[i];
        m->sd[i] = fmaxf(sqrtf(t->cov[i][i] / (t->n - 1)), sd_floor[i]);
    }
    // Cholesky of the correlation matrix. The ridge keeps it positive definite
    // when features move together.
    for (int i = 0; i < VIB_FEATS; i++) {
        for (int j = 0; j <= i; j++) {
            float s = t->cov[i][j] / (t->n - 1) / (m->sd[i] * m->sd[j]);
            if (i == j)
                s = 1.01f; // unit variance plus ridge, also where sd_floor applied
            for (int k = 0; k < j; k++)
                s -= m->chol[i][k] * m->chol[j][k];
            m->chol[i][j] = i == j ? sqrtf(fmaxf(s, 1e-4f)) : s / m->chol[j][j];
        }
    }
}

vib_train_t vib_train_add(vib_trainer_t *t, const float feat[VIB_FEATS])
{
    if (++t->n <= 0)
        return VIB_TRAINING;

    if (t->n <= VIB_FIT_WINDOWS) { // Welford's running mean and covariance
        float d[VIB_FEATS];
        for (int i = 0; i < VIB_FEATS; i++) {
            d[i] = feat[i] - t->mean[i];
            t->mean[i] += d[i] / t->n;
        }
        for (int i = 0; i < VIB_FEATS; i++)
            for (int j = 0; j <= i; j++)
                t->cov[i][j] += d[i] * (feat[j] - t->mean[j]);
        if (t->n == VIB_FIT_WINDOWS)
            fit(t);
        return VIB_TRAINING;
    }

    int cause;
    float sigma;
    t->worst = fmaxf(t->worst, vib_score(&t->model, feat, &cause, &sigma) * T2_LIMIT);
    if (t->n < VIB_FIT_WINDOWS + VIB_CAL_WINDOWS)
        return VIB_TRAINING;

    // The held-out windows came from the same machine. If they look foreign, the
    // machine was changing during training and the baseline is not worth keeping.
    if (t->worst > 3 * T2_LIMIT)
        return VIB_UNSTABLE;
    t->model.threshold = fmaxf(T2_LIMIT, 1.3f * t->worst);
    return VIB_TRAINED;
}

float vib_score(const vib_model_t *m, const float feat[VIB_FEATS], int *cause, float *sigma)
{
    float y[VIB_FEATS], d2 = 0;
    *cause = 0;
    *sigma = 0;
    for (int i = 0; i < VIB_FEATS; i++) {
        float z = (feat[i] - m->mean[i]) / m->sd[i];
        if (fabsf(z) > fabsf(*sigma)) {
            *cause = i;
            *sigma = z;
        }
        for (int k = 0; k < i; k++) // forward substitution: y = L^-1 z
            z -= m->chol[i][k] * y[k];
        y[i] = z / m->chol[i][i];
        d2 += y[i] * y[i];
    }
    return d2 / m->threshold;
}

bool vib_alarm_update(vib_alarm_t *a, float score)
{
    if ((score > 1) == a->on) {
        a->streak = 0;
    } else if (++a->streak >= 3) {
        a->on = !a->on;
        a->streak = 0;
    }
    return a->on;
}
