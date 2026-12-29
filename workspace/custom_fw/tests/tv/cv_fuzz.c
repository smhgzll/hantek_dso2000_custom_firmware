/* cv_fuzz.c - composite video (src/dsomod/cvbs.c) fed with anything: noise,
 * square waves, a flat line, video that is too small, too large, noisy, at a
 * wrong rate or with holes, in pieces of any length, with the settings at
 * random. It must neither stop nor read or write outside its memory: guard
 * pages stand around the samples and the frame, and run.sh builds it with the
 * compiler's checks. What it draws does not matter here.
 *
 *   cv_fuzz SEED SECONDS     exit code 1, or a signal, on a fault */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include "../../src/dsomod/cvbs.h"
#include "cvgen.h"

#define N     32768                              /* a piece at most */
#define NT    10                                 /* made-up signals to choose from, */
#define TN    700000                             /* samples of each */
#define PAGE  4096

static uint64_t g_r = 88172645463325252ull;
static uint32_t rnd(void) { g_r ^= g_r << 13; g_r ^= g_r >> 7; g_r ^= g_r << 17; return (uint32_t)(g_r >> 16); }
static double u(void) { return (rnd() & 0xffffff) / 16777216.0; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

/* -100 .. 100; every fourth time an end of it, or 0 (Contrast -100 was a division by zero, found by chance only) */
static int setting(void) { return rnd() % 4 ? (int)(rnd() % 201) - 100 : (int)(rnd() % 3) * 100 - 100; }

static float g_tab[NT][TN];
static float tab(int k, double i) { return g_tab[k][(uint64_t)i % TN]; }

/* n bytes that end at a guard page, with one in front of their first page as well */
static uint8_t *guarded(size_t n)
{
    size_t a = (n + PAGE - 1) / PAGE * PAGE;
    uint8_t *m = mmap(NULL, a + 2 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED || mprotect(m, PAGE, PROT_NONE) || mprotect(m + PAGE + a, PAGE, PROT_NONE)) { perror("mmap"); exit(2); }
    return m + PAGE + a - n;
}

#define FAULT(...) do { printf("seed %d, kind %d: ", seed, kind); printf(__VA_ARGS__); printf("\n"); return 1; } while (0)

int main(int argc, char **argv)
{
    static cv_t c;
    static uint32_t age[TV_H];
    static uint8_t dirty[TV_H];
    int seed = argc > 1 ? atoi(argv[1]) : 1;
    double end = now() + (argc > 2 ? atof(argv[2]) : 10);
    g_r ^= (uint64_t)seed * 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < 10; i++) rnd();
    uint8_t *buf = guarded(N), *pix = guarded(sizeof(uint16_t) * TV_H * TV_W);
    for (int k = 0; k < NT; k++) {
        gen_t g = { .sys = (int)(rnd() % 4), .lh = 500 + (int)(rnd() % 150), .line = 60e-6 + u() * 8e-6, .vs = (int)(rnd() % 3), .pic = (int)(rnd() % 5) };
        double t0 = u() * 0.1;
        for (int i = 0; i < TN; i++) g_tab[k][i] = (float)g_volt(&g, t0 + i * 96e-9);
    }
    long pieces = 0, drawn = 0;
    while (now() < end) {
        memset(&c, 0, sizeof c);
        c.pix = (void *)pix; c.age = age; c.dirty = dirty;
        cv_init(&c, 250e6 / (u() < 0.6 ? 24 : 8 + rnd() % 24));
        c.sys = u() < 0.5 ? CV_AUTO : (int)(rnd() % 5);
        c.tint = setting(); c.bright = setting(); c.contrast = setting(); c.sat = setting();
        int kind = (int)(rnd() % 10), sig = (int)(rnd() % NT), gap = 1 + (int)(rnd() % 20);
        double rate = u() < 0.6 ? 1 : 0.3 + u() * 3, amp = 10 + u() * 300, off = u() * 256, noise = u() < 0.5 ? 1 : u() * 60;
        uint64_t at = rnd() & ~7u;
        for (int k = 0; k < 60; k++) {
            int n = (u() < 0.7 ? N : u() < 0.5 ? 20480 : u() < 0.9 ? (int)(rnd() % (N + 1)) : (int)(rnd() % 200)) & ~7;
            uint8_t *x = u() < 0.5 ? buf : buf + N - n;      /* its start at the page's, or its end at the guard */
            int per = 2 + (int)(rnd() % 3000), on = (int)(rnd() % (unsigned)per), hi = (int)(rnd() % 256), lo = (int)(rnd() % 256);
            double f = 0.001 + u() * 1e-3, half = u();
            for (int i = 0; i < n; i++) {
                double v;
                switch (kind) {
                case 0: v = rnd() & 255; break;
                case 1: v = lo; break;
                case 2: v = i % per < on ? hi : lo; break;
                case 3: v = 128 + 127 * sin(i * f); break;
                case 4: v = rnd() % 1000 ? hi : lo; break;
                case 5: v = k % 3 == 0 && u() < 0.5 ? rnd() & 255 : off + amp * tab(sig, (double)(at + (uint64_t)i) * rate); break;
                case 6: v = off + amp * tab(sig, (double)(at + (uint64_t)i) * rate) * (i / 5000 & 1 ? 1 : half) + (u() - 0.5) * noise; break;
                default: v = off + amp * tab(sig, (double)(at + (uint64_t)i) * rate) + (u() - 0.5) * noise;
                }
                x[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
            int r = cv_run(&c, x, n, at);
            if (r < 0 || r > n) FAULT("%d of %d samples used", r, n);
            if (r == 0 && n == N) FAULT("nothing of a whole piece used: it would stand still");
            uint64_t e = at + (uint64_t)r, next = cv_next(&c, e, e + rnd() % 4000000);
            if (next < e) FAULT("cv_next() goes back");
            at = u() < 0.3 ? next : e + (k % gap ? 0 : (rnd() % 100000 & ~7u));
            if (u() < 0.02) cv_break(&c);
            if (u() < 0.02) c.tip = -1;          /* (another V/div) */
            if (!isfinite(c.P) || !isfinite(c.v0) || !isfinite(c.peak) || !isfinite(c.st.sync) || !isfinite(c.st.burst) || !isfinite(c.st.noise) || !isfinite(cv_field_hz(&c)) || !isfinite(c.dfsc)) FAULT("not a number");
            if (c.rows < 0 || c.rows > TV_H) FAULT("%d rows", c.rows);
            pieces++;
        }
        drawn += (long)c.st.drawn;
    }
    printf("seed %d: %ld broken pieces, %ld lines drawn from them\nok\n", seed, pieces, drawn);
    return 0;
}
