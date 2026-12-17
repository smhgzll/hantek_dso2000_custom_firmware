/* psmooth_test.c - the part of psmooth.c that does not need phoenix: long
 * traces in parts, every st-th point, the rests below one code (cc,
 * `make test-smooth`) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/dsomod/psmooth.c"

static char said[160];
void menuext_say(const char *m) { snprintf(said, sizeof said, "%s", m); }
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
    /* Auto: methods and spikes off, levels, comments and the rest stay */
    char o[200];
    check(all_off(o, sizeof o, c) == 3 && !strcmp(o, "# x\nCH1_METHOD=off\nCH1_LEVEL=4\n CH2_SPIKES=off\nCH2_METHOD=off\n"), o, 0, 0, 0);
    check(all_off(o, sizeof o, "CH1_METHOD=off\nCH1_SPIKES=\"off\"") == 0 && !strcmp(o, "CH1_METHOD=off\nCH1_SPIKES=off"), o, 0, 0, 0);
    check(all_off(o, 20, c) == -1 && all_off(o, 5, "") == 0 && !*o, "room", 0, 0, 0);
    /* does a filter take the signal away? A sine (cycles a point, height, noise) */
    static const struct { int every, amp, noise, method, level, sig, cut; const char *what; } S[] = {
        { 10, 27, 1, SM_LOW, 3, 1, 1, "50 MHz under 15 MHz" },   { 10, 27, 1, SM_LOW, 1, 1, 0, "50 MHz under 100 MHz" },
        { 500, 27, 2, SM_LOW, 5, 1, 0, "a slow sine" },          { 10, 0, 4, SM_LOW, 5, 0, 0, "noise alone" },
        { 10, 2, 0, SM_LOW, 5, 0, 0, "too small to say" },
    };
    for (unsigned k = 0; k < sizeof S / sizeof S[0]; k++) {
        int m, pp;
        for (int i = 0; i < 4000; i++) {
            int w = 0;
            for (int j = 0; j < 12; j++) w += rand() % 101 - 50;             /* (100 rms) */
            s[i] = (int16_t)lround(S[k].amp * sin(2 * M_PI * i / S[k].every) + S[k].noise * w / 100.0);
        }
        uint64_t p = power(s, 4000, &m, &pp);
        set_t q = { (uint8_t)S[k].method, (uint8_t)S[k].level, 0 };
        one_phase(s, r, 0, 1, 4000, &q, 64);
        int sig = signal_like(p, m, pp), cut = sig && 2 * power(s, 4000, &m, &pp) < p;
        check(sig == S[k].sig && cut == S[k].cut, S[k].what, sig, cut, pp);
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
    char b[24];
    hz(b, sizeof b, 29.0e6); check(!strcmp(b, "29 MHz"), b, 0, 0, 0);
    hz(b, sizeof b, 1750);   check(!strcmp(b, "1.8 kHz"), b, 0, 0, 0);
    hz(b, sizeof b, 130e6);  check(!strcmp(b, "130 MHz"), b, 0, 0, 0);
    puts(bad ? "psmooth: FAILED" : "psmooth: all good");
    return bad != 0;
}
