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

static float cos_t[VIB_N * 3 / 4], sin_t[VIB_N * 3 / 4], hann[VIB_N];
static uint16_t rev[VIB_N]; // bit-reversed index, the input order the FFT needs

void vib_init(void)
{
    for (int i = 0; i < VIB_N * 3 / 4; i++) {
        cos_t[i] = cosf(2 * PI * i / VIB_N);
        sin_t[i] = sinf(2 * PI * i / VIB_N);
    }
    for (int i = 0; i < VIB_N; i++) {
        hann[i] = 0.5f - 0.5f * cosf(2 * PI * i / VIB_N);
        rev[i] = rev[i / 2] / 2 + (i % 2) * (VIB_N / 2);
    }
}

// In-place FFT of n = 512 or 256 points, input in bit-reversed order.
// One radix-4 pass replaces two radix-2 passes with fewer multiplications and
// half the memory traffic.
static void fft(float *re, float *im, int n)
{
    int q = 1;
    if (n == VIB_N) { // 512 is not a power of 4, so start with one radix-2 pass
        for (int i = 0; i < n; i += 2) {
            float tr = re[i + 1], ti = im[i + 1];
            re[i + 1] = re[i] - tr;
            im[i + 1] = im[i] - ti;
            re[i] += tr;
            im[i] += ti;
        }
        q = 2;
    }
    for (; q < n; q *= 4) {
        int step = VIB_N / (4 * q);
        for (int k = 0; k < q; k++) {
            float c1 = cos_t[k * step], s1 = sin_t[k * step];
            float c2 = cos_t[2 * k * step], s2 = sin_t[2 * k * step];
            float c3 = cos_t[3 * k * step], s3 = sin_t[3 * k * step];
            for (int i = k; i < n; i += 4 * q) {
                float *r = re + i, *m = im + i;
                float br = r[q] * c2 + m[q] * s2, bi = m[q] * c2 - r[q] * s2;
                float cr = r[2 * q] * c1 + m[2 * q] * s1, ci = m[2 * q] * c1 - r[2 * q] * s1;
                float dr = r[3 * q] * c3 + m[3 * q] * s3, di = m[3 * q] * c3 - r[3 * q] * s3;
                float pr = r[0] + br, pi = m[0] + bi, qr = r[0] - br, qi = m[0] - bi;
                float sr = cr + dr, si = ci + di, tr = cr - dr, ti = ci - di;
                r[0] = pr + sr;
                m[0] = pi + si;
                r[q] = qr + ti;
                m[q] = qi - tr;
                r[2 * q] = pr - sr;
                m[2 * q] = pi - si;
                r[3 * q] = qr - ti;
                m[3 * q] = qi + tr;
            }
        }
    }
}

// One-sided power of all three axes. x and y share one complex transform:
// |X[k]|^2 + |Y[k]|^2 = (|Z[k]|^2 + |Z[N-k]|^2) / 2, so no unpacking is needed.
// z went through a half-length transform as z[even] + j*z[odd] and is rebuilt here.
static void power_spectrum(const float *re, const float *im, const float *zr, const float *zi, float *spec)
{
    const float scale = 1.0f / (0.375f * VIB_N * VIB_N); // Hann: sum(w^2) = 3N/8
    spec[0] = 0;
    for (int k = 1; k < VIB_BIN_HI; k++) {
        int m = VIB_N - k, h = VIB_N / 2 - k;
        float ar = zr[k] + zr[h], ai = zi[k] - zi[h];
        float br = zi[k] + zi[h], bi = zr[h] - zr[k];
        float xr = ar + br * cos_t[k] + bi * sin_t[k];
        float xi = ai + bi * cos_t[k] - br * sin_t[k];
        spec[k] = scale * (re[k] * re[k] + im[k] * im[k] + re[m] * re[m] + im[m] * im[m] +
                           0.5f * (xr * xr + xi * xi));
    }
}

void vib_analyze(const vib_sample_t win[VIB_N], float fs, vib_result_t *out)
{
    static float re[VIB_N], im[VIB_N], zs[VIB_N];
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
        int j = rev[i];
        re[j] = x * hann[i];
        im[j] = y * hann[i];
        zs[j] = z * hann[i]; // even samples land in the first half, odd ones in the second
    }
    m2 = m2 / VIB_N + tiny;
    m4 = m4 / VIB_N + tiny * tiny;
    out->rms_g = sqrtf(m2);
    out->kurtosis = m4 / (m2 * m2);
    out->crest = sqrtf(peak2 / m2);

    fft(re, im, VIB_N);
    fft(zs, zs + VIB_N / 2, VIB_N / 2);
    power_spectrum(re, im, zs, zs + VIB_N / 2, out->spec);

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
