/* tlevel_test.c - tlevel.h (the edge trigger's band and Auto Level) against
 * a small model of the edge trigger: it arms when the signal has been below
 * level - h and fires when it then reaches the level (rising), the other
 * way round for falling. make test-trig */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/dsomod/tlevel.h"

static long checks, failed;
#define CHECK(c, ...) do { checks++; if (!(c)) { failed++; if (failed < 20) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } } while (0)

/* does a sine between lo and hi trigger at this level? */
static int fires(int level, int h, int lo, int hi, int falling)
{
    int armed = 0;
    for (int i = 0; i < 720; i++) {
        int c = (int)lround((hi + lo) / 2.0 + (hi - lo) / 2.0 * sin(i * M_PI / 180));
        if (falling) {
            if (c > level + h) armed = 1;
            else if (armed && c <= level) return 1;
        } else {
            if (c < level - h) armed = 1;
            else if (armed && c >= level) return 1;
        }
    }
    return 0;
}

/* the model runs `calls` ticks of 200 ms; returns the levels set */
static int run(tl_auto_t *a, int *level, int h, int lo, int hi, int falling, int calls)
{
    int sets = 0;
    for (int i = 0; i < calls; i++) {
        int n = tl_step(a, fires(*level, h, lo, hi, falling), *level, h, lo, hi);
        if (n != NO_LEVEL) { *level = n; sets++; }
    }
    return sets;
}

int main(void)
{
    static const int T[] = { 25, 23, 25, 15, 15, 15, 15, 7, 15, 7 };     /* phoenix's table */
    for (int i = 0; i < 10; i++) {
        CHECK(tl_band(T[i], SENS_NORMAL) == T[i], "normal changes %d", T[i]);
        CHECK(tl_band(T[i], SENS_HIGH) == (T[i] + 1) / 2, "high of %d", T[i]);
        CHECK(tl_band(T[i], SENS_LOW) == 2 * T[i], "low of %d", T[i]);
    }
    CHECK(tl_band(1, SENS_HIGH) == 2 && tl_band(50, SENS_LOW) == 60, "limits");

    /* every place of the signal and of the level: after 4 s the scope
     * triggers whenever a level could make it, the level moved at most once,
     * and a level that triggered was never touched */
    for (int h = 2; h <= 30; h += 4)
        for (int lo = -128; lo < 120; lo += 7)
            for (int hi = lo; hi <= 127; hi += 11)
                for (int l0 = -100; l0 <= 100; l0 += 25)
                    for (int fall = 0; fall < 2; fall++) {
                        tl_auto_t a = { 0 };
                        int level = l0, ok0 = fires(l0, h, lo, hi, fall);
                        int sets = run(&a, &level, h, lo, hi, fall, 20);
                        CHECK(sets <= 1, "h %d %d..%d from %d: %d moves", h, lo, hi, l0, sets);
                        if (ok0) CHECK(level == l0, "a working level %d moved to %d", l0, level);
                        int can = tl_middle(h, lo, hi) != NO_LEVEL;
                        if (can) CHECK(fires(level, h, lo, hi, fall), "h %d %d..%d from %d: at %d nothing", h, lo, hi, l0, level);
                        else CHECK(level == l0, "no usable signal %d..%d, level moved %d -> %d", lo, hi, l0, level);
                    }

    /* no signal: noise of a few codes never moves the level */
    tl_auto_t a = { 0 };
    int level = 60;
    srand(1);
    for (int i = 0; i < 20000; i++) {
        int n = tl_step(&a, 0, level, 7, -2 - rand() % 3, 2 + rand() % 3);
        CHECK(n == NO_LEVEL, "noise moved the level to %d", n);
    }

    /* a level someone turns stays alone for 2 s after the last step */
    a = (tl_auto_t){ 0 };
    level = 0;
    run(&a, &level, 7, -40, 40, 0, 10);
    for (int i = 0; i < 10; i++) {                  /* a step per call, out of the signal */
        level = 50 + i;
        CHECK(tl_step(&a, 0, level, 7, -40, 40) == NO_LEVEL, "moved while turned");
    }
    int t = 0;
    while (t < 100 && tl_step(&a, 0, level, 7, -40, 40) == NO_LEVEL) t++;
    CHECK(t >= 8 && t <= 11, "after the knob: %d calls", t);

    /* extremes that do not hold still (a slow signal) are not used */
    a = (tl_auto_t){ 0 };
    for (int i = 0; i < 200; i++) {
        int c = i % 2 * 20;
        CHECK(tl_step(&a, 0, 90, 7, -40 + c, 20 + c) == NO_LEVEL, "moving extremes used");
    }

    /* a state not known at the moment (waiting for a trigger) neither counts nor resets */
    a = (tl_auto_t){ 0 };
    int got = NO_LEVEL, calls = 0;
    while (got == NO_LEVEL && calls < 100) got = tl_step(&a, calls++ % 2 ? 2 : 0, 90, 7, -40, 20);
    CHECK(got == -10, "middle %d", got);
    CHECK(calls >= 2 * TL_WAIT - 1 && calls < 30, "%d calls", calls);

    /* the same signal that still does not trigger: tried once only */
    a = (tl_auto_t){ 0 };
    level = 90;
    int sets = 0;
    for (int i = 0; i < 500; i++) {
        int n = tl_step(&a, 0, level, 7, -40, 20);
        if (n != NO_LEVEL) { sets++; level = i % 2 ? 90 : 95; }      /* phoenix puts it elsewhere */
    }
    CHECK(sets < 60, "%d tries in 100 s", sets);

    /* 15 codes in place of 7 for a large signal: after a second, and back */
    tl_wide_t w = { 0 };
    int h = 7, n = 0;
    for (; n < 50 && h == 7; n++) { int b = tl_wide(&w, 7, h, 128, 103, 153, 1); if (b) h = b; }
    CHECK(h == TL_WIDE && n == 5, "wide after %d calls, %d", n, h);
    for (int i = 0; i < 100; i++) CHECK(!tl_wide(&w, 7, h, 128, 103, 153, i % 4 == 0), "stays with a trigger now and then");
    CHECK(tl_wide(&w, 7, h, 128, 112, 144, 1) == 7, "a smaller signal: phoenix's at once");
    for (n = 0; n < 24; n++) CHECK(!tl_wide(&w, 7, 7, 128, 103, 153, 1), "not again for 5 s");
    w = (tl_wide_t){ 0 };
    for (n = 0; n < 5; n++) h = tl_wide(&w, 7, 7, 128, 103, 153, 1);
    CHECK(h == TL_WIDE, "wide");
    for (n = 1; n < 20 && !tl_wide(&w, 7, TL_WIDE, 128, 103, 153, 0); n++) ;
    CHECK(n == 5, "no trigger: phoenix's after %d calls", n);
    w = (tl_wide_t){ 0 };
    for (n = 0; n < 5; n++) tl_wide(&w, 7, 7, 128, 103, 153, 1);
    CHECK(!tl_wide(&w, 7, 7, 140, 103, 153, 1) && !w.on, "phoenix wrote its band: noticed");
    for (int lev = 60; lev < 200; lev++)                /* only where both slopes can fire with 15 codes */
        for (int hi = 130; hi < 220; hi += 5) {
            w = (tl_wide_t){ 0 };
            int b = 0;
            for (n = 0; n < 6; n++) b |= tl_wide(&w, 7, 7, lev, 100, hi, 1);
            CHECK(!b || tl_inside(lev, TL_WIDE, 100, hi), "level %d, 100..%d", lev, hi);
            w = (tl_wide_t){ 0 };
            b = 0;
            for (n = 0; n < 9; n++) b |= tl_wide(&w, 15, 15, lev, 100, hi, 1) | tl_wide(&w, 7, 7, lev, 1, 0, 1);
            CHECK(!b, "15 already, or the signal not known");
        }

    printf("%ld checks, %ld failed\n", checks, failed);
    return failed != 0;
}
