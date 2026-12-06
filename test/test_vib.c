// Host tests for the DSP, the anomaly model and the OLED layout.
//   gcc -O2 -Imain test/test_vib.c main/vib.c main/screen.c -lm -o t && ./t
// Optional argument: directory to write OLED frames to, as PBM images.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "screen.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#define PI 3.14159265358979

static double uniform(void) // xorshift, so results are identical on every machine
{
    static uint64_t s = 88172645463325252ull;
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return (double)(s >> 11) / 9007199254740992.0;
}

static double gauss(void)
{
    return sqrt(-2 * log(uniform() + 1e-300)) * cos(2 * PI * uniform());
}

