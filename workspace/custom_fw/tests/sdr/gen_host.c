/* gen_host.c - the sound out of the generator (gensnd.h) played on a PC: a
 * generator made of numbers, with its table of 4096 points and a clock of its
 * own, against what the receiver gave. Every sample has to come out once, in
 * order, wherever the sound is not meant to stop. */
#include "../../src/dsomod/gensnd.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int16_t g_ring[GS_RING];
static uint32_t g_at[GS_SEGS], g_rt[GS_SEGS];
static gs_in_t in;
static gs_t g;
static int16_t g_table[4096];
static double g_pos, g_hz;               /* the generator: points played since its start, points a second */
static int16_t *g_out; static size_t g_nout, g_cap;
static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("  FAILED: " __VA_ARGS__); puts(""); } } while (0)

static double g_quiet;                   /* s from one pause in the talk to the next, 0: none (alone()) */
static double rnd(void) { return rand() / (double)RAND_MAX; }
/* the sound is noise, loud enough that no two places are alike; 0 stays free: it means nothing is played */
static int16_t src(uint32_t i) { uint32_t h = i * 2654435761u; h ^= h >> 15; h *= 0x85ebca6bu; h ^= h >> 13; int v = (int)(h % 56000) - 28000; if (g_quiet > 0 && fmod(i / 40000.0, g_quiet) < 0.12) v /= 200; return (int16_t)(v >= 0 ? v + 400 : v - 400); }

static void play(double s)               /* s seconds of the generator's own time */
{
    double to = g_pos + s * g_hz;
    for (int64_t i = (int64_t)ceil(g_pos); i < to; i++) {
        if (g_nout == g_cap) { g_cap = g_cap ? 2 * g_cap : 1 << 20; g_out = realloc(g_out, g_cap * 2); }
        g_out[g_nout++] = g_table[i & 4095];
    }
    g_pos = to;
}
static void put(uint32_t k, const int16_t *x) { memcpy(g_table + (k & 3) * 1024, x, 2048); }
static void feed(int n, double rate)
{
    uint32_t mhz = (uint32_t)lrint(rate * 1000), k = in.nseg;
    if (!k || g_rt[(k - 1) % GS_SEGS] != mhz) { g_at[k % GS_SEGS] = in.w; g_rt[k % GS_SEGS] = mhz; in.nseg++; }
    for (int i = 0; i < n; i++) g_ring[(in.w + (uint32_t)i) % GS_RING] = src(in.w + (uint32_t)i);
    in.w += (uint32_t)n;
}
static void begin(double rate, uint32_t pre)
{
    int16_t x[GS_Q];
    memset(&g, 0, sizeof g); memset(&in, 0, sizeof in); g.wait = GS_WAIT; memset(g_table, 0, sizeof g_table);
    in.pcm = g_ring; in.seg_at = g_at; in.seg_rate = g_rt; in.pre = pre;
    g_nout = 0; g_pos = 0; g_hz = g.rate = rate;
    for (int i = 0; i < 4; i++) { uint32_t k = g.k; gs_fill(&g, &in, x); put(k, x); }
}
/* one look of pgen.c: `d` seconds went by, the generator's clock is `off` faster, `known`: by it */
static void look(double d, double off, int known)
{
    int16_t x[GS_Q];
    play(d * (1 + off));
    g.p += d * (known ? 1 + off : 1) * g.rate;
    while (gs_due(&g)) {
        uint32_t k = g.k;
        gs_fill(&g, &in, x);
        double t = 0.00035;                          /* on the wire: the place is not to be played meanwhile */
        double a = fmod(g_pos, 4096), b = a + t * g_hz, lo = (k & 3) * 1024.0;
        if ((a >= lo && a < lo + 1024) || (fmod(b, 4096) >= lo && fmod(b, 4096) < lo + 1024)) { g_fail++; printf("  FAILED: quarter %u written while it plays\n", k); }
        put(k, x);
        if (g.next > 0) { g.rate = g_hz = g.next; }
    }
}
/* the samples from..to have to be in the output, one after the other; where they begin, -1: not */
static long find(uint32_t from, uint32_t to)
{
    for (size_t i = 0; i + 64 < g_nout; i++) {
        int ok = 1;
        for (uint32_t j = 0; j < 64 && ok; j++) ok = abs(g_out[i + j] * 16 - src(from + j)) <= 32;
        if (!ok) continue;
        uint32_t j = 0;
        while (from + j < to && i + j < g_nout && abs(g_out[i + j] * 16 - src(from + j)) <= 32) j++;
        if (from + j >= to || i + j >= g_nout) return (long)i;
        printf("  (from %u on it is right for %u samples)\n", from, j);
        return -1;
    }
    return -1;
}

static void gapless(const char *name, double rate, double off, int known, double secs, double stall, double step)
{
    uint32_t pre = (uint32_t)(1.1 * rate);
    begin(rate, pre);
    double t = 0, due = 0, got = 0, len = 0.8;       /* the next piece is all received at `got` and calculated at `due` */
    got = len; due = got + 0.2;
    while (t < secs) {
        double d = step * (0.9 + 0.5 * rnd()) + (rnd() < 0.02 ? stall * rnd() : 0);
        t += d;
        look(d, off, known);
        if (t >= due) { feed((int)lrint(len * rate * (1 + off)), rate); len = 0.45 + 0.55 * rnd(); got += len; due = got + 0.05 + 0.2 * rnd(); }
    }
    long at = find(0, g.rd > 8192 ? g.rd - 8192 : 0);
    CHECK(at >= 0 && !g.under && !g.late, "%s: at %ld, dry %u, late %u", name, at, g.under, g.late);
    printf("%s: %.0f s, begins after %.2f s, %u samples one after the other\n", name, secs, at / rate, g.rd);
}

/* no stream, an RTL-SDR stick: nothing tells the generator's clock, and it starts again now and then as pgen.c does. What is left out or comes
 * twice there, and how loud it was */
static void alone(const char *name, double off, double pause, double secs)
{
    const double rate = 40000;
    int16_t x[GS_Q];
    g_quiet = pause;
    begin(rate, (uint32_t)(1.1 * rate));
    g.wait = GS_FREE;
    double t = 0, got = 0.55, since = 0, longest = 0, jump = 0, loudest = 0;
    int n = 0, bad = 0;
    uint32_t first = 0;                              /* the sample at the table's first point */
    while (t < secs) {
        double d = 0.006 * (0.9 + 0.5 * rnd()) + (rnd() < 0.01 ? 0.015 * rnd() : 0);
        t += d;
        look(d, off, 0);
        if (t >= got) { feed(22000, rate); got += 0.55; }
        if (g.run && !first) first = 1;
        if (!gs_quiet(&g, t - since, 60)) continue;
        uint32_t was = g.rd, q = (uint32_t)(g.p / GS_Q);
        double est = g.p, l = g.loud[q & 7] / (g.usual > 0 ? g.usual : 1);
        /* all of the last seconds in order? */
        size_t end = g_nout; long from = -1;
        if (end > 100000) {
            uint32_t s0 = was - 4 * GS_Q - 40000; size_t keep = g_nout; int16_t *o = g_out;
            g_out += end - 60000; g_nout = 60000; from = find(s0, s0 + 30000); g_out = o; g_nout = keep;
            if (from < 0) bad++;
        }
        gs_again(&g);
        double j = fabs(g_pos - est);                /* so far is its place from the true one: that much is lost or repeated */
        if (j > jump) jump = j;
        if (l > loudest) loudest = l;
        if (t - since > longest) longest = t - since;
        since = t; n++;
        if ((int32_t)(was - g.rd) > 3 * GS_Q || (int32_t)(was - g.rd) < 0) bad++;
        memset(g_table, 0, sizeof g_table);
        g_pos = 0; g_nout = 0;
        for (int i = 0; i < 4; i++) { uint32_t k = g.k; gs_fill(&g, &in, x); put(k, x); }
    }
    g_quiet = 0;
    CHECK(!bad && !g.under && !g.late && n >= (int)(secs / 245), "%s: %d starts, %d bad, dry %u, late %u", name, n, bad, g.under, g.late);
    CHECK(pause <= 0 || loudest < 0.1, "%s: it starts again where it is loud (%.2f of the usual)", name, loudest);
    printf("%s: %.0f s, %d starts, the longest after %.0f s, at most %.0f ms out, %.2f of the usual loudness\n", name, secs, n, longest, jump / rate * 1000, loudest);
}

int main(void)
{
    alone("No stream, talk, 100 ppm", 100e-6, 5.3, 900);
    alone("No stream, talk, -100 ppm", -100e-6, 5.3, 900);
    alone("No stream, never quiet, 80 ppm", 80e-6, 0, 900);
    alone("No stream, never quiet, -80 ppm", -80e-6, 0, 900);

    gapless("Gapless 32 kHz, clocks 80 ppm apart", 32000, 80e-6, 1, 900, 0.02, 0.006);
    gapless("Gapless 39.06 kHz, 45 ms held up now and then", 39062.5, -60e-6, 1, 300, 0.045, 0.006);
    gapless("Gapless 29.3 kHz, the clock not known, 100 ppm", 29296.875, 100e-6, 0, 150, 0.02, 0.006);
    gapless("Gapless 29.3 kHz, the clock not known, -100 ppm", 29296.875, -100e-6, 0, 150, 0.02, 0.006);

    /* pieces with silence between them, as fast as they come */
    begin(32000, 0);
    uint32_t from[40], to[40]; int n = 0;
    double t = 0, next = 0.3;
    while (n < 40 || t < next) {
        double d = 0.006 + 0.004 * rnd();
        t += d; look(d, 50e-6, 0);
        if (n < 40 && t >= next) { int m = 12000 + rand() % 14000; from[n] = in.w; feed(m, 32000); to[n++] = in.w; next = t + m / 32000.0 + 0.1 + rnd(); }
    }
    size_t was = 0; int bad = 0;
    for (int i = 0; i < n; i++) { long a = find(from[i], to[i]); if (a < 0 || (size_t)a < was) bad++; else was = (size_t)a + (to[i] - from[i]); }
    CHECK(!bad && !g.late, "%d of %d pieces are not whole, late %u", bad, n, g.late);
    printf("in pieces: %d of them, each whole and in order\n", n);

    /* another rate in the middle: all of the first, silence, all of the second at its own rate */
    begin(29296.875, 0);
    feed(60000, 29296.875); uint32_t mid = in.w; feed(60000, 39062.5);
    for (t = 0; t < 5; t += 0.007) look(0.007, 30e-6, 1);
    long a = find(0, mid), b = find(mid, in.w);
    CHECK(a >= 0 && b >= a + (long)mid && b < a + (long)mid + 8 * 1024 && g_hz == 39062.5, "another rate: %ld %ld", a, b);
    printf("another rate: %.0f ms of silence between them\n", (double)(b - a - (long)mid) / 34);

    /* another station: what waits is thrown away at once */
    begin(32000, 35200);
    feed(80000, 32000);
    for (t = 0; t < 1; t += 0.007) look(0.007, 0, 1);
    in.flush = in.w;
    size_t cut = g_nout;
    for (t = 0; t < 1; t += 0.007) look(0.007, 0, 1);
    size_t quiet = cut;
    for (size_t i = cut; i < g_nout; i++) if (g_out[i]) quiet = i;
    CHECK(quiet - cut < 4096, "thrown away: %zu samples went on", quiet - cut);
    uint32_t f = in.w;
    feed(50000, 32000);
    for (t = 0; t < 1.6; t += 0.007) look(0.007, 0, 1);
    CHECK(find(f, f + 40000) >= 0, "the next station does not come");
    printf("another station: silent after %.0f ms\n", (double)(quiet - cut) / 32);

    puts(g_fail ? "gen_host: FAILED" : "gen_host: all passed");
    return g_fail != 0;
}
