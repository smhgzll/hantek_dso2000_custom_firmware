/* snd_host.c - the sound of a DAB+ station (src/dsomod/dabsnd.c) and the filter
 * before it (ddcb.h), on made-up stations: units of noise with their check sums,
 * Reed-Solomon, the coder, the interleaving in time, the block, and then the
 * records as the scope takes them: 2.5 million pairs a second for the station's
 * symbols and the one before, at times that are a little off, with noise,
 * echoes, a wrong clock and a wrong frequency. What comes out must be what went
 * in, bit by bit.
 *
 * snd_host test N: the N-th part of the tests; exit code 0 when all are right */
#include "../../src/dsomod/dabsnd.h"
#include "../../src/dsomod/ddcb.h"
#include "dabgen.h"
#include <stdio.h>

static uint64_t g_r = 88172645463325252ull;
static uint32_t rnd(void) { g_r ^= g_r << 13; g_r ^= g_r >> 7; g_r ^= g_r << 17; return (uint32_t)(g_r >> 20); }
static double uni(void) { return rnd() / 4294967296.0; }
static double gauss(void) { return sqrt(-2 * log(uni() + 1e-300)) * cos(2 * M_PI * uni()); }
static int g_bad;
static void verdict(int ok, const char *name) { printf("%s %s\n", ok ? "ok  " : "BAD ", name); if (!ok) g_bad++; }

/* ---------------------------------------------------------- the sender */
typedef struct { int kbps, b, level, start, size, rate48, sbr; } st_t;      /* b: protection set B */
enum { SUPERS = 40, UMAX = 6 };
static struct { uint8_t b[SUPERS][UMAX][2400]; int n[SUPERS][UMAX], units; } T;       /* the units that were sent */
static uint8_t *g_coded;                    /* the station's frames of 24 ms as sent bits */
static int g_nfr;

static uint8_t mul(uint8_t a, uint8_t b) { int r = 0, x = a; for (; b; b >>= 1, x = x << 1 ^ (x & 0x80 ? 0x11d : 0)) if (b & 1) r ^= x; return (uint8_t)r; }
static void parity(const uint8_t *in, int step, uint8_t out[10])            /* the last ten bytes of RS(120, 110) */
{
    uint8_t g[11] = { 1 }, root = 1;
    memset(out, 0, 10);
    for (int i = 0; i < 10; i++, root = mul(root, 2)) for (int j = i + 1; j > 0; j--) g[j] ^= mul(g[j - 1], root);
    for (int i = 0; i < 110; i++) {
        uint8_t f = in[i * step] ^ out[0];
        for (int j = 0; j < 9; j++) out[j] = out[j + 1] ^ mul(f, g[j + 1]);
        out[9] = mul(f, g[10]);
    }
}
static void superframe(const st_t *s, int no, uint8_t *b)
{
    int cols = s->kbps / 8, size = cols * 110, n = s->rate48 ? s->sbr ? 3 : 6 : s->sbr ? 2 : 4, at[8];
    at[0] = n == 2 ? 5 : n == 3 ? 6 : n == 4 ? 8 : 11;
    for (int i = 1; i <= n; i++) at[i] = i == n ? size : at[0] + (size - at[0]) * i / n + (int)(rnd() % (unsigned)(size / n / 4 + 1)) - size / n / 8;
    memset(b, 0, (size_t)cols * 120);
    b[2] = (uint8_t)(s->rate48 << 6 | s->sbr << 5 | s->sbr << 3);
    for (int i = 1, p = 24; i < n; i++, p += 12) for (int j = 0; j < 12; j++) if (at[i] >> (11 - j) & 1) b[(p + j) >> 3] |= (uint8_t)(0x80 >> ((p + j) & 7));
    for (int i = 0; i < n; i++) {
        int len = at[i + 1] - at[i] - 2;
        for (int j = 0; j < len; j++) T.b[no][i][j] = b[at[i] + j] = (uint8_t)rnd();
        int c = dg_crc(b + at[i], len);
        b[at[i] + len] = (uint8_t)(c >> 8); b[at[i] + len + 1] = (uint8_t)c;
        T.n[no][i] = len;
    }
    T.units = n;
    uint32_t c = 0;                         /* the header's own sum: x^16 + x^14 + x^13 + x^12 + x^11 + x^5 + x^3 + x^2 + x + 1 */
    for (int i = 16; i < 88; i++) { int f = (c >> 15 ^ b[i >> 3] >> (7 - (i & 7))) & 1; c = (c << 1 & 0xffff) ^ (f ? 0x782f : 0); }
    b[0] = (uint8_t)(c >> 8); b[1] = (uint8_t)c;
    for (int w = 0; w < cols; w++) { uint8_t p[10]; parity(b + w, cols, p); for (int i = 0; i < 10; i++) b[size + w + i * cols] = p[i]; }
}
/* equal protection: which bits of 32 are sent */
static int puncture(const st_t *s, int block)
{
    static const int A[4][2] = { { 24, 23 }, { 14, 13 }, { 8, 7 }, { 3, 2 } }, B[4][2] = { { 10, 9 }, { 6, 5 }, { 4, 3 }, { 2, 1 } };
    int n = s->kbps / 8, l1 = s->b ? 24 * n / 4 - 3 : s->level == 2 ? n == 1 ? 5 : 2 * n - 3 : s->level == 4 ? 4 * n - 3 : 6 * n - 3;
    if (!s->b && s->level == 2 && n == 1) return block < l1 ? 13 : 12;
    return (s->b ? B : A)[s->level - 1][block >= l1];
}
static int code(const st_t *s, const uint8_t *in, uint8_t *out)             /* a frame of 24 ms; returns the sent bits */
{
    static const char *const P[8] = { "11001000100010001000100010001000", "11001000100010001100100010001000", "11001000110010001100100010001000", "11001000110010001100100011001000",
                                      "11001100110010001100100011001000", "11001100110010001100110011001000", "11001100110011001100110011001000", "11001100110011001100110011001100" };
    int k = 0, r[9] = { 1, 1, 1, 1, 1, 1, 1, 1, 1 }, sh[7] = { 0 }, n = s->kbps * 24;
    for (int i = 0; i < n + 6; i++) {
        int d = 0;
        if (i < n) { int p = r[8] ^ r[4]; for (int j = 8; j; j--) r[j] = r[j - 1]; r[0] = p; d = (in[i >> 3] >> (7 - (i & 7)) & 1) ^ p; }
        for (int j = 6; j; j--) sh[j] = sh[j - 1];
        sh[0] = d;
        int c[4] = { sh[0] ^ sh[2] ^ sh[3] ^ sh[5] ^ sh[6], sh[0] ^ sh[1] ^ sh[2] ^ sh[3] ^ sh[6], sh[0] ^ sh[1] ^ sh[4] ^ sh[6], sh[0] ^ sh[2] ^ sh[3] ^ sh[5] ^ sh[6] };
        for (int j = 0; j < 4; j++) {
            int yes;
            if (i >= n) yes = j < 2;                    /* the tail: 1100 */
            else {
                int pi = puncture(s, i / 32), whole = (pi - 1) / 8;        /* PI 9 .. 16: one bit more of every four than PI 1 .. 8, and so on */
                yes = j <= whole || (j == whole + 1 && P[pi - 8 * whole - 1][(i % 8) * 4 + 1] == '1');
            }
            if (yes) out[k++] = (uint8_t)c[j];
        }
    }
    return k;
}
static void msc(void *who, int cif, uint8_t *bits)
{
    static const int D[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
    const st_t *s = who;
    for (int i = 0; i < s->size * 64; i++) { int f = cif - D[i & 15]; bits[s->start * 64 + i] = f >= 0 && f < g_nfr ? g_coded[(size_t)f * (size_t)s->size * 64 + (size_t)i] : (uint8_t)(rnd() & 1); }
}
static float complex *send(const st_t *s, int frames)
{
    static const dg_srv_t SRV[] = { { 0x1001, "Test One", 1, 0, 84, 112, 1, 10, 9 } };
    static const dg_ens_t ENS = { 0x1234, "Test Ensemble", 1, SRV };
    int cols = s->kbps / 8;
    uint8_t sf[48 * 120];
    g_nfr = 4 * frames; if (g_nfr > 5 * SUPERS) g_nfr = 5 * SUPERS;
    free(g_coded); g_coded = calloc((size_t)g_nfr, (size_t)s->size * 64 + 256);
    for (int f = 0; f < g_nfr; f++) {
        if (f % 5 == 0) superframe(s, f / 5, sf);
        int n = code(s, sf + f % 5 * cols * 24, g_coded + (size_t)f * (size_t)s->size * 64);
        if (n > s->size * 64) { printf("the station does not fit: %d bits\n", n); exit(1); }
    }
    return dg_frames(&ENS, dab_tables, 7, frames, msc, (void *)(uintptr_t)s);
}

/* ---------------------------------------------------------- the receiver */
static struct { int right, wrong, missing, last; } R;
static void unit(void *who, const dabs_au_t *a, const uint8_t *b, int n)
{
    const st_t *s = who;
    if (!a) return;
    if (!b) { R.missing++; return; }
    if (a->rate48 != s->rate48 || a->sbr != s->sbr || a->ps != s->sbr || a->of != T.units) { R.wrong++; return; }
    for (int k = 0; k < SUPERS; k++) if (T.n[k][a->n] == n && !memcmp(T.b[k][a->n], b, (size_t)n)) { if (k < R.last) R.wrong++; else R.right++; R.last = k; return; }
    R.wrong++;
}
typedef struct { double cn, ppm, hz, off; int mirror, echo, adc, click, lose, gap, burst; } way_t;

static const float complex *g_z;
static int g_frames;
static float complex sky(const way_t *w, double t)
{
    float complex v = dg_atn(g_z, t, g_frames);
    if (w->echo) v = (v + 0.6f * I * dg_atn(g_z, t - 18e-6, g_frames) + 0.4f * dg_atn(g_z, t - 90e-6, g_frames)) / 1.233f;
    return v;
}
/* a record of len us that begins at t s of the scope's clock; the time it says is up to a us off */
static int take(const way_t *w, double t, double len, uint32_t *o, int64_t *t_us, int click, int burst)
{
    double k = 1 + w->ppm * 1e-6, amp = 250, hz = w->off + (w->mirror ? -w->hz : w->hz), s = pow(10, -w->cn / 20) * sqrt(DABS_FS / 1.536e6) * M_SQRT1_2;
    int n = (int)(len * 1e-6 * DABS_FS), c0 = click ? n / 4 : burst ? (int)(uni() * n) : n, c1 = c0 + (click ? 900 : 750);
    *t_us = (int64_t)floor(t * 1e6 + uni() - 0.5);
    for (int i = 0; i < n; i++) {
        double x = t + i / (double)DABS_FS, p = 2 * M_PI * fmod(hz * x, 1), e = i >= c0 && i < c1 ? (click ? 12 : 4) * s : s;
        float complex v = sky(w, x * k);
        if (w->mirror) v = conjf(v);
        v *= cos(p) + sin(p) * I;
        int a = (int)lrint(amp * (creal(v) * M_SQRT1_2 + e * gauss() * M_SQRT1_2)), b = (int)lrint(amp * (cimag(v) * M_SQRT1_2 + e * gauss() * M_SQRT1_2));
        o[i] = ((uint32_t)a & 0xffff) | (uint32_t)b << 16;
    }
    return n;
}
/* the same out of the converter's bytes and through ddcb.h: 50 MSa/s, the block at 230.784 MHz falls onto 19.216 and is the other way round */
static ddcb_t g_block;
static int take_adc(const way_t *w, double t, double len, uint32_t *o, int64_t *t_us)
{
    static uint8_t x[1 << 19] __attribute__((aligned(4)));
    double k = 1 + w->ppm * 1e-6, f = 230.784e6 + w->hz, s = 6 * pow(10, -w->cn / 20) * sqrt(25e6 / 1.536e6);
    int n = (int)(len * 1e-6 * 50e6) & ~3, at = 0;
    *t_us = (int64_t)floor(t * 1e6 + uni() - 0.5);
    for (int i = 0; i < n; i++) {
        double y = t + i / 50e6, p = 2 * M_PI * fmod(f * y, 1), v;
        float complex z = sky(w, y * k);
        v = 6 * M_SQRT2 * (creal(z) * cos(p) - cimag(z) * sin(p)) + s * gauss() + 40 * cos(2 * M_PI * fmod(98.1e6 * y, 1));       /* and a strong FM station */
        x[i] = (uint8_t)(v > 127 ? 255 : v < -128 ? 0 : 128 + lrint(v));
    }
    return ddcb_run(&g_block, x, &at, n, o, 1 << 16);
}

/* everything from learning on; least: so many of a hundred units must come right once it runs */
static void station(const char *name, const st_t *s, const way_t *way, int frames, double least)
{
    way_t w = *way;
    static uint32_t ring[1 << 16];
    static dabs_t d;
    dab_sub_t sub = { .known = 1, .fec_b = s->b ? 2 : 1, .level = (uint8_t)s->level, .start = (uint16_t)s->start, .size = (uint16_t)s->size, .kbps = s->kbps };
    float complex *z = send(s, frames);
    g_z = z; g_frames = frames;
    dabs_open(&d);
    if (w.adc) { w.off = ddcb_make(&g_block, 250e6 - 230.784e6, 20); w.mirror = 1; }
    int rc = dabs_station(&d, &sub, w.off, w.mirror, w.hz + 25);
    if (rc) { verdict(0, name); printf("     dabs_station: %d\n", rc); free(z); return; }
    d.unit = unit; d.who = (void *)(uintptr_t)s;
    memset(&R, 0, sizeof R);
    d.epoch = 8;                            /* us it thinks wrong */
    double from, len, per = 96000 / (1 + w.ppm * 1e-6);
    int64_t us;
    int f = 0, done = 0, no = 0;
    for (; f < 40 && !done; f++) {
        dabs_where(&d, -1, &from, &len);
        double t = (f * per + from + 8) * 1e-6;
        int n = w.adc ? take_adc(&w, t, len, ring, &us) : take(&w, t, len, ring, &us, 0, 0);
        done = dabs_learn(&d, ring, 0, (1 << 16) - 1, n, f, us);
    }
    for (; f < frames; f++) for (int p = 0; p < 4; p++, no++) {
        dabs_where(&d, p, &from, &len);
        double t = (d.epoch + f * d.per + from) * 1e-6;
        int hit = w.click && no % w.click == 5, n = w.adc ? take_adc(&w, t, len, ring, &us) : take(&w, t, len, ring, &us, hit, w.burst && no % w.burst == 1);
        if ((w.lose && no % w.lose == 3) || (w.gap && no >= 40 && no < 40 + w.gap)) continue;
        dabs_cut(&d, ring, 0, (1 << 16) - 1, n, 4 * f + p, us);
    }
    int could = R.right + R.wrong + R.missing, want = (no - 16 - (w.gap ? w.gap + 20 : 0)) / 5 * T.units - 2 * T.units;
    int ok = done && !R.wrong && R.right >= least / 100 * want && fabs(d.per - per) < 0.2 && (w.click || w.burst || fabs(d.cn - w.cn) < 1.5 || w.cn > 15 || w.echo || w.adc);
    printf("     %s: %d of %d units right, %d wrong, %d missing (at least %d wanted), %d bytes put right, %.1f dB (%.1f), clock off by %.3f ppm, %d clicks, %d of %d symbols noisy\n", name, R.right, could, R.wrong, R.missing,
           (int)(least / 100 * want), d.fixed, d.cn, w.cn, (d.per / per - 1) * 1e6, d.clicks, d.noisy, d.syms);
    verdict(ok, name);
    dabs_shut(&d);
    free(z);
}

/* the silence before a frame, in records from anywhere */
static void silence(void)
{
    static const st_t S = { 48, 0, 3, 0, 36, 1, 1 };
    static uint32_t ring[1 << 15];
    float complex *z = send(&S, 4);
    g_z = z; g_frames = 4;
    int bad = 0, seen = 0, none = 0;
    for (int i = 0; i < 400; i++) {
        way_t w = { .cn = i & 1 ? 4 : 12, .off = 140000, .mirror = i >> 1 & 1 };
        double t = uni() * 0.35;
        int64_t us;
        int n = take(&w, t, 8000, ring, &us, 0, 0), at = dabs_silence(ring, 0, (1 << 15) - 1, n);
        double next = ceil(t / 0.096) * 0.096 - t, last = next - 0.096, true_ = last > -1.297e-3 + 0.4e-3 ? last : next;      /* where one starts */
        int whole = true_ > 0.2e-3 && true_ < 8e-3 - 1.297e-3 - 0.2e-3, any = true_ < 8e-3 && true_ > -1.3e-3;
        if (whole) { seen++; if (at < 0 || fabs(at / 2.5e6 - true_) > 120e-6) bad++; }
        else if (!any) { none++; if (at >= 0) bad++; }
    }
    printf("     %d records with a silence, %d without: %d answers wrong\n", seen, none, bad);
    verdict(!bad && seen > 15 && none > 200, "the silence before a frame");
    free(z);
}
/* the transform against the plain sum, and Reed-Solomon with every number of errors */
static void parts(void)
{
    static uint32_t a[DABS_N]; static int16_t in[DABS_N][2];
    double worst = 0, sum = 0, err = 0;
    for (int i = 0; i < DABS_N; i++) { in[i][0] = (int16_t)lrint(180 * gauss()); in[i][1] = (int16_t)lrint(180 * gauss()); a[i] = ((uint32_t)in[i][0] & 0xffff) | (uint32_t)in[i][1] << 16; }
    static dabs_t d; dabs_open(&d);
    dabs_fft(a);
    double g = 0;                           /* how much smaller it is: out of the sums */
    for (int pass = 0; pass < 2; pass++, g /= pass == 1 ? sum : 1) for (int k = -768; k <= 768; k += 32) {
        double re = 0, im = 0;
        for (int i = 0; i < DABS_N; i++) { double p = -2 * M_PI * (k * i % DABS_N) / DABS_N; re += in[i][0] * cos(p) - in[i][1] * sin(p); im += in[i][0] * sin(p) + in[i][1] * cos(p); }
        uint32_t v = a[dabs_bin(k < 0 ? k + DABS_N : k)];
        double x = (int16_t)v, y = (int32_t)v >> 16;
        if (!pass) { g += x * re + y * im; sum += re * re + im * im; }
        else { double e = hypot(x - g * re, y - g * im); err += e * e; if (e > worst) worst = e; }
    }
    printf("     the transform: %.1f dB under it are its errors\n", 10 * log10(g * g * sum / err)); (void)worst;
    int ok = g * g * sum / err > 1000;
    int bad = 0;
    for (int i = 0; i < 3000; i++) {
        uint8_t c[240] = { 0 }, was[240]; int step = 1 + (i & 1), n = i % 9, e = 0;
        for (int j = 0; j < 110; j++) c[j * step] = (uint8_t)rnd();
        uint8_t p[10]; parity(c, step, p);
        for (int j = 0; j < 10; j++) c[(110 + j) * step] = p[j];
        memcpy(was, c, sizeof c);
        while (e < n) { int at = (int)(rnd() % 120) * step; if (c[at] == was[at]) { c[at] ^= (uint8_t)(1 + rnd() % 255); e++; } }
        int r = dabs_rs(c, step);
        if (n <= 5 ? r != n || memcmp(c, was, sizeof c) : r >= 0 && !memcmp(c, was, sizeof c)) bad++;
    }
    verdict(ok, "the transform of 2500"); verdict(!bad, "Reed-Solomon, 0 to 8 errors");
}
/* ddcb.h: what is in the block's place comes through as it is, what is elsewhere does not */
static void block(void)
{
    static uint8_t x[60000] __attribute__((aligned(4))); static uint32_t o[8000];
    static const int DEC[4] = { 10, 20, 25, 50 };
    int bad = 0;
    for (int k = 0; k < 4; k++) for (int far = 0; far < 3; far++) {
        ddcb_t s; int at = 0;
        double fs = DEC[k] * 2.5e6, f = 0.4528 * fs, off = ddcb_make(&s, f, DEC[k]), df = 3e5, ft = far == 1 ? f - 0.22 * fs : f + df;
        for (int j = 0; j < 60000; j++) x[j] = far == 2 ? 255 : (uint8_t)lrint(128 + 100 * cos(2 * M_PI * fmod(ft / fs * j, 1)));
        int n = ddcb_run(&s, x, &at, 60000, o, 8000);
        double complex a = 0; double p = 0;
        for (int i = 0; i < n; i++) { double complex z = (int16_t)o[i] + I * (double)((int32_t)o[i] >> 16); a += z * cexp(-2 * M_PI * I * fmod((off + df) / 2.5e6 * i, 1)); p += creal(z * conj(z)); }
        double all = sqrt(p / n), tone = cabs(a) / n;
        if (n < 60000 / DEC[k] - 4 || at != n * DEC[k] || (!far && (tone < 0.999 * all || all < 2000)) || (far && all > 25)) { bad++; printf("     %d samples a pair, case %d: %d pairs, r.m.s. %.0f, the tone %.0f\n", DEC[k], far, n, all, tone); }
    }
    verdict(!bad, "the filter for a whole block");
}

int main(int argc, char **argv)
{
    int part = argc > 2 && !strcmp(argv[1], "test") ? atoi(argv[2]) : -1;
    static const st_t A3 = { 48, 0, 3, 288, 36, 1, 1 }, WIDE = { 96, 0, 3, 72, 72, 1, 1 }, LC = { 128, 0, 3, 400, 96, 1, 0 }, LOW = { 24, 0, 3, 13, 18, 0, 1 }, A32 = { 64, 0, 3, 200, 48, 0, 0 };
    static const st_t A1 = { 48, 0, 1, 90, 72, 1, 1 }, A2 = { 64, 0, 2, 600, 64, 1, 1 }, A28 = { 8, 0, 2, 7, 8, 0, 1 }, A4 = { 64, 0, 4, 720, 32, 1, 1 };
    static const st_t B1 = { 32, 1, 1, 100, 27, 1, 1 }, B2 = { 64, 1, 2, 100, 42, 1, 1 }, B3 = { 96, 1, 3, 300, 54, 1, 1 }, B4 = { 64, 1, 4, 300, 30, 1, 1 };
    switch (part) {
    case 0:
        parts(); block(); silence();
        station("48 kbit/s, 9 dB", &A3, &(way_t){ .cn = 9, .hz = 700, .off = 140000 }, 32, 99);
        station("48 kbit/s, 7 dB, the other way round, clock 40 ppm wrong", &A3, &(way_t){ .cn = 7, .ppm = 40, .hz = -1600, .off = -138000, .mirror = 1 }, 32, 97);
        break;
    case 1:
        station("96 kbit/s over two symbols, 9 dB", &WIDE, &(way_t){ .cn = 9, .hz = 1600, .off = 140000, .mirror = 1, .ppm = -7 }, 32, 99);
        station("96 kbit/s with echoes, 11 dB", &WIDE, &(way_t){ .cn = 11, .hz = 300, .off = 400000, .echo = 1 }, 28, 97);
        station("128 kbit/s, no SBR", &LC, &(way_t){ .cn = 10, .ppm = 12 }, 24, 99);
        break;
    case 2:
        station("out of the converter's bytes, 50 MSa/s, a strong FM station beside it", &A3, &(way_t){ .cn = 9, .hz = 1600, .adc = 1, .ppm = -7 }, 24, 97);
        station("clicks in every twelfth record", &A3, &(way_t){ .cn = 9, .off = 140000, .click = 12 }, 32, 90);
        station("more noise for 0.3 ms in every second record", &WIDE, &(way_t){ .cn = 9, .off = 140000, .burst = 2 }, 32, 97);
        station("every sixteenth record missing", &A3, &(way_t){ .cn = 11, .off = 140000, .lose = 16 }, 28, 95);
        station("half a second missing", &WIDE, &(way_t){ .cn = 10, .off = 140000, .gap = 21 }, 36, 95);
        break;
    case 3:
        station("24 kbit/s at 32 kHz", &LOW, &(way_t){ .cn = 9 }, 24, 97); station("64 kbit/s at 32 kHz, no SBR", &A32, &(way_t){ .cn = 9 }, 24, 97);
        station("protection 1-A", &A1, &(way_t){ .cn = 6 }, 20, 99); station("protection 2-A", &A2, &(way_t){ .cn = 8 }, 20, 99); station("protection 2-A, 8 kbit/s", &A28, &(way_t){ .cn = 9 }, 20, 97);
        station("protection 4-A", &A4, &(way_t){ .cn = 16 }, 20, 99); station("protection 1-B", &B1, &(way_t){ .cn = 10 }, 20, 99); station("protection 2-B", &B2, &(way_t){ .cn = 12 }, 20, 99);
        station("protection 3-B", &B3, &(way_t){ .cn = 14 }, 20, 99); station("protection 4-B", &B4, &(way_t){ .cn = 20 }, 20, 99);
        break;
    default: fprintf(stderr, "usage: snd_host test 0..3\n"); return 2;
    }
    return g_bad != 0;
}
