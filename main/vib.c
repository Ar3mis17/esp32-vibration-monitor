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

