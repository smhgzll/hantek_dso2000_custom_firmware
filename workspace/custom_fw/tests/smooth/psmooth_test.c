/* psmooth_test.c - the part of psmooth.c that does not need phoenix: long
 * traces in parts, every st-th point, the rests below one code (cc,
 * `make test-smooth`) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "../../src/dsomod/psmooth.c"

static char said[160];
static int says;
void menuext_say(const char *m) { snprintf(said, sizeof said, "%s", m); says++; }
int pspec_live(void) { return 0; }
int povl_main(const void *p) { (void)p; return 1; }
int pcover(const void *p) { (void)p; return 0; }

#define N 21000
static int16_t src[N], s[N], t16[N], x[N];
static int32_t y[N], t32[N];
static int8_t r[N];
static int bad;

static void check(int ok, const char *what, int a, int b, int c)
{
    if (!ok) { bad++; printf("FAIL %s (%d %d %d)\n", what, a, b, c); }
}

static void sine(int16_t *d, int n, double every, double amp, double noise)
{
    for (int i = 0; i < n; i++) {
        int w = 0;
        for (int j = 0; j < 12; j++) w += rand() % 101 - 50;                 /* (100 rms) */
        d[i] = (int16_t)lround(amp * sin(2 * M_PI * i / every) + noise * w / 100.0);
    }
}

/* one frame, as psmooth_frame does it: a sine on each channel, one period in
 * every[] points (0: the channel is off), or the frame before once more. Returns
 * the channels whose points came out changed */
static int16_t two[2][4000], was[2][4000];
static int same;
static int frame(double every1, double every2)
{
    const double every[2] = { every1, every2 };
    trace_t t[2] = { { 0 } };
    int changed = 0;
    for (int ch = 0; ch < 2; ch++) {
        if (!(every[ch] > 0)) continue;
        if (!same) sine(was[ch], 4000, every[ch], 40, 1);
        memcpy(two[ch], was[ch], sizeof two[ch]);
        t[ch] = (trace_t){ two[ch], 4000, 1, 0 };
    }
    asked();
    both(t);
    for (int ch = 0; ch < 2; ch++) if (t[ch].n) changed |= (memcmp(two[ch], was[ch], sizeof two[ch]) != 0) << ch;
    say_paused();
    return changed;
}

/* Auto was pressed: frames until the settings are judged; -1 if a point changed before */
static int after_auto(double every1, double every2)
{
    int k = 0;
    says = 0; *said = 0;
    g_ask = (g_ask + 2) | 1;
    do if (frame(every1, every2) || ++k > 99) return -1; while (trying());
    return k;
}

int main(void)
{
    srand(5);
    for (int i = 0; i < N; i++) {
        src[i] = (int16_t)((i / 700 % 2 ? 60 : -60) + rand() % 7 - 3 + (rand() % 400 == 0 ? 40 : 0));
        if (i % 2) src[i] += 12;                            /* (a summary's two sides) */
    }
    static const int LEN[] = { 16, 17, 81, 800, 3936, 3937, 4096, 8191, N };
    for (int method = 0; method < SM_N; method++)
        for (int level = 1; level <= SM_LEVELS; level += 2)
            for (int sp = 0; sp < 4; sp += 3)
                for (int st = 1; st < 4; st++)
                    for (unsigned k = 0; k < sizeof LEN / sizeof LEN[0]; k++) {
                        int n = LEN[k], diff = 0, cnt = 0, want = 0;
                        set_t o = { (uint8_t)method, (uint8_t)level, (uint8_t)sp };
                        if (n / st < 2) continue;
                        memcpy(s, src, sizeof s);
                        for (int p = 0; p < st; p++) {
                            int m = (n - p + st - 1) / st;
                            cnt += one_phase(s, r, p, st, m, &o, 120);
                            for (int i = 0; i < m; i++) x[i] = src[p + i * st];
                            want += sm_run(x, y, t16, t32, m, method, level, sp, 120);
                            for (int i = 0; i < m; i++) if (s[p + i * st] * 64 + r[p + i * st] != y[i]) diff++;
                        }
                        for (int i = n; i < N; i++) diff += s[i] != src[i];
                        check(!diff, "parts and strides give what the whole gives", method * 100 + level * 10 + sp, st, n);
                        check(sp == 0 || cnt >= want, "spikes counted", cnt, want, n);
                    }
    /* the rests are found by the points' address, and not for other points */
    g_rest[3].s = s + 10; g_rest[3].n = 500; g_rest[3].sum = look(s + 10, 500);
    for (int i = 0; i < 500; i++) g_rest[3].r[i] = (int8_t)(i % 60 - 30);
    const int8_t *f = psmooth_rest(s, 10, 509);
    check(f && f[10] == -30 && f[70] == -30 && f[99] == -1, "rests by address", 0, 0, 0);
    check(!psmooth_rest(s, 9, 400) && !psmooth_rest(s, 20, 510), "not outside", 0, 0, 0);
    s[509] ^= 1;
    check(!psmooth_rest(s, 10, 509), "not for new points at the old address", 0, 0, 0);
    /* settings */
    const char *c = "# x\nCH1_METHOD=peak\nCH1_LEVEL=4\n CH2_SPIKES=\"high\"\nCH2_METHOD=nonsense\n";
    check(conf_choice(c, "CH1_METHOD", METHOD, SM_N) == SM_PEAK && conf_choice(c, "CH2_SPIKES", SPIKES, 4) == 3 &&
          conf_choice(c, "CH2_METHOD", METHOD, SM_N) == 0 && conf_choice(c, "CH1_SPIKES", SPIKES, 4) == 0 &&
          *conf_value(c, "CH1_LEVEL") == '4', "settings", 0, 0, 0);
    /* what does a filter leave? A sine (points a period, height, noise), with harmonics or not: the third to the ninth
     * as in a ringing square wave of 20 MHz on a real scope, of whose power Low-pass 3 leaves 47 % */
    static const struct { int every, amp, noise, ring, method, level, lo, hi; const char *what; } S[] = {
        { 10, 27, 1, 0, SM_LOW, 3, 0, 1, "50 MHz under 15 MHz" },      { 10, 27, 1, 0, SM_LOW, 1, 60, 90, "50 MHz under 65 MHz" },
        { 20, 40, 1, 0, SM_LOW, 3, 9, 18, "50 MHz under 29 MHz" },     { 500, 27, 2, 0, SM_LOW, 5, 90, 100, "a slow sine" },
        { 50, 34, 1, 1, SM_LOW, 3, 40, 55, "20 MHz and its ringing" }, { 50, 34, 1, 1, SM_LOW, 5, 0, 3, "the same under 7 MHz" },
        { 10, 0, 4, 0, SM_LOW, 5, -1, -1, "noise alone" },             { 10, 2, 0, 0, SM_LOW, 5, -1, -1, "too small to say" },
    };
    for (unsigned k = 0; k < sizeof S / sizeof S[0]; k++) {
        sine(s, 4000, S[k].every, S[k].amp, S[k].noise);
        for (int i = 0; S[k].ring && i < 4000; i++)
            for (int h = 3; h < 10; h += 2) s[i] += (int16_t)lround(S[k].amp * (h == 3 ? .45 : h == 5 ? .5 : .25) * sin(2 * M_PI * h * i / S[k].every));
        memcpy(x, s, 4000 * sizeof *s);
        set_t q = { (uint8_t)S[k].method, (uint8_t)S[k].level, 0 };
        int left = leaves(s, 4000, 1, &q, 64);
        check(left >= S[k].lo && left <= S[k].hi && !memcmp(x, s, 4000 * sizeof *s), S[k].what, left, S[k].lo, S[k].hi);
    }
    /* a summary's two sides both count */
    for (int i = 0; i < 8000; i++) s[i] = i % 2 ? 50 : -50;
    int m, pp;
    uint64_t p = power(s, 8000, &m, &pp);
    check(pp == 100 && p > 2400ull * m * m && p < 2600ull * m * m, "summary", pp, m, 0);
    /* not from a single frame, not gone with a single one */
    for (int i = 0; i < 7; i++) cuts(1, 1);
    check(!g_cut[1], "too early", 0, 0, 0);
    cuts(1, 1); check(g_cut[1], "cut", 0, 0, 0);
    for (int i = 0; i < 5; i++) cuts(1, 0);
    check(g_cut[1], "stays", 0, 0, 0);
    cuts(1, 0); check(!g_cut[1] && !g_cut[0], "gone", 0, 0, 0);
    /* after Auto: 500 points a period is a slow signal, 10 is 50 MHz at 500 MSa/s */
    static const set_t low3 = { SM_LOW, 3, 0 }, low3sp = { SM_LOW, 3, 3 }, spikes = { 0, 2, 3 }, off = { 0, 2, 0 };
    int k;
    g_set[0] = low3sp; g_set[1] = low3;
    check(frame(500, 500) == 3, "both on", 0, 0, 0);
    k = after_auto(500, 500);
    check(k == TRY_N + 1 && !says && !g_off[0] && !g_off[1], "slow signals: no word", k, says, g_off[0]);
    check(frame(500, 500) == 3, "and both are on again", 0, 0, 0);
    k = after_auto(500, 10);
    check(k == TRY_N + 1 && !g_off[0] && g_off[1] && says == 1 && !strcmp(said, "Auto: CH2 Smooth paused: would hide the signal"), said, k, g_off[0], g_off[1]);
    check(frame(500, 10) == 1 && frame(500, 10) == 1 && says == 1, "CH2 alone stays as it is", 0, says, 0);
    k = after_auto(10, 500);
    check(k == 2 * TRY_N + 1 && g_off[0] == OFF_METHOD && !g_off[1], said, k, g_off[0], g_off[1]);
    for (int i = 0; i < 20; i++) frame(10, 500);
    check(!g_cut[0] && g_off[0] == OFF_METHOD, "the spikes setting works on", g_cut[0], g_off[0], 0);
    k = after_auto(10, 10);
    check(!strcmp(said, "Auto: CH1 Smooth, CH2 Smooth paused: would hide the signal") && says == 1, said, k, says, 0);
    k = after_auto(500, 500);
    check(!says && !g_off[0] && !g_off[1] && frame(500, 500) == 3, "back with the next Auto", says, g_off[0], g_off[1]);
    /* the signal becomes a slow one, without Auto: what was paused comes on by itself, not for noise alone, not for one capture */
    g_set[0] = low3sp;
    k = after_auto(10, 10); check(g_off[0] == OFF_METHOD && g_off[1] == OFF_METHOD, "both paused", g_off[0], g_off[1], 0);
    for (k = 0; k < 30; k++) frame(10, 10);
    check(g_off[0] && g_off[1], "stays while it would hide", 0, 0, 0);
    for (k = 0; k < 50; k++) frame(500, k % 5 ? 500 : 10);
    check(!g_off[0] && g_off[1], "on again, CH2's signal changes too often", g_off[0], g_off[1], 0);
    frame(10, 10);
    for (k = 0; k < TRY_N - 1; k++) frame(10, 500);
    check(g_off[1], "not yet", 0, 0, 0);
    frame(10, 500); frame(10, 500);
    check(!g_off[1] && !g_off[0] && says == 1 && frame(10, 500) == 3, "both on; only Auto pauses", g_off[0], g_off[1], says);
    /* Undo Auto, other settings, and a channel that is not there */
    after_auto(10, 10);
    g_ask = (g_ask + 2) & ~1u;
    check(frame(10, 10) == 3 && !g_off[0] && !g_off[1] && says == 1, "Undo Auto", says, g_off[0], g_off[1]);
    after_auto(10, 10);
    g_set[0].level = 4;
    check(frame(10, 10) & 1 && !g_off[0] && g_off[1], "a new setting counts, for its channel", g_off[0], g_off[1], 0);
    g_ask = (g_ask + 2) | 1; frame(10, 10);
    g_set[0].level = 3; frame(10, 10);
    check(!g_try[0].on && g_try[1].on, "also while they are tried", g_try[0].on, g_try[1].on, 0);
    k = after_auto(500, 0);
    check(k == TRY_N + 1 && !g_off[1] && !says, "a channel that is off", k, g_off[1], says);
    g_set[0] = spikes; g_set[1] = off;
    k = after_auto(500, 10);
    check(k == TRY_N + 1 && !says && !g_off[0] && !g_off[1], "no smoothing, nothing to pause", k, says, g_off[0]);
    /* the order in which they are left out; the last answer is not tried */
    static const struct { set_t set; int bad, off; } O[] = {
        { { SM_LOW, 3, 3 }, 1, 1 }, { { SM_LOW, 3, 3 }, 2, 2 }, { { SM_LOW, 3, 3 }, 3, 3 },
        { { SM_LOW, 3, 0 }, 1, 1 }, { { 0, 3, 3 }, 1, 2 }, { { 0, 3, 3 }, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof O / sizeof O[0]; i++) {
        g_set[0] = O[i].set; g_off[0] = 0;
        try_next(0, 0);
        for (k = 0; g_try[0].on && k < 99; k++) tried(0, k < O[i].bad * TRY_N, 0);
        check(!g_try[0].on && g_off[0] == O[i].off, "what is paused", (int)i, g_off[0], k);
    }
    /* few frames a second: after 3 s with what there is; half of them is not most */
    g_set[0] = low3;
    try_next(0, 0); tried(0, 1, 5); tried(0, 1, 5 + TRY_US - 1);
    check(g_try[0].on, "not yet", 0, 0, 0);
    tried(0, 1, 5 + TRY_US); check(!g_try[0].on && g_off[0], "slow frames", 0, 0, 0);
    try_next(0, 0); g_off[0] = 0;
    for (int i = 0; i < TRY_N; i++) tried(0, i & 1, 0);
    check(!g_try[0].on && !g_off[0], "half of the frames", g_off[0], 0, 0);
    /* the capture from before Auto's settings does not count, nor the same one twice, unless nothing else comes */
    g_cap.seen = 0;
    check(!another(7, 0) && !another(7, 100) && !another(7, TRY_WAIT - 1) && another(7, TRY_WAIT) &&
          another(7, TRY_WAIT + 1) && another(8, TRY_WAIT + 2) && !another(8, TRY_WAIT + 3) &&
          another(7, TRY_WAIT + 4), "captures, not frames", 0, 0, 0);
    g_cap.seen = 0;
    check(!another(0, 5) && another(1, 6), "any sum", 0, 0, 0);
    /* 50 MHz on the screen, then Auto finds slow signals; the old capture comes 20 times more */
    g_set[0] = g_set[1] = low3;
    g_ask = (g_ask + 2) & ~1u; frame(10, 10);
    g_ask = (g_ask + 2) | 1; says = 0;
    for (same = 1, k = 0; k < 20; k++) check(!frame(10, 10), "the old capture stays as it is", k, 0, 0);
    check(g_try[0].on && !g_try[0].n, "and is not judged", g_try[0].n, 0, 0);
    for (same = 0, k = 0; trying() && k < 99; k++) { frame(500, 500); same = 1; frame(500, 500); same = 0; }
    check(k == TRY_N && !g_off[0] && !g_off[1] && !says, "the new ones are", k, g_off[0], g_off[1]);
    /* a quiet channel, the same in every capture, does not hold the other one up */
    g_ask = (g_ask + 2) | 1;
    for (k = 0; k < 99; k++) {
        trace_t t[2] = { { two[0], 4000, 1, 0 }, { two[1], 4000, 1, 0 } };
        sine(two[0], 4000, 500, 40, 1);
        memset(two[1], 0, sizeof two[1]);
        asked(); both(t);
        if (!trying()) break;
    }
    check(k == TRY_N && !g_off[0] && !g_off[1], "a quiet channel", k, g_off[0], g_off[1]);
    /* a long trace is judged by its first points, every st-th on its own */
    for (int i = 0; i < N; i++) s[i] = (int16_t)lround(40 * sin(2 * M_PI * i / 30));
    memcpy(x, s, sizeof s);
    int l3 = leaves(s, N, 3, &low3, 64), l1 = leaves(s, N, 1, &(set_t){ SM_LOW, 1, 0 }, 64);
    check(l3 >= 0 && l3 < HIDES && l1 > 50 && !memcmp(x, s, sizeof s), "a copy", l3, l1, 0);
    /* the line in the corner (phoenix's variables: one page at their address) */
    if (mmap((void *)0x98c000, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)0x98c000) puts("(no note test)");
    else {
        static const struct { set_t set; int off, cut; const char *want; } T[] = {
            { { SM_LOW, 3, 0 }, 0, 0, "CH1 Low-pass 3: up to 29 MHz" },
            { { SM_LOW, 3, 0 }, 0, 1, "CH1 Low-pass 3: up to 29 MHz, cuts the signal" },
            { { SM_LOW, 3, 0 }, 1, 0, "CH1 Low-pass 3 paused: would hide the signal" },
            { { SM_LOW, 3, 2 }, 0, 0, "CH1 Low-pass 3: up to 29 MHz, no spikes" },
            { { SM_LOW, 3, 2 }, 1, 0, "CH1 no spikes, Low-pass 3 paused" },
            { { SM_LOW, 1, 2 }, 2, 0, "CH1 Low-pass 1: up to 130 MHz, Spikes paused" },
            { { SM_PEAK, 5, 2 }, 3, 0, "CH1 smoothing paused: would hide the signal" },
            { { 0, 3, 2 }, 2, 0, "CH1 Spikes paused: would hide the signal" },
            { { 0, 3, 2 }, 0, 0, "CH1 no spikes" },
        };
        *(uint8_t *)(uintptr_t)P_CH = 1;
        g_now.rate = 1e9f; g_now.raw = 0; g_set[1] = off; g_cut[1] = g_off[1] = 0;
        for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
            g_set[0] = T[i].set; g_off[0] = (uint8_t)T[i].off; g_cut[0] = (uint8_t)T[i].cut;
            const ovl_panel_t *q = psmooth_note();
            check(q && q->nlines == 1 && !strcmp(q->line[0].text, T[i].want), q ? q->line[0].text : "no note", (int)i, 0, 0);
        }
        g_now.raw = 1; check(!psmooth_note(), "no line while the settings are tried", 0, 0, 0);
    }
    char b[24];
    hz(b, sizeof b, 29.0e6); check(!strcmp(b, "29 MHz"), b, 0, 0, 0);
    hz(b, sizeof b, 1750);   check(!strcmp(b, "1.8 kHz"), b, 0, 0, 0);
    hz(b, sizeof b, 130e6);  check(!strcmp(b, "130 MHz"), b, 0, 0, 0);
    puts(bad ? "psmooth: FAILED" : "psmooth: all good");
    return bad != 0;
}
