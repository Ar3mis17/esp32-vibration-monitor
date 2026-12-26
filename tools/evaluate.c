// Measures how well the firmware's own model (main/vib.c) works on recorded sessions.
//   gcc -O2 -Imain tools/evaluate.c main/vib.c -lm -o evaluate
//   ./evaluate data/*/*.wav
// The folder is the condition: "normal" is healthy, anything else is a fault.
//
// Every normal session takes a turn as the training data, and the trained model is
// tested only on the other sessions. Windows from one session overlap and come from one
// run of the machine, so testing on them would look better than the device really is.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vib.h"

#define MAX_SESSIONS   128
#define MAX_CONDITIONS 16
#define TRAIN_WINDOWS  (VIB_SETTLE_WINDOWS + VIB_FIT_WINDOWS + VIB_CAL_WINDOWS)

typedef struct {
    int condition, windows;
    float (*feat)[VIB_FEATS];
    float *level; // ln(RMS), all that the comparison detector sees
} session_t;

// The firmware's model, and a plain vibration level alarm to compare it with. The
// level alarm gets the same training windows, false alarm target and debounce.
typedef struct {
    vib_model_t model;
    float mean, sd, limit;
} detector_t;

typedef struct {
    int runs, detected, windows, over, alarms;
    int first[MAX_SESSIONS * MAX_SESSIONS]; // window of the first alarm in each detected run
    double auc;
} tally_t;

static session_t session[MAX_SESSIONS];
static char condition[MAX_CONDITIONS][32] = {"normal"};
static int sessions, conditions = 1;

static void die(const char *path, const char *why)
{
    fprintf(stderr, "%s: %s\n", path, why);
    exit(1);
}

static void *grow(void *p, size_t size)
{
    p = realloc(p, size);
    if (!p)
        die("evaluate", "out of memory");
    return p;
}

static int condition_of(const char *path)
{
    const char *end = path + strlen(path), *start;
    while (end > path && end[-1] != '/' && end[-1] != '\\')
        end--;
    if (end > path)
        end--;
    for (start = end; start > path && start[-1] != '/' && start[-1] != '\\';)
        start--;
    size_t len = end - start;
    if (len == 0 || len >= sizeof(condition[0]))
        die(path, "expected a path like data/normal/01.wav");
    for (int c = 0; c < conditions; c++)
        if (strlen(condition[c]) == len && !memcmp(condition[c], start, len))
            return c;
    if (conditions == MAX_CONDITIONS)
        die(path, "too many conditions");
    memcpy(condition[conditions], start, len);
    return conditions++;
}

static void load(const char *path)
{
    static vib_sample_t win[VIB_N];
    vib_result_t r;
    uint8_t h[44] = {0};
    int16_t v[3];
    int fill = 0;
    if (sessions == MAX_SESSIONS)
        die(path, "too many sessions");
    session_t *s = &session[sessions++];
    s->condition = condition_of(path);

    FILE *f = fopen(path, "rb");
    if (!f)
        die(path, "cannot open");
    uint32_t rate = 0;
    if (fread(h, 1, 44, f) == 44)
        memcpy(&rate, h + 24, 4);
    if (memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVEfmt ", 8) || memcmp(h + 36, "data", 4) || h[22] != 3 ||
        h[34] != 16 || rate != (uint32_t)VIB_FS)
        die(path, "not a 3 channel, 16 bit, 1000 Hz WAV from tools/record.py");
    while (fread(v, 2, 3, f) == 3) {
        win[fill++] = (vib_sample_t){v[0] / 4096.0f, v[1] / 4096.0f, v[2] / 4096.0f};
        if (fill < VIB_N)
            continue;
        vib_analyze(win, VIB_FS, &r);
        memmove(win, win + VIB_HOP, (VIB_N - VIB_HOP) * sizeof(win[0]));
        fill = VIB_N - VIB_HOP;
        if (s->windows % 256 == 0) {
            s->feat = grow(s->feat, (s->windows + 256) * sizeof(s->feat[0]));
            s->level = grow(s->level, (s->windows + 256) * sizeof(s->level[0]));
        }
        memcpy(s->feat[s->windows], r.feat, sizeof(r.feat));
        s->level[s->windows++] = logf(r.rms_g);
    }
    fclose(f);
    if (s->windows < (s->condition ? 1 : TRAIN_WINDOWS))
        die(path, "too short: normal sessions need at least 44 s");
}

static bool train(const session_t *s, detector_t *d)
{
    static vib_trainer_t t;
    vib_train_t st = VIB_TRAINING;
    vib_train_start(&t);
    for (int w = 0; w < TRAIN_WINDOWS; w++)
        st = vib_train_add(&t, s->feat[w]);
    d->model = t.model;

    const float *v = s->level + VIB_SETTLE_WINDOWS;
    double mean = 0, var = 0;
    for (int i = 0; i < VIB_FIT_WINDOWS; i++)
        mean += v[i] / VIB_FIT_WINDOWS;
    for (int i = 0; i < VIB_FIT_WINDOWS; i++)
        var += (v[i] - mean) * (v[i] - mean) / (VIB_FIT_WINDOWS - 1);
    d->mean = (float)mean;
    d->sd = fmaxf(sqrtf((float)var), 0.025f); // the model's 5 % power floor, as amplitude
    float worst = 0;
    for (int i = VIB_FIT_WINDOWS; i < VIB_FIT_WINDOWS + VIB_CAL_WINDOWS; i++) {
        float z = (v[i] - d->mean) / d->sd;
        worst = fmaxf(worst, z * z);
    }
    d->limit = fmaxf(11.5f, 1.3f * worst); // 99.9 % prediction limit for one feature
    return st == VIB_TRAINED;
}

static float score(const detector_t *d, bool level_only, const session_t *s, int w)
{
    int cause;
    float sigma;
    if (!level_only)
        return vib_score(&d->model, s->feat[w], &cause, &sigma);
    float z = (s->level[w] - d->mean) / d->sd;
    return z * z / d->limit;
}

// Chance that a random fault window scores above a random normal one. 0.5 is guessing.
static double auc(const float *fault, int nf, const float *normal, int nn)
{
    double wins = 0;
    for (int i = 0; i < nf; i++)
        for (int j = 0; j < nn; j++)
            wins += fault[i] > normal[j] ? 1 : fault[i] == normal[j] ? 0.5 : 0;
    return wins / ((double)nf * nn);
}

static int compare_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

// Exact Poisson limit: with this expected count, seeing so few events has a 5 % chance.
static double poisson_upper(int events)
{
    double lo = 0, hi = 10 + 3.0 * events;
    for (int i = 0; i < 60; i++) {
        double mid = (lo + hi) / 2, sum = 0;
        for (int k = 0; k <= events; k++)
            sum += exp(k * log(mid) - mid - lgamma(k + 1.0)); // logs, because exp(-mid) alone can underflow
        if (sum > 0.05)
            lo = mid;
        else
            hi = mid;
    }
    return hi;
}

static void evaluate(bool level_only, float *normal, float *fault)
{
    static tally_t tally[MAX_CONDITIONS];
    int folds = 0, rejected = 0;
    memset(tally, 0, sizeof(tally));
    for (int t = 0; t < sessions; t++) {
        detector_t d;
        if (session[t].condition != 0)
            continue;
        if (!train(&session[t], &d)) {
            rejected++;
            continue;
        }
        folds++;
        int nn = 0;
        for (int c = 0; c < conditions; c++) { // condition 0 is normal, so its scores are ready for auc()
            tally_t *y = &tally[c];
            float *out = c ? fault : normal;
            int n = 0;
            for (int s = 0; s < sessions; s++) {
                if (session[s].condition != c || s == t)
                    continue;
                vib_alarm_t a = {0};
                int first = -1;
                for (int w = 0; w < session[s].windows; w++) {
                    float x = out[n++] = score(&d, level_only, &session[s], w);
                    bool was = a.on;
                    y->over += x > 1;
                    if (vib_alarm_update(&a, x) && !was) {
                        y->alarms++;
                        if (first < 0)
                            first = w;
                    }
                }
                y->windows += session[s].windows;
                y->runs++;
                if (first >= 0)
                    y->first[y->detected++] = first;
            }
            if (c)
                y->auc += auc(fault, n, normal, nn);
            else
                nn = n;
        }
    }
    printf("\n%s\n\n", level_only ? "Comparison: overall vibration level only" : "Firmware model");
    if (rejected)
        printf("%d training sessions were rejected as unstable.\n\n", rejected);
    if (!folds)
        return;
    puts("| Condition | Test runs | Alarm raised | Windows over limit | Median time to alarm | AUC |");
    puts("|---|---|---|---|---|---|");
    for (int c = 0; c < conditions; c++) {
        tally_t *y = &tally[c];
        printf("| %s | %d | %d (%.0f %%) | %.2f %% | ", condition[c], y->runs, y->detected,
               100.0 * y->detected / y->runs, 100.0 * y->over / y->windows);
        qsort(y->first, y->detected, sizeof(y->first[0]), compare_int);
        if (c && y->detected)
            printf("%.1f s | ", (VIB_N + y->first[y->detected / 2] * VIB_HOP) / VIB_FS);
        else
            printf("- | ");
        if (c)
            printf("%.3f |\n", y->auc / folds);
        else
            puts("- |");
    }

    // Each normal session was tested once per other training session. Those repeats are
    // not new evidence, so the confidence limit counts every recording only once.
    double unique = 0;
    for (int s = 0; s < sessions; s++)
        if (session[s].condition == 0)
            unique += session[s].windows;
    double hours = unique * VIB_HOP / VIB_FS / 3600;
    int events = (int)ceil(tally[0].alarms * unique / tally[0].windows);
    printf("\nFalse alarms: %d in %.2f h of test runs. With each recording counted once that is %.2f h, "
           "so the rate is below %.1f per hour with 95 %% confidence.\n",
           tally[0].alarms, tally[0].windows * VIB_HOP / VIB_FS / 3600, hours, poisson_upper(events) / hours);
}

int main(int argc, char **argv)
{
    vib_init();
    size_t windows = 1;
    int normals = 0;
    for (int i = 1; i < argc; i++) {
        load(argv[i]);
        windows += session[sessions - 1].windows;
        normals += session[sessions - 1].condition == 0;
    }
    if (normals < 2)
        die("evaluate", "needs at least two normal sessions, one to train on and one to test on");
    printf("%d normal and %d fault sessions, %.1f minutes in total.\n", normals, sessions - normals,
           windows * VIB_HOP / VIB_FS / 60);
    float *normal = grow(NULL, windows * sizeof(float)), *fault = grow(NULL, windows * sizeof(float));
    evaluate(false, normal, fault);
    evaluate(true, normal, fault);
    free(normal);
    free(fault);
    return 0;
}
