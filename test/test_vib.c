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

// Synthetic rotating machine: shaft tone, second harmonic, sensor noise, and
// optional bearing impacts ringing at 140 Hz.
typedef struct {
    double hz, amp, harmonic, impact;
} machine_t;

static const machine_t healthy = {25, 0.050, 0.010, 0};
static vib_sample_t buf[VIB_N];
static double phase, since_impact;

static void next_window(const machine_t *m)
{
    memmove(buf, buf + VIB_HOP, (VIB_N - VIB_HOP) * sizeof(buf[0]));
    double amp = m->amp * (1 + 0.02 * gauss()); // load is never perfectly constant
    for (int i = VIB_N - VIB_HOP; i < VIB_N; i++) {
        phase += 2 * PI * m->hz / VIB_FS;
        since_impact += 1 / VIB_FS;
        if (since_impact > 1 / (3.6 * m->hz)) // a typical outer race defect rate
            since_impact = 0;
        double hit = m->impact * exp(-since_impact * 200) * sin(2 * PI * 140 * since_impact);
        double tone = amp * sin(phase) + m->harmonic * sin(2 * phase);
        buf[i].x = (float)(tone + hit + 0.006 * gauss());
        buf[i].y = (float)(amp * cos(phase) + 0.006 * gauss());
        buf[i].z = (float)(1 + 0.5 * hit + 0.006 * gauss());
    }
}

static vib_model_t learn(void)
{
    static vib_trainer_t t;
    vib_result_t r;
    vib_train_t st;
    vib_train_start(&t);
    do {
        next_window(&healthy);
        vib_analyze(buf, VIB_FS, &r);
        st = vib_train_add(&t, r.feat);
    } while (st == VIB_TRAINING);
    CHECK(st == VIB_TRAINED);
    CHECK(vib_train_percent(&t) == 100);
    return t.model;
}

static void test_tone(void)
{
    vib_result_t r;
    for (int i = 0; i < VIB_N; i++) { // off-bin tone on a gravity offset
        buf[i].x = (float)(0.1 * sin(2 * PI * 61.3 * i / VIB_FS));
        buf[i].y = 0;
        buf[i].z = 1;
    }
    vib_analyze(buf, VIB_FS, &r);
    double sum = 0;
    for (int k = 1; k < VIB_BIN_HI; k++)
        sum += r.spec[k];
    CHECK(fabs(r.peak_hz - 61.3) < 0.1);
    CHECK(fabs(r.rms_g - 0.1 / sqrt(2)) < 0.001);
    CHECK(fabs(sqrt(sum) - 0.1 / sqrt(2)) < 0.001);  // Parseval: spectrum holds the same power
    CHECK(fabs(r.vel_mm_s - 0.1 / sqrt(2) * 9806.65 / (2 * PI * 61.3)) < 0.03);
    CHECK(fabs(r.crest - sqrt(2)) < 0.02 && fabs(r.kurtosis - 1.5) < 0.02);
}

static void test_spectrum_matches_dft(void) // the fast transform against the plain definition
{
    vib_result_t r;
    double axis[3][VIB_N], mean[3] = {0};
    for (int i = 0; i < VIB_N; i++) {
        buf[i] = (vib_sample_t){(float)(0.02 * gauss()), (float)(0.03 * gauss()), (float)(1 + 0.05 * gauss())};
        const double v[3] = {buf[i].x, buf[i].y, buf[i].z};
        for (int a = 0; a < 3; a++) {
            axis[a][i] = v[a];
            mean[a] += v[a] / VIB_N;
        }
    }
    vib_analyze(buf, VIB_FS, &r);
    for (int k = 1; k < VIB_BIN_HI; k++) {
        double power = 0;
        for (int a = 0; a < 3; a++) {
            double re = 0, im = 0;
            for (int i = 0; i < VIB_N; i++) {
                double x = (axis[a][i] - mean[a]) * (0.5 - 0.5 * cos(2 * PI * i / VIB_N));
                re += x * cos(2 * PI * k * i / VIB_N);
                im -= x * sin(2 * PI * k * i / VIB_N);
            }
            power += 2 * (re * re + im * im) / (0.375 * VIB_N * VIB_N);
        }
        CHECK(fabs(r.spec[k] - power) < 1e-4 * power);
    }
}

static void test_orientation(void) // the same motion along another direction must look the same
{
    vib_result_t a, b;
    next_window(&healthy);
    next_window(&healthy);
    vib_analyze(buf, VIB_FS, &a);
    const float c = 0.6f, s = 0.8f;
    for (int i = 0; i < VIB_N; i++) {
        vib_sample_t v = buf[i];
        buf[i] = (vib_sample_t){c * v.x - s * v.z, v.y, s * v.x + c * v.z};
    }
    vib_analyze(buf, VIB_FS, &b);
    for (int i = 0; i < VIB_FEATS; i++)
        CHECK(fabsf(a.feat[i] - b.feat[i]) < 0.01f);
}

static void test_frozen_sensor(void)
{
    vib_result_t r;
    memset(buf, 0, sizeof(buf));
    vib_analyze(buf, VIB_FS, &r);
    for (int i = 0; i < VIB_FEATS; i++)
        CHECK(isfinite(r.feat[i]));
    CHECK(isfinite(r.peak_hz) && isfinite(r.crest));
}

static void test_unstable_baseline_rejected(void)
{
    static vib_trainer_t t;
    machine_t m = healthy;
    vib_result_t r;
    vib_train_t st;
    int n = 0;
    vib_train_start(&t);
    do {
        if (++n > VIB_SETTLE_WINDOWS + VIB_FIT_WINDOWS)
            m.amp = 0.2; // the machine changes load halfway
        next_window(&m);
        vib_analyze(buf, VIB_FS, &r);
        st = vib_train_add(&t, r.feat);
    } while (st == VIB_TRAINING);
    CHECK(st == VIB_UNSTABLE);
}

static void test_alarm_debounce(void)
{
    vib_alarm_t a = {0};
    CHECK(!vib_alarm_update(&a, 9) && !vib_alarm_update(&a, 9));
    CHECK(!vib_alarm_update(&a, 0)); // a single good window resets the count
    CHECK(!vib_alarm_update(&a, 9) && !vib_alarm_update(&a, 9) && vib_alarm_update(&a, 9));
    CHECK(vib_alarm_update(&a, 0) && vib_alarm_update(&a, 0) && !vib_alarm_update(&a, 0));
}

static void test_detection(void)
{
    vib_model_t model = learn();
    vib_result_t r;
    vib_alarm_t a = {0};
    int cause, over = 0, alarms = 0, hour = 14063; // windows in one hour
    float sigma;
    for (int i = 0; i < hour; i++) {
        next_window(&healthy);
        vib_analyze(buf, VIB_FS, &r);
        float s = vib_score(&model, r.feat, &cause, &sigma);
        over += s > 1;
        bool was = a.on;
        alarms += vib_alarm_update(&a, s) && !was;
    }
    printf("healthy, 1 h simulated: %d of %d windows over the limit, %d alarms\n", over, hour, alarms);
    CHECK(alarms == 0);

    static const struct {
        const char *name;
        machine_t m;
        int cause;
    } fault[] = {
        {"imbalance, 1x tone +50 %", {25, 0.075, 0.010, 0}, 1},
        {"misalignment, 2x tone x3", {25, 0.050, 0.030, 0}, 2},
        {"bearing impacts, 60 mg", {25, 0.050, 0.010, 0.060}, 6}, // energy moves up to 140 Hz
        {"speed drop 25 to 22 Hz", {22, 0.050, 0.010, 0}, -1},
        {"machine stopped", {25, 0, 0, 0}, 6},
    };
    for (unsigned f = 0; f < sizeof(fault) / sizeof(fault[0]); f++) {
        int n = 0;
        memset(&a, 0, sizeof(a));
        for (int i = 0; i < 4; i++)
            next_window(&healthy);
        float s;
        do {
            next_window(&fault[f].m);
            vib_analyze(buf, VIB_FS, &r);
            s = vib_score(&model, r.feat, &cause, &sigma);
            n++;
        } while (!vib_alarm_update(&a, s) && n < 100);
        printf("%-26s alarm after %.2f s, score %.1f, cause %s %+.0f sigma\n", fault[f].name,
               n * VIB_HOP / VIB_FS, s, vib_feat_name[cause], sigma);
        CHECK(a.on && n <= 6);
        CHECK(fault[f].cause < 0 || cause == fault[f].cause);
    }
}

static void save(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.pbm", dir, name);
    FILE *f = fopen(path, "w");
    CHECK(f);
    fprintf(f, "P1\n%d %d\n", SCREEN_W, SCREEN_H);
    for (int y = 0; y < SCREEN_H; y++, fputc('\n', f))
        for (int x = 0; x < SCREEN_W; x++)
            fprintf(f, "%d ", screen_fb[y / 8][x] >> (y % 8) & 1);
    fclose(f);
}

static void test_screen(const char *dir)
{
    static status_t s = {.fs = 1000, .dsp_us = 0, .progress = 42};
    static const char *name[] = {"no_sensor", "no_model", "learning", "unstable", "healthy", "alarm"};
    net_info_t net = {"VibMonitor-0000", "xxxxxxxxxx"};
    vib_model_t model = learn();
    machine_t bad = {25, 0.050, 0.010, 0.060};
    for (int i = 0; i < 6; i++) {
        s.state = (state_t)i;
        for (int j = 0; j < 3; j++)
            next_window(s.state == ST_ALARM ? &bad : &healthy);
        vib_analyze(buf, VIB_FS, &s.r);
        s.score = vib_score(&model, s.r.feat, &s.cause, &s.sigma);
        screen_draw_main(&s);
        if (dir)
            save(dir, name[i]);
    }
    screen_draw_info(&s, &net);
    if (dir)
        save(dir, "info");
}

int main(int argc, char **argv)
{
    vib_init();
    test_tone();
    test_orientation();
    test_frozen_sensor();
    test_alarm_debounce();
    test_unstable_baseline_rejected();
    test_detection();
    test_screen(argc > 1 ? argv[1] : NULL);
    test_spectrum_matches_dft();
    puts("all tests passed");
    return 0;
}
