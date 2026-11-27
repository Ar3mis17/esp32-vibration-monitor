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

