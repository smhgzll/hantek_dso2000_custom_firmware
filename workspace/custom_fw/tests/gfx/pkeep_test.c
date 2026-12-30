/* pkeep_test.c - pkeep.c against a make-believe FPGA: a line in Roll and in
 * Scan stays one line while the channel is moved, with all the samples that
 * were taken before, also inverted, with noise, and with a slow bus.
 * phoenix's variables lie at their real addresses, in memory of this test.
 * Runs on the PC: make test-gfx. */
#define PKEEP_TEST
#include <stdint.h>
static int zero_fn(int, int, int, int, int);
static int store_fn(void *, const uint8_t *, int, const uint8_t *, int);
static int reg16(int, uint16_t *);
#define ZERO_FN  zero_fn
#define STORE_FN store_fn
#define REG16_FN reg16
#include "../../src/dsomod/pkeep.c"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void phook_report(const char *h, const char *s, const char *t) { (void)h; (void)s; (void)t; }
void phook_report_at(const char *h, const char *s, const char *b, uint32_t at, const char *a) { (void)h; (void)s; (void)b; (void)at; (void)a; }
int pla_call_hook(uint32_t s, uint32_t p, void *t) { (void)s; (void)p; (void)t; return 0; }
int pdeep_on(void) { return 1; }
int proll_on(void) { return 0; }

#define FS 1250
#define MAXS 200000
static int64_t g_t;                             /* the clock, us */
static int g_noise, g_sine, g_slow;
static short g_hw;                              /* position in the FPGA now */
static uint8_t g_ring[MAXS];                    /* every sample there ever was */
static int g_n;                                 /* so many */
static uint8_t g_b[0x7e00] __attribute__((aligned(8)));

static int64_t us(void) { return g_t; }
static void run(int dt)                         /* the time goes on, the FPGA samples */
{
    g_t += dt;
    for (int want = (int)(g_t * FS / 1000000); g_n < want && g_n < MAXS; g_n++) {
        double v = g_hw + (g_sine ? 40 * sin(g_n * 2 * M_PI / 700) : 0) + (g_noise ? rand() % (2 * g_noise + 1) - g_noise : 0);
        g_ring[g_n] = (uint8_t)(128 + (int)lrint(v));
    }
}
static int reg16(int reg, uint16_t *v) { (void)reg; *v = (uint16_t)(g_n / 8 % (RING / 8)); return 0; }
static int zero_fn(int ch, int vdiv, int offset, int on, int coupling)
{
    (void)ch; (void)vdiv; (void)on; (void)coupling;
    int a = rand() % (g_slow + 1);
    run(a * 1000); g_hw = (short)offset; run((g_slow - a) * 1000 + 100);
    return 0;
}
static int store_fn(void *buf, const uint8_t *raw, int n, const uint8_t *info, int skip)
{
    int *next = (int *)((uint8_t *)buf + B_NEXT), *full = (int *)((uint8_t *)buf + B_FULL);
    int16_t *d = (int16_t *)((uint8_t *)buf + B_DATA);
    (void)info; (void)skip;
    for (int i = 0; i < n; i++) {
        int s = raw[i] - 128;
        d[(*next)++] = (int16_t)(U8(VERTI + VE_INVERT) ? -s : s);
        if (*next == DEPTH) { *next = 0; *full = 1; }
    }
    return 0;
}
/* what phoenix does to read from sample `from` up to `to` */
static void take(int from, int to)
{
    if (to <= from) return;
    *(int *)(uintptr_t)RD_FROM = from % RING; *(int *)(uintptr_t)RD_TO = to % RING; U8(RD_SPLIT) = 8; U8(RD_HOW) = 0;
    run(rand() % 3000);                         /* reading takes a while */
    store(g_b, g_ring + from, to - from, (const uint8_t *)"", 0);
}

static int bad;
static void one(const char *what, int scan, int invert, int noise, int sine, int slow, int gap_ms)
{
    int wrong = 0, most = 0, rounds = 40;
    for (int k = 0; k < rounds; k++) {
        srand(k * 77 + 5); g_t = 0; g_n = 0; g_noise = noise; g_sine = sine; g_slow = slow;
        memset(g_b, 0, sizeof g_b); *(int *)(g_b + B_SIZE) = DEPTH;
        g_key = 0; g_nev = 0; g_next = -1; g_on = 1; g_buf = 0;
        U8(RUNNING) = 1; U8(CHANGED) = 0; I32(READ_MODE) = scan ? 2 : 1; U8(VERTI + VE_INVERT) = (uint8_t)invert;
        double fs = FS; memcpy((void *)(uintptr_t)RATE, &fs, sizeof fs);
        int pos = rand() % 40 - 20, read = 0, next_knob = 5000, steps = 0, sweep = 0;
        I32(VERTI + VE_OFFSET) = pos; g_hw = (short)(invert ? -pos : pos);
        run(100000);
        while (g_t < 9000000) {
            pkeep_round();
            if (g_t / 1000 >= next_knob && steps < 25) {
                pos += rand() % 9 - 4; if (pos > 60) pos = 60; if (pos < -60) pos = -60;
                I32(VERTI + VE_OFFSET) = pos; U8(CHANGED) = 1; steps++; next_knob = (int)(g_t / 1000) + 1 + rand() % (2 * gap_ms);
                zero(0, 5, invert ? -pos : pos, 1, 1);
                pkeep_round();
                if (U8(CHANGED)) { bad++; printf("FAILED %s: started anew\n", what); return; }
            }
            int to = g_n / 8 * 8;               /* the counter goes in eights */
            if (scan) {                         /* 2000 from before the trigger at once, then what comes; 1 s without a trigger */
                if (!sweep && to > 3000) { int trig = to - rand() % 30; *(int *)(g_b + B_NEXT) = 0; read = trig; sweep = 1; take(trig - 2000, trig); }
                else if (sweep) {
                    int room = DEPTH - *(int *)(g_b + B_NEXT), e = to - read > room ? read + room : to;
                    take(read, e); read = e;
                    if (!*(int *)(g_b + B_NEXT)) { sweep = 0; run(1000000); }
                }
            } else { take(read, to); read = to; }
            run(5000 + rand() % 40000);
        }
        const int16_t *d = (const int16_t *)(g_b + B_DATA);
        int full = *(int *)(g_b + B_FULL), n = full ? DEPTH : *(int *)(g_b + B_NEXT), here = 0;
        if (!sine) for (int i = 0; i < n; i++) { int e = d[i] - pos; if (e < 0) e = -e; if (e > noise) { here++; wrong++; } }
        else { int nx = *(int *)(g_b + B_NEXT); for (int i = 1; i < n; i++) if (i != nx) { int e = d[i] - d[i - 1]; if (e < 0) e = -e; if (e > 1) { here++; wrong++; } } }
        if (here > most) most = here;
    }
    /* in noise the step is not always found: the clock's place then, some samples off at each of 25 steps */
    int may = noise ? 6 * 25 : sine ? 6 : 0, ok = most <= may;
    printf("%s %s: %d samples of %d beside the line, %d at most in one picture\n", ok ? "ok    " : "FAILED", what, wrong, rounds * DEPTH, most);
    if (!ok) bad++;
}

int main(void)
{
    for (uint32_t a = 0x98c000; a < 0x9c0000; a += 0x1000)
        if (mmap((void *)(uintptr_t)a, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED) { perror("mmap"); return 2; }
    one("roll", 0, 0, 0, 0, 0, 60);
    one("roll, inverted", 0, 1, 0, 0, 0, 60);
    one("roll, fast knob, slow bus", 0, 0, 0, 0, 25, 8);
    one("roll, noise", 0, 0, 2, 0, 5, 60);
    one("roll, sine", 0, 0, 0, 1, 5, 60);
    one("scan", 1, 0, 0, 0, 5, 100);
    one("scan, inverted", 1, 1, 0, 0, 5, 100);
    one("scan, sine", 1, 0, 0, 1, 5, 100);
    printf(bad ? "%d FAILED\n" : "all correct\n", bad);
    return bad != 0;
}
