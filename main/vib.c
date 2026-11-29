#include "vib.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265f
#define G_MM_S2 9806.65f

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

