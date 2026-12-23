/* dabsnd.c - the sound of a DAB+ station out of short records: dabsnd.h */
#include "dabsnd.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SYM   (DAB_L * (double)DABS_FS / DAB_RATE)      /* 3115.23 pairs */
#define GUARD (DAB_G * (double)DABS_FS / DAB_RATE)      /* 615.23 */
#define BACK  50                                        /* pairs that a piece begins before the useful part: in the guard, where an echo does no harm */
#define TWICE 550                                       /* pairs at the end that are there a second time, in the guard */
#ifndef DABS_TICK
#define DABS_TICK(i)                                    /* a test measures with it */
#endif
#define PAD   30.0                                      /* us that a record is longer at each end */
#define FRONT 170.0                                     /* and in front, where it begins right with a symbol: a start is late when the network has the processor */

/* Two 16-bit numbers in a word, re + 65536 im: added and subtracted in one step.
 * (im comes out one too small when re is negative: nothing beside the noise.) */
#define RE(p) ((int32_t)(int16_t)(p))
#define IM(p) ((int32_t)(p) >> 16)
#define PACK(r, i) ((uint32_t)(r) + ((uint32_t)(i) << 16))

/* cos + 65536 sin, Q15, of a pass's turns, for its outputs 1 .. 4, and of 1/256 turns */
static uint32_t g_tw[500 + 100 + 20 + 4][4], g_rot[256];
static uint16_t g_pos[DAB_K];                           /* where the transform leaves a carrier */
static uint16_t g_at[258], g_inv[513];                  /* atan(i / 256), 65536 a turn; 2^24 / (512 + i) */
static uint8_t g_mix[384 * 3];                          /* what makes the bits look like noise: x^9 + x^5 + 1 */
static uint8_t g_lse[64];                               /* 16 ln(1 + exp(-i / 16)) */

static void tables(void)
{
    if (g_inv[0]) return;
    for (int m = 500, n = 0; m >= 4; n += m, m /= 5)
        for (int p = 0; p < m; p++)
            for (int k = 1; k < 5; k++) { double a = 2 * M_PI * p * k / (5 * m); g_tw[n + p][k - 1] = PACK(lrint(32767 * cos(a)), lrint(32767 * sin(a))); }
    for (int c = 0; c < DAB_K; c++) g_pos[c] = (uint16_t)dabs_bin(c < DAB_K / 2 ? c - DAB_K / 2 + DABS_N : c - DAB_K / 2 + 1);
    for (int i = 0; i < 256; i++) g_rot[i] = PACK(lrint(32767 * cos(2 * M_PI * i / 256)), lrint(32767 * sin(2 * M_PI * i / 256)));
    for (int i = 0; i < 513; i++) g_inv[i] = (uint16_t)lrint((1 << 24) / (512.0 + i) - (i == 0));
    for (int i = 0; i < 258; i++) g_at[i] = (uint16_t)lrint(atan(i / 256.0) / (2 * M_PI) * 65536);
    for (uint32_t i = 0, x = 0x1ff; i < 8 * sizeof g_mix; i++) { uint32_t w = (x >> 8 ^ x >> 4) & 1; x = x << 1 | w; g_mix[i >> 3] |= (uint8_t)(w << (7 - (i & 7))); }
    for (int i = 0; i < 64; i++) g_lse[i] = (uint8_t)lrint(16 * log1p(exp(-i / 16.0)));
}

/* w(a, w): a * w >> 16, with the lower (b) or the upper (t) half of w; xx(a, b):
 * these halves of a and b, 32 bits; with an a at the end: added to z */
#if defined __arm__ && defined __ARM_FEATURE_DSP
#define OP2(name, op) static inline int32_t name(uint32_t a, uint32_t b) { int32_t r; __asm__(op " %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
#define OP3(name, op) static inline int32_t name(uint32_t a, uint32_t b, int32_t z) { int32_t r; __asm__(op " %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(z)); return r; }
OP2(wb, "smulwb") OP2(wt, "smulwt") OP3(wta, "smlawt")
OP2(bb, "smulbb") OP2(bt, "smulbt") OP2(tb, "smultb") OP2(tt, "smultt")
OP3(bba, "smlabb") OP3(bta, "smlabt") OP3(tba, "smlatb") OP3(tta, "smlatt")
#else
static inline int32_t wb(uint32_t a, uint32_t w) { return (int32_t)(((int64_t)(int32_t)a * RE(w)) >> 16); }
static inline int32_t wt(uint32_t a, uint32_t w) { return (int32_t)(((int64_t)(int32_t)a * IM(w)) >> 16); }
static inline int32_t bb(uint32_t a, uint32_t b) { return RE(a) * RE(b); }
static inline int32_t bt(uint32_t a, uint32_t b) { return RE(a) * IM(b); }
static inline int32_t tb(uint32_t a, uint32_t b) { return IM(a) * RE(b); }
static inline int32_t tt(uint32_t a, uint32_t b) { return IM(a) * IM(b); }
static inline int32_t wta(uint32_t a, uint32_t w, int32_t z) { return z + wt(a, w); }
static inline int32_t bba(uint32_t a, uint32_t b, int32_t z) { return z + bb(a, b); }
static inline int32_t bta(uint32_t a, uint32_t b, int32_t z) { return z + bt(a, b); }
static inline int32_t tba(uint32_t a, uint32_t b, int32_t z) { return z + tb(a, b); }
static inline int32_t tta(uint32_t a, uint32_t b, int32_t z) { return z + tt(a, b); }
#endif

/* The Fourier transform, 2500 = 5 * 5 * 5 * 5 * 4, in 16 bits. Each pass halves:
 * noise keeps its size (1.12 times a pass of 5), a single tone grows 78 times in
 * all. So whatever is in the pairs, nothing overflows when they are 256 or less
 * (r.m.s.), and what the 16 bits add is 36 dB below. In place: it all fits into
 * the processor's cache, and what is written is there already (this one writes
 * past its cache what is not). */
/* (r + i j) * 2^15 turned back by w, halved */
static inline uint32_t back(int32_t r, int32_t i, uint32_t w)
{
    int32_t x = wta((uint32_t)i, w, wb((uint32_t)r, w)), y = wb((uint32_t)i, w) - wt((uint32_t)r, w);
    return PACK(x >> 15, y >> 15);
}
static inline uint32_t half(uint32_t p) { return PACK(RE(p) >> 1, IM(p) >> 1); }

static void pass5(uint32_t *x, int m, const uint32_t (*w)[4])       /* 5 m numbers */
{
    const uint32_t CC = PACK(10126, -26510), SS = PACK(31164, 19261);   /* cos, sin of 1/5 and 2/5 turns */
    for (int p = m; p > 0; p--, x++, w++) {
        uint32_t *b = x + m, *c = b + m, *d = c + m, *e = d + m;
        uint32_t v = *x, t1 = *b, t2 = *c, t4 = *d, t3 = *e, u;
        u = t1 + t3; t3 = t1 - t3; t1 = u;
        u = t2 + t4; t4 = t2 - t4; t2 = u;
        *x = half(v + t1 + t2);
        int32_t r = (int32_t)(v << 16) >> 1, i = (int32_t)(v & 0xffff0000u) >> 1;
        int32_t mr = bta(t2, CC, bba(t1, CC, r)), mi = tta(t2, CC, tba(t1, CC, i));
        int32_t sr = bta(t4, SS, bb(t3, SS)), si = tta(t4, SS, tb(t3, SS));
        *b = back(mr + si, mi - sr, (*w)[0]);
        *e = back(mr - si, mi + sr, (*w)[3]);
        mr = bba(t2, CC, bta(t1, CC, r)); mi = tba(t2, CC, tta(t1, CC, i));
        sr = bt(t3, SS) - bb(t4, SS); si = tt(t3, SS) - tb(t4, SS);
        *c = back(mr + si, mi - sr, (*w)[1]);
        *d = back(mr - si, mi + sr, (*w)[2]);
    }
}
static void pass4(uint32_t *x)                          /* 4 numbers: the last one, nothing to turn */
{
    uint32_t a = x[0], b = x[1], c = x[2], d = x[3], s = a + c, u = a - c, t = b + d, v = b - d;
    int32_t ur = RE(u), ui = IM(u), vr = RE(v), vi = IM(v);
    x[0] = half(s + t); x[2] = half(s - t);
    x[1] = PACK((ur + vi) >> 1, (ui - vr) >> 1); x[3] = PACK((ur - vi) >> 1, (ui + vr) >> 1);
}
void dabs_fft(uint32_t *a)
{
    tables();
    pass5(a, 500, g_tw);
    for (int i = 0; i < 5; i++) {
        uint32_t *x = a + i * 500;
        pass5(x, 100, g_tw + 500);
        for (int j = 0; j < 5; j++) pass5(x + j * 100, 20, g_tw + 600);
        for (int j = 0; j < 25; j++, x += 20) { pass5(x, 4, g_tw + 620); for (int k = 0; k < 20; k += 4) pass4(x + k); }
    }
}
int dabs_bin(int k)
{
    int a = 0;
    for (int m = 500; m >= 4; m /= 5, k /= 5) a += k % 5 * m;
    return a + k;
}

/* ------------------------------------------------------------- the station */
void dabs_open(dabs_t *d)
{
    memset(d, 0, sizeof *d);
    tables();
    int16_t car[DAB_K]; uint8_t ref[DAB_T];
    dab_tables(car, ref);
    for (int i = 0; i < DAB_K; i++) {
        int k = car[i] & (DAB_T - 1);
        if (k >= DAB_T / 2) k -= DAB_T;
        d->bit[k < 0 ? k + DAB_K / 2 : k + DAB_K / 2 - 1] = (int16_t)i;
    }
    for (int c = 0; c < DAB_K; c++) d->ref[c] = ref[(c < DAB_K / 2 ? c - DAB_K / 2 : c - DAB_K / 2 + 1) & (DAB_T - 1)] & 3;
}
void dabs_shut(dabs_t *d)
{
    free(d->ti); free(d->dec); free(d->fr);
    d->ti = NULL; d->dec = NULL; d->fr = NULL;
}

/* equal protection: how the frame is divided in two, and what is sent of each */
static int parts(const dabs_t *d, int l[2], int pi[2])
{
    static const uint8_t A[4][2] = { { 24, 23 }, { 14, 13 }, { 8, 7 }, { 3, 2 } }, B[4][2] = { { 10, 9 }, { 6, 5 }, { 4, 3 }, { 2, 1 } };
    int n = d->kbps / 8, v = d->level - 1;
    if (v < 0 || v > 3) return -1;
    if (d->fec_b == 1) {
        if (d->kbps % 8 || n < 1) return -1;
        l[0] = v == 1 ? 2 * n - 3 : v == 3 ? 4 * n - 3 : 6 * n - 3; l[1] = v == 1 ? 4 * n + 3 : v == 3 ? 2 * n + 3 : 3;
        pi[0] = A[v][0]; pi[1] = A[v][1];
        if (v == 1 && n == 1) { l[0] = 5; l[1] = 1; pi[0] = 13; pi[1] = 12; }
        return 0;
    }
    if (d->fec_b != 2 || d->kbps % 32) return -1;
    l[0] = 24 * (d->kbps / 32) - 3; l[1] = 3; pi[0] = B[v][0]; pi[1] = B[v][1];
    return 0;
}
/* what is sent of the four bits of step t (of eight that repeat): bit 0..3 */
static int sent(int pi, int t)
{
    static const uint8_t AT[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
    int full = 1 + (pi - 1) / 8, more = pi - 8 * (full - 1), n = full;
    for (int i = 0; i < more; i++) if (AT[i] == t) n++;
    return (1 << n) - 1;
}

int dabs_station(dabs_t *d, const dab_sub_t *s, double off, int mirror, double offset)
{
    int l[2], pi[2], bits = 24;
    d->start = s->start; d->kbps = s->kbps; d->level = s->level; d->fec_b = s->fec_b; d->ncu = s->size;
    if (!s->known || s->size < 1 || s->size > DABS_MAXCU || s->start + s->size > 864 || s->kbps < 8 || s->kbps > 384 || parts(d, l, pi)) return -1;
    for (int k = 0; k < 2; k++) bits += l[k] * 4 * (32 / 4 + pi[k]);
    bits -= 12;                                         /* the tail: 12 of its 24 bits are sent */
    if ((l[0] + l[1]) * 32 != d->kbps * 24 || bits > s->size * 64) return -1;
    d->first = s->start / 48; d->count = (s->start + s->size - 1) / 48 - d->first + 1;
    if (d->count + 1 > DABS_SYMS) return -1;
    dabs_shut(d);
    d->ti = malloc(16 * (size_t)s->size * 64);
    d->dec = malloc(sizeof *d->dec * ((size_t)s->kbps * 24 + 6));
    d->fr = malloc(5 * (size_t)s->kbps * 3);
    if (!d->ti || !d->dec || !d->fr) { dabs_shut(d); return -2; }
    d->mirror = mirror; d->fc = (mirror ? -off : off) + offset;
    d->learnt = 0; d->no = -1; d->nparts = 0; d->nfr = d->sync = 0; d->cn = -99; d->slip = 0;
    d->records = d->short_ = d->supers = d->badsupers = d->units = d->badunits = d->fixed = 0;
    d->epoch = 0; d->per = 96000; d->gr = d->gi = 0; d->mean = d->calm = 0; d->clicks = d->noisy = d->syms = 0;
    return 0;
}

void dabs_where(const dabs_t *d, int part, double *from, double *len)
{
    int l = part < 0 ? 0 : 4 + 18 * part + d->first - 1, n = part < 0 ? 1 : d->count + 1;
    double less = part >= 0 && d->count > 1 ? (GUARD - BACK) * 1e6 / DABS_FS : 0;     /* a long one begins without the first guard: every bit of time counts */
    if (less > 0) less -= FRONT - PAD;                   /* (the others have the first guard for that) */
    *from = (DAB_NULL + l * (double)DAB_L) * 1e6 / DAB_RATE - PAD + less;
    *len = n * DAB_L * 1e6 / DAB_RATE + 2 * PAD - less;
}

/* ------------------------------------------------------- a symbol's carriers */
static double place(const dabs_t *d, int frame, int l, int64_t t_us)      /* pairs from the record's start to symbol l's guard */
{
    return (d->epoch + frame * d->per + (DAB_NULL + l * (double)DAB_L) * 1e6 / DAB_RATE - (double)t_us) * (DABS_FS * 1e-6);
}

/* the symbol whose guard begins at g: to y; what is left of a pair: the true start of the useful part less where the piece began */
typedef struct { const uint32_t *ring; uint32_t at, mask; const uint32_t *rot; } from_t;
static inline __attribute__((always_inline)) void pair(const from_t *f, int i, uint32_t ph, int mir, int32_t *r, int32_t *q)
{
    uint32_t x = f->ring[(f->at + (uint32_t)i) & f->mask], t = f->rot[ph >> 24];
    if (mir) { *r = tta(x, t, bb(x, t)); *q = bt(x, t) - tb(x, t); }      /* (the block lies the other way round) */
    else { *r = bb(x, t) - tt(x, t); *q = tba(x, t, bt(x, t)); }
}
static inline __attribute__((always_inline)) void turn(dabs_t *d, const from_t *f, int i0, uint32_t dph, int twice, int learn, int mir)
{
    uint32_t *w = d->w, ph = (uint32_t)i0 * dph, far = (uint32_t)-DABS_N * dph;
    volatile uint32_t *near = w;
    int i = 0;
    for (; i < DABS_N - twice; i++, ph += dph) {
        int32_t r, q;
        if (!(i & 7)) (void)near[i];                    /* (into the cache first: then what is written goes there) */
        pair(f, i0 + i, ph, mir, &r, &q);
        w[i] = PACK(r >> 14, q >> 14);
    }
    for (; i < DABS_N; i++, ph += dph) {                /* and what is there twice */
        int32_t r, q, r2, q2;
        if (!(i & 7)) (void)near[i];
        pair(f, i0 + i, ph, mir, &r, &q);
        pair(f, i0 + i - DABS_N, ph + far, mir, &r2, &q2);
        if (learn) { int32_t a = r >> 11, b = q >> 11, e = r2 >> 11, g = q2 >> 11; d->gr += (int64_t)a * e + (int64_t)b * g; d->gi += (int64_t)b * e - (int64_t)a * g; }
        w[i] = PACK(((r >> 1) + (r2 >> 1)) >> 14, ((q >> 1) + (q2 >> 1)) >> 14);
    }
}
/* twice: its guard is in the record too */
static int symbol(dabs_t *d, const uint32_t *ring, uint32_t at, uint32_t mask, int n, double g, int16_t *y, double *rest, int twice, int learn)
{
    double u = g + GUARD;
    int i0 = (int)floor(u) - BACK;
    twice = twice ? TWICE : 0;
    if (i0 < twice) twice = 0;
    if (i0 < 0 || i0 + DABS_N > n) return -1;
    *rest = u - i0;
    from_t f = { ring, at, mask, d->rot };
    uint32_t dph = (uint32_t)(int64_t)llrint(-d->fc / DABS_FS * 4294967296.0);
    if (d->mirror) turn(d, &f, i0, dph, twice, learn, 1); else turn(d, &f, i0, dph, twice, learn, 0);
    DABS_TICK(0);
    dabs_fft(d->w);
    DABS_TICK(1);
    for (int c = 0; c < DAB_K; c++) { uint32_t v = d->w[g_pos[c]]; *y++ = (int16_t)RE(v); *y++ = (int16_t)IM(v); }
    return 0;
}
#define KOF(c) ((c) < DAB_K / 2 ? (c) - DAB_K / 2 : (c) - DAB_K / 2 + 1)

/* angle, 65536 a turn; *m: about how long */
static inline uint16_t angle(int32_t x, int32_t y, int32_t *m)
{
    int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, hi = ax > ay ? ax : ay, lo = ax > ay ? ay : ax;
    *m = hi + (lo * 3 >> 3);
    if (!hi) return 0;
    /* lo * 8192 / hi: hi's highest ten bits, and one over them out of a table */
    int up = __builtin_clz((uint32_t)hi) - 16;          /* hi << up: 2^15 .. 2^16 */
    uint32_t q = ((uint32_t)lo << up) * (g_inv[((((uint32_t)hi << up) + 32) >> 6) - 512] >> 1) >> 16;
    if (q > 8192) q = 8192;
    uint32_t i = q >> 5, f = q & 31;
    int32_t a = g_at[i] + (((int32_t)(g_at[i + 1] - g_at[i]) * (int32_t)f) >> 5);
    if (ay > ax) a = 16384 - a;
    if (x < 0) a = 32768 - a;
    return (uint16_t)(y < 0 ? -a : a);
}

/* y turned by a0 + k * step (65536 a turn, step with 16 more bits) */
static void turned(int16_t *y, double a0, double step)
{
    uint32_t st = (uint32_t)(int64_t)llrint(step * 65536), ph = (uint32_t)(int64_t)llrint(a0 * 65536) - (uint32_t)(DAB_K / 2) * st;
    for (int c = 0; c < DAB_K; c++, ph += st) {
        if (c == DAB_K / 2) ph += st;
        int32_t a = y[2 * c], b = y[2 * c + 1];
        uint32_t t = g_rot[ph >> 24];
        y[2 * c] = (int16_t)((a * RE(t) - b * IM(t)) >> 15); y[2 * c + 1] = (int16_t)((a * IM(t) + b * RE(t)) >> 15);
    }
}

/* A symbol's carriers turned (as turned() does) and set against what the way does to them: p and q are then twice the logarithm of how
 * much more likely the one sign is than the other. way: what they say about the way is taken in, one symbol of a record */
typedef uint32_t __attribute__((may_alias)) two_t;
static void bits(dabs_t *d, int16_t *y, double a0, double step, int way)
{
    uint32_t st = (uint32_t)(int64_t)llrint(step * 65536), ph = (uint32_t)(int64_t)llrint(a0 * 65536) - (uint32_t)(DAB_K / 2) * st;
    two_t *o = (two_t *)(void *)y;
    const two_t *u = (const two_t *)(const void *)d->g;
    for (int c = 0; c < DAB_K; c++, ph += st) {
        if (c == DAB_K / 2) ph += st;
        uint32_t v = o[c], t = g_rot[ph >> 24], g = u[c];
        int32_t a = (bb(v, t) - tt(v, t)) >> 15, b = tba(v, t, bt(v, t)) >> 15;
        int32_t p = (bb((uint32_t)a, g) >> 14) + (bt((uint32_t)b, g) >> 14), q = (bb((uint32_t)b, g) >> 14) - (bt((uint32_t)a, g) >> 14);
        if (p > 2000) p = 2000; else if (p < -2000) p = -2000;
        if (q > 2000) q = 2000; else if (q < -2000) q = -2000;
        o[c] = ((uint32_t)p & 0xffff) | (uint32_t)q << 16;
        if (!way) continue;
        int32_t x = a, z = b;
        if ((p < 0 ? -p : p) >= (q < 0 ? -q : q)) { if (p < 0) { x = -a; z = -b; } } else if (q > 0) { x = b; z = -a; } else { x = -b; z = a; }
        d->h[c][0] += (x * 256 - d->h[c][0]) >> 5; d->h[c][1] += (z * 256 - d->h[c][1]) >> 5;
        d->p[c] += (uint32_t)((int32_t)((uint32_t)(a * a + b * b) - d->p[c]) >> 5);
    }
}

/* what is made of h and p for use: a sixteenth of the carriers, or (-1) all */
static void ready(dabs_t *d, int which)
{
    enum { M = DAB_K / 16 };
    uint32_t ss = 0, nn = 0;
    if (which < 0 || !which) d->cs = d->cn_ = 0;
    for (int c = which < 0 ? 0 : which * M, e = which < 0 ? DAB_K : c + M; c < e; c++) {
        int32_t hr = d->h[c][0] >> 8, hi = d->h[c][1] >> 8, m;
        uint32_t s = (uint32_t)(hr * hr + hi * hi), p = d->p[c], n = p > s ? p - s : 0;
        ss += s >> 8; nn += n >> 8;
        if (n < p / 24 + 1) n = p / 24 + 1;
        /* 2 * 16 h / n, with 14 bits more */
        int up = __builtin_clz(n);
        uint32_t f = 0xffffffffu / ((n << up) >> 16);                   /* 2^48 / (n << up): 2^16 .. 2^17 */
        for (int j = 0; j < 2; j++) {
            int64_t v = (int64_t)(j ? hi : hr) * f;
            v = up > 29 ? v << (up - 29) : v >> (29 - up);
            d->g[c][j] = (int16_t)(v > 32000 ? 32000 : v < -32000 ? -32000 : v);
        }
        d->ha[c] = angle(hr, hi, &m);
        uint32_t r = s >= 3 * n ? 24 : (s << 3) / n;
        d->rel[c] = (uint8_t)r;
    }
    d->cs += ss; d->cn_ += nn;
    if ((which < 0 || which == 15) && d->cn_ && d->cs) d->cn = 10 * log10((double)d->cs / d->cn_);
}

static double middle(double *q, int n)
{
    for (int i = 1; i < n; i++) { double v = q[i]; int j = i; for (; j > 0 && q[j - 1] > v; j--) q[j] = q[j - 1]; q[j] = v; }
    return n & 1 ? q[n / 2] : (q[n / 2 - 1] + q[n / 2]) / 2;
}
int dabs_learn(dabs_t *d, const uint32_t *ring, uint32_t at, uint32_t mask, int n, int frame, int64_t t_us)
{
    if (d->learnt >= DABS_LEARN) return 1;
    double g = place(d, frame, 0, t_us), rest;
    if (!d->learnt) {                                   /* how strong it is: the pairs, turned, become 180 (r.m.s.) */
        double s = 0;
        for (int i = 32; i < n; i += 4) { uint32_t x = ring[(at + (uint32_t)i) & mask]; s += (double)(bb(x, x) >> 1) + (double)(tt(x, x) >> 1); }
        s = 180 * 16384 / sqrt(s / ((n - 32) / 4 + 1) + 1);
        if (s > 32767) s = 32767;
        for (int i = 0; i < 256; i++) d->rot[i] = PACK(lrint(s * cos(2 * M_PI * i / 256)), lrint(s * sin(2 * M_PI * i / 256)));
        memset(d->h, 0, sizeof d->h); memset(d->p, 0, sizeof d->p);
    }
    int16_t *v = d->y[0];
    if (symbol(d, ring, at, mask, n, g, v, &rest, 1, 1)) { d->short_++; return 0; }
    turned(v, 0, rest * 65536 / DABS_N);
    int64_t cr = 0, ci = 0;
    for (int c = 0; c < DAB_K; c++) {
        int32_t a = v[2 * c], b = v[2 * c + 1], x = a, z = b;
        switch (d->ref[c]) { case 1: x = b; z = -a; break; case 2: x = -a; z = -b; break; case 3: x = -b; z = a; break; }
        v[2 * c] = (int16_t)x; v[2 * c + 1] = (int16_t)z;
        if (c >= 8 && (c < DAB_K / 2 || c >= DAB_K / 2 + 8)) {
            int32_t a8 = v[2 * c - 16], b8 = v[2 * c - 15];
            cr += (int64_t)x * a8 + (int64_t)z * b8; ci += (int64_t)z * a8 - (int64_t)x * b8;
        }
    }
    double st = atan2((double)ci, (double)cr) / (2 * M_PI) / 8;         /* turns a carrier: the piece began st * N pairs too late for what was thought */
    d->slip = -st * DABS_N / (DABS_FS * 1e-6);
    if (!d->learnt) d->epoch += d->slip;                /* (h is kept with no turn from carrier to carrier) */
    turned(v, 0, -st * 65536);
    double pr = 1, pi = 0;
    if (d->learnt) {
        cr = ci = 0;
        for (int c = 0; c < DAB_K; c++) {
            int32_t hr = d->h[c][0] >> 8, hi = d->h[c][1] >> 8;
            cr += (int64_t)v[2 * c] * hr + (int64_t)v[2 * c + 1] * hi; ci += (int64_t)v[2 * c + 1] * hr - (int64_t)v[2 * c] * hi;
        }
        double r = hypot((double)cr, (double)ci);
        if (r > 0) { pr = cr / r; pi = -ci / r; }
    }
    int32_t co = (int32_t)lrint(pr * 32767), s = (int32_t)lrint(pi * 32767), k = d->learnt + 1;
    for (int c = 0; c < DAB_K; c++) {
        int32_t a = v[2 * c], b = v[2 * c + 1], x = (a * co - b * s) >> 7, z = (a * s + b * co) >> 7;
        d->h[c][0] += (x - d->h[c][0]) / k; d->h[c][1] += (z - d->h[c][1]) / k;
        d->p[c] += (uint32_t)((int32_t)((uint32_t)(a * a + b * b) - d->p[c]) / k);
    }
    d->was[d->learnt][0] = frame; d->was[d->learnt][1] = d->epoch + (d->learnt ? d->slip : 0);
    if (++d->learnt < DABS_LEARN) return 0;
    /* a line through them: the epoch, and how much longer or shorter a frame is by this clock */
    double q[DABS_LEARN * (DABS_LEARN - 1) / 2], b;     /* (the middle one of the slopes between any two, and of what is left: a record whose time is wrong does nothing) */
    int m = 0;
    for (int i = 0; i < DABS_LEARN; i++) for (int j = 0; j < i; j++) if (d->was[i][0] != d->was[j][0]) q[m++] = (d->was[i][1] - d->was[j][1]) / (d->was[i][0] - d->was[j][0]);
    b = m ? middle(q, m) : 0;
    for (int i = 0; i < DABS_LEARN; i++) q[i] = d->was[i][1] - b * d->was[i][0];
    d->epoch = middle(q, DABS_LEARN); d->per += b;
    d->fc += atan2((double)d->gi, (double)d->gr) / (2 * M_PI) * (DABS_FS / (double)DABS_N);
    ready(d, -1);
    return 1;
}

/* ----------------------------------------------------------- out of the bits */
/* A step of the Viterbi decoder. The states' sums are 16 bits, two in a word, and
 * always positive: 2 j and 2 j + 1 are beside each other and both lead to j and
 * j + 32, one with the step's value added and the other with it taken away, so
 * one addition does both. v[]: that value for the coder's bits (first, second,
 * third) 000, 001, 010, 011; for the other four it is the same with the other
 * sign. The coder's bits for state 2 j and a 0 (the polynomials 133, 171, 145): */
#define OUT(j) ((__builtin_parity(2 * (j) & 0133) << 2) | (__builtin_parity(2 * (j) & 0171) << 1) | __builtin_parity(2 * (j) & 0145))
#define STEP(j) { \
        uint32_t p_ = a[j], u_, w_; \
        if (OUT(j) < 4) { u_ = p_ + v[OUT(j) & 3]; w_ = p_ - v[OUT(j) & 3]; } \
        else { u_ = p_ - v[~OUT(j) & 3]; w_ = p_ + v[~OUT(j) & 3]; } \
        if ((int32_t)u_ > (int32_t)(u_ << 16)) { u_ >>= 16; lo |= 1u << (j); } \
        b[j] = (uint16_t)u_; \
        if ((int32_t)w_ > (int32_t)(w_ << 16)) { w_ >>= 16; hi |= 1u << (j); } \
        b[(j) + 32] = (uint16_t)w_; \
    }
#define STEP4(j) STEP(j) STEP((j) + 1) STEP((j) + 2) STEP((j) + 3)
static void step(const two_t *a, uint16_t *b, int s0, int s1, int s2, uint32_t dec[2])
{
    uint32_t lo = 0, hi = 0, v[4];
#define BOTH(x) ((uint32_t)(x) - ((uint32_t)(x) << 16))
    v[0] = BOTH(s0 + s1 + s2); v[1] = BOTH(s0 + s1 - s2); v[2] = BOTH(s0 - s1 + s2); v[3] = BOTH(s0 - s1 - s2);
#undef BOTH
    STEP4(0) STEP4(4) STEP4(8) STEP4(12) STEP4(16) STEP4(20) STEP4(24) STEP4(28)
    dec[0] = lo; dec[1] = hi;
}

/* the station's frame in soft bits (> 0: a 0) to bytes */
static void viterbi(dabs_t *d, const int8_t *soft, uint8_t *out)
{
    /* The smallest sum never falls, the largest grows by 508 a step at most, and
     * no two are more than 6 * 2 * 508 apart. So with the first state put back to
     * MID every 32 steps they stay between 600 and 29100. */
    enum { MID = 6700, FAR = 6000 };
    const unsigned n = (unsigned)d->kbps * 24, all = n + 6;
    int l[2], pi[2];
    if (parts(d, l, pi)) return;
    uint8_t m1[8], m2[8];
    for (int t = 0; t < 8; t++) { m1[t] = (uint8_t)sent(pi[0], t); m2[t] = (uint8_t)sent(pi[1], t); }
    uint16_t m[2][64] __attribute__((aligned(4))), *a = m[0], *b = m[1];
    for (int i = 0; i < 64; i++) a[i] = i ? MID : MID + FAR;
    for (unsigned t = 0; t < all; t++) {
        int k = t >= n ? 3 : (t < (unsigned)l[0] * 32 ? m1 : m2)[t & 7];
        int s0 = *soft++, s1 = k & 2 ? *soft++ : 0, s2 = k & 4 ? *soft++ : 0;
        if (k & 8) s0 += *soft++;           /* (the fourth bit is made as the first one is) */
        if (!(t & 31)) { uint16_t f = (uint16_t)(a[0] - MID); if (t) for (int i = 0; i < 64; i++) a[i] = (uint16_t)(a[i] - f); }
        step((const two_t *)a, b, s0, s1, s2, d->dec[t]);
        uint16_t *y = a; a = b; b = y;
    }
    memset(out, 0, n / 8);
    int s = 0;
    for (unsigned t = all; t-- > 0; ) {
        if (t < n && s >> 5) out[t >> 3] |= (uint8_t)(0x80 >> (t & 7));
        s = (s << 1 & 63) | (int)(d->dec[t][s >> 5] >> (s & 31) & 1);
    }
    for (unsigned i = 0; i < n / 8; i++) out[i] ^= g_mix[i];
}

/* GF(256), x^8 + x^4 + x^3 + x^2 + 1 */
static uint8_t g_ex[512], g_lg[256];
static inline uint8_t gm(uint8_t a, uint8_t b) { return a && b ? g_ex[g_lg[a] + g_lg[b]] : 0; }
int dabs_rs(uint8_t *c, int step)
{
    enum { N = 120, R = 10 };
    if (!g_ex[0]) {
        for (int i = 0, x = 1; i < 255; i++) { g_ex[i] = g_ex[i + 255] = (uint8_t)x; g_lg[x] = (uint8_t)i; x = x << 1 ^ (x & 0x80 ? 0x11d : 0); }
    }
    uint8_t s[R], any = 0;
    for (int i = 0; i < R; i++) {
        uint8_t v = 0;
        for (int j = 0; j < N; j++) v = (uint8_t)(gm(v, g_ex[i]) ^ c[j * step]);
        any |= s[i] = v;
    }
    if (!any) return 0;
    /* Berlekamp and Massey */
    uint8_t la[R + 1] = { 1 }, b[R + 1] = { 1 }, t[R + 1], bb = 1;
    int len = 0, m = 1;
    for (int k = 0; k < R; k++) {
        uint8_t dl = s[k];
        for (int i = 1; i <= len; i++) dl ^= gm(la[i], s[k - i]);
        if (!dl) { m++; continue; }
        uint8_t f = gm(dl, g_ex[255 - g_lg[bb]]);
        memcpy(t, la, sizeof t);
        for (int i = 0; i + m <= R; i++) la[i + m] ^= gm(f, b[i]);
        if (2 * len <= k) { len = k + 1 - len; memcpy(b, t, sizeof b); bb = dl; m = 1; } else m++;
    }
    if (len > R / 2) return -1;
    uint8_t om[R] = { 0 };
    for (int i = 0; i < R; i++) for (int j = 0; j <= i && j <= len; j++) om[i] ^= gm(la[j], s[i - j]);
    int at[R / 2], n = 0;
    uint8_t by[R / 2];
    for (int j = 0; j < N; j++) {                       /* place j from the end */
        int xi = (255 - j) % 255;
        uint8_t v = 0, nu = 0, de = 0;
        for (int i = len; i >= 0; i--) v = (uint8_t)(gm(v, g_ex[xi]) ^ la[i]);
        if (v) continue;
        if (n == len) return -1;
        for (int i = R - 1; i >= 0; i--) nu = (uint8_t)(gm(nu, g_ex[xi]) ^ om[i]);
        for (int i = 1; i <= len; i += 2) de ^= gm(la[i], g_ex[xi * (i - 1) % 255]);
        if (!de) return -1;
        at[n] = N - 1 - j; by[n++] = gm(gm(nu, g_ex[255 - g_lg[de]]), g_ex[j]);
    }
    if (n != len) return -1;
    for (int i = 0; i < n; i++) c[at[i] * step] ^= by[i];
    return n;
}

static int fire(const uint8_t *b)                       /* the header's own checksum */
{
    uint32_t c = 0;
    int any = 0;
    for (int i = 0; i < 11; i++) any |= b[i];
    for (int i = 2; i < 11; i++) { c ^= (uint32_t)b[i] << 8; for (int k = 0; k < 8; k++) c = c & 0x8000 ? (c << 1 ^ 0x782f) & 0xffff : c << 1; }
    return any && c == ((uint32_t)b[0] << 8 | b[1]);
}

/* five frames of the station that may be a superframe. 1: it is one */
static int super(dabs_t *d, uint8_t *b)
{
    int cols = d->kbps / 8, size = cols * 110, bad = 0;
    uint8_t head[11];
    memcpy(head, b, sizeof head);
    /* the header is in the first bytes of as many code words: cheap to see without them, when it came right */
    if (!d->sync && !fire(head)) {
        static uint8_t col[120];
        for (int i = 0; i < 11; i++) {
            int w = i % cols;
            for (int j = 0; j < 120; j++) col[j] = b[w + j * cols];
            if (i < cols && dabs_rs(col, 1) < 0) return 0;
            if (i < cols) for (int j = 0; w + j * cols < 11; j++) head[w + j * cols] = col[j];
        }
        if (!fire(head)) return 0;
    }
    for (int w = 0; w < cols; w++) { int e = dabs_rs(b + w, cols); if (e < 0) bad++; else d->fixed += e; }
    if (!fire(b)) return 0;
    dabs_au_t a = { .rate48 = b[2] >> 6 & 1, .sbr = b[2] >> 5 & 1, .stereo = b[2] >> 4 & 1, .ps = b[2] >> 3 & 1, .mps = b[2] & 7 };
    int n = a.rate48 ? a.sbr ? 3 : 6 : a.sbr ? 2 : 4, at[8];
    at[0] = n == 2 ? 5 : n == 3 ? 6 : n == 4 ? 8 : 11;
    for (int i = 1, p = 24; i < n; i++, p += 12) at[i] = p & 7 ? (b[p >> 3] & 15) << 8 | b[(p >> 3) + 1] : b[p >> 3] << 4 | b[(p >> 3) + 1] >> 4;
    at[n] = size;
    a.of = (uint8_t)n;
    for (int i = 0; i < n; i++) {
        int len = at[i + 1] - at[i] - 2, ok = at[i] >= at[0] && at[i + 1] <= size && len > 0;
        if (ok) ok = dab_crc(b + at[i], len) == (b[at[i] + len] << 8 | b[at[i] + len + 1]);
        a.n = (uint8_t)i;
        if (ok) d->units++; else d->badunits++;
        if (d->unit) d->unit(d->who, &a, ok ? b + at[i] : NULL, ok ? len : 0);
    }
    if (bad) d->badsupers++;
    d->supers++;
    return 1;
}

/* the station's bits of part no (NULL: it is not there): the oldest frame that is complete now is worked out */
static void part(dabs_t *d, int no, const int8_t *bits)
{
    static const uint8_t LATE[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
    int n = d->ncu * 64, bytes = d->kbps * 3;
    /* the bits i, i + 16 ... are sent LATE[i] parts before the last ones of their frame: at once to where they are read in a row */
    for (int j = 0; j < 16; j++) {
        int8_t *to = d->ti + (size_t)(((no + 15 - LATE[j]) & 15) * n);
        if (bits) for (int i = j; i < n; i += 16) to[i] = bits[i];
        else for (int i = j; i < n; i += 16) to[i] = 0;
    }
    if (++d->nparts < 16) return;
    if (d->nfr == 5) { memmove(d->fr, d->fr + bytes, (size_t)(4 * bytes)); d->nfr = 4; }
    viterbi(d, d->ti + (size_t)((no & 15) * n), d->fr + d->nfr++ * bytes);
    if (d->nfr < 5) return;
    static uint8_t b[5 * 384 * 3];
    memcpy(b, d->fr, (size_t)(5 * bytes));
    if (super(d, b)) { d->sync = 1; d->nfr = 0; return; }
    if (d->sync) {                                      /* it was here before: one that is lost altogether */
        d->badsupers++;
        if (d->unit) d->unit(d->who, NULL, NULL, 0);
        if (++d->sync > 8) d->sync = 0;
        d->nfr = 0;
    }
}

/* ------------------------------------------------------------------ a record */
/* A symbol that is stronger than the others (sum: of its carriers) has a click in it, from a switch or a motor: the noise is larger by all that
 * is more, and its bits say that much less. 256: as much as always */
static int trusted(dabs_t *d, float sum)
{
    float r = d->mean > 0 ? sum / d->mean : 1;
    if (d->mean <= 0) d->mean = sum; else d->mean += (r > 1.5f ? 0.5f * d->mean : sum - d->mean) / 64;
    if (r * r < 1.3f) return 256;
    d->clicks++;
    return (int)(256 / (1 + (r * r - 1) * (1 + powf(10, (float)d->cn / 10))));
}
/* How much less the bits of a symbol say than as a rule, because there is more noise in it (the scope's own network traffic does that, for
 * a part of a symbol): 256, or less. Its carriers lie at the four corners; how far they are off the axis they are nearest to says it, and FOLD
 * takes out that a carrier with much noise is nearest to a wrong one */
static int calm(dabs_t *d, const int16_t *y)
{
    static const float FOLD[][2] = { { 0, 0 }, { .0291f, .03f }, { .0562f, .06f }, { .08f, .09f }, { .1057f, .13f }, { .121f, .16f }, { .1372f, .2f }, { .1526f, .25f }, { .1642f, .3f },
        { .1801f, .4f }, { .1903f, .5f }, { .2021f, .7f }, { .2104f, 1 }, { .2185f, 2 } };
    float m = 0, o = 0;
    for (int c = d->records & 7; c < DAB_K; c += 128) {
        int32_t m1 = 0, o1 = 0;
        for (int e = c; e < c + 128 && e < DAB_K; e += 8) {
            int32_t p = y[2 * e] < 0 ? -y[2 * e] : y[2 * e], q = y[2 * e + 1] < 0 ? -y[2 * e + 1] : y[2 * e + 1], hi = p > q ? p : q, lo = p > q ? q : p;
            m1 += hi * hi >> 4; o1 += lo * lo >> 4;
        }
        m += (float)m1; o += (float)o1;
    }
    float r = m > 0 ? o / m : 0, s = 2;
    for (unsigned i = 1; i < sizeof FOLD / sizeof FOLD[0]; i++)
        if (r < FOLD[i][0]) { s = FOLD[i - 1][1] + (r - FOLD[i - 1][0]) * (FOLD[i][1] - FOLD[i - 1][1]) / (FOLD[i][0] - FOLD[i - 1][0]); break; }
    d->syms++;
    if (d->calm <= 0) d->calm = s; else d->calm += ((s > 1.5f * d->calm ? 1.5f * d->calm : s) - d->calm) / 64;
    if (s < 1.25f * d->calm) return 256;
    if (s > 1.5f * d->calm) d->noisy++;
    return (int)(256 * d->calm / s);
}
/* the sums of 16 carriers, turned by a4 a carrier (65536 * 256 a turn), added up */
#define NB (DAB_K / 16)
static void along(const int16_t b[NB][2], int32_t a16, int32_t o[2])
{
    int32_t x = 0, z = 0;
    uint32_t st = (uint32_t)a16 * 256, ph = (uint32_t)(-(NB / 2) * a16 + a16 / 2) * 256;
    for (int i = 0; i < NB; i++, ph += st) {
        uint32_t t = g_rot[ph >> 24];
        int32_t r = b[i][0], j = b[i][1];
        x += (r * RE(t) - j * IM(t)) >> 6; z += (r * IM(t) + j * RE(t)) >> 6;
    }
    o[0] = x; o[1] = z;
}
static inline int32_t size(const int32_t o[2])          /* about: 4 % */
{
    int32_t x = o[0] < 0 ? -o[0] : o[0], z = o[1] < 0 ? -o[1] : o[1], hi = x > z ? x : z, lo = x > z ? z : x;
    return lo * 2 > hi ? hi - (hi >> 3) + (lo >> 1) : hi + (lo >> 3);
}
static inline int lse(int x, int y)                     /* ln(exp x + exp y), 16 = 1 */
{
    int a = x > y ? x - y : y - x;
    return (x > y ? x : y) + (a < 64 ? g_lse[a] : 0);
}
static inline int lse2(int x, int y) { return lse(x < 0 ? -x : x, y < 0 ? -y : y); }

int dabs_cut(dabs_t *d, const uint32_t *ring, uint32_t at, uint32_t mask, int n, int no, int64_t t_us)
{
    enum { STEPS = 65 };
    const int l0 = 4 + 18 * (no & 3) + d->first - 1, ns = d->count + 1;
    static int16_t blk[DABS_SYMS][NB][2];
    DABS_TICK(9);
    double rest = 0, g = place(d, no >> 2, l0, t_us);
    if (d->no >= 0 && no - d->no > 1) for (int k = no - d->no > 40 ? 40 : no - d->no; k > 1; k--) part(d, no - k + 1, NULL);
    if (d->learnt < DABS_LEARN) return -1;
    d->no = no;
    int gone = 0;
    for (int k = 0; k < ns && !gone; k++) gone = symbol(d, ring, at, mask, n, g + k * SYM, d->y[k], &rest, k || ns < 3, 0) != 0;
    if (gone) { d->short_++; part(d, no, NULL); return -1; }
    DABS_TICK(2);
    /* The angles four times: the data are gone from them, and what is left is the same for all carriers but for a slope. A quarter of the
     * carriers says that well enough, others with each record */
    double r0[DABS_SYMS];
    int trust[DABS_SYMS], sure = 0;                     /* sure: the symbol with the least noise */
    for (int k = 0; k < ns; k++) {
        const int16_t *y = d->y[k] + 2 * (d->records & 3);
        double u = g + k * SYM + GUARD;
        r0[k] = u - (floor(u) - BACK);
        uint32_t st = (uint32_t)(int64_t)llrint(r0[k] * 65536 / DABS_N * 65536), ph = ((uint32_t)(d->records & 3) - (uint32_t)(DAB_K / 2)) * st;
        uint32_t par = (l0 + k) & 1 ? 8192 : 0;
        const uint16_t *ha = d->ha + (d->records & 3);
        const uint8_t *rel = d->rel + (d->records & 3);
        uint32_t sum = 0;
        for (int c = 0; c < DAB_K; c += 8) sum += (uint32_t)((y[2 * c] < 0 ? -y[2 * c] : y[2 * c]) + (y[2 * c + 1] < 0 ? -y[2 * c + 1] : y[2 * c + 1]));
        trust[k] = trusted(d, (float)sum);
        if (trust[k] > trust[sure]) sure = k;
        int32_t f = (int32_t)((16 << 16) / (sum / (DAB_K / 8) + 1));
        for (int b = 0, c = 0; b < NB; b++) {
            int32_t sr = 0, si = 0, m;
            if (b == NB / 2) ph += st;
            for (int j = 0; j < 4; j++, c += 4, ph += 4 * st) {
                uint32_t a = (uint32_t)(angle(y[2 * c], y[2 * c + 1], &m) + (ph >> 16) - ha[c] - par) * 4, t = g_rot[(uint16_t)a >> 8];
                int32_t w = m * f >> 16;
                if (w > 24) w = 24;
                w = w * w * rel[c] >> 5;
                sr += w * RE(t) >> 6; si += w * IM(t) >> 6;
            }
            blk[k][b][0] = (int16_t)(sr >> 9); blk[k][b][1] = (int16_t)(si >> 9);
        }
    }
    DABS_TICK(3);
    double s0 = 0;
    int32_t best = -1, val[STEPS];
    int bi = 0, bn = 0;
    static float re[DABS_SYMS], im[DABS_SYMS];
    for (int i = 0; i < STEPS; i += 2) {                /* -4 .. 4 pairs: every second step with one symbol, then around the best one with all */
        int32_t o[2], v;
        along(blk[sure], (int32_t)(-4LL * (i - STEPS / 2) * 2 * 65536 * 256 / DABS_N), o);
        if ((v = size(o)) > best) { best = v; bn = i; }
    }
    best = -1;
    for (int i = bn > 2 ? bn - 2 : 0; i <= bn + 2 && i < STEPS; i++) {
        val[i] = 0;
        for (int k = 0; k < ns; k++) { int32_t o[2]; along(blk[k], (int32_t)(-4LL * (i - STEPS / 2) * 2 * 65536 * 256 / DABS_N), o); val[i] += size(o) >> 3; }
        if (val[i] > best) { best = val[i]; bi = i; }
    }
    s0 = (bi - STEPS / 2) * 0.125;
    if (bi > 0 && bi < STEPS - 1 && bi > bn - 2 && bi < bn + 2) { double a = val[bi - 1], b = val[bi], c = val[bi + 1], q = a - 2 * b + c; if (q < 0) s0 += 0.125 * 0.5 * (a - c) / q; }
    for (int k = 0; k < ns; k++) {
        int32_t o[2];
        along(blk[k], (int32_t)lrint(-4 * s0 * 16 * 65536 / DABS_N * 256), o);
        re[k] = (float)o[0]; im[k] = (float)o[1];
    }
    DABS_TICK(4);
    double cp = 0, turns = 0;
    d->clicked = 0;
    int far = d->records % ns;
    for (int k = 0; k < ns; k++) {
        double a = atan2(im[k], re[k]) / (2 * M_PI) / 4;                /* turns, but for a quarter */
        if (k) { a -= 0.25 * nearbyint((a - cp) / 0.25); turns += a - cp; }
        cp = a;
        bits(d, d->y[k], (-a - ((l0 + k) & 1 ? 0.125 : 0)) * 65536, (r0[k] - s0) * 65536 / DABS_N, k == far && trust[k] == 256);
        int w = calm(d, d->y[k]);
        if (trust[k] < 256) { d->clicked = 1; if (w > trust[k]) w = trust[k]; }
        if (w < 256) for (int c = 0; c < 2 * DAB_K; c++) d->y[k][c] = (int16_t)(d->y[k][c] * w >> 8);
    }
    DABS_TICK(5);
    /* the station's bits of each symbol, from the change since the one before: carrier by carrier, as they lie in the memory */
    for (int k = 1; k < ns; k++) {
        const int16_t *y1 = d->y[k - 1], *y2 = d->y[k];
        int8_t *o = d->bits + (k - 1) * 2 * DAB_K;
        int odd = (l0 + k) & 1, from = (d->start - 48 * d->first) * 64 - (k - 1) * 2 * DAB_K, to = from + d->ncu * 64;
        int first = from < DAB_K, second = to > DAB_K;      /* the bits of the one part of each carrier, of the other */
        for (int c = 0; c < DAB_K; c++, y1 += 2, y2 += 2) {
            int i = d->bit[c], p1 = y1[0], q1 = y1[1], p2 = y2[0], q2 = y2[1];
            int m0 = lse2(p1 + p2, q1 + q2), m1 = lse2(p1 + q2, q1 - p2), m2 = lse2(p1 - p2, q1 - q2), m3 = lse2(p1 - q2, q1 + p2);
            if (first) { int r = (odd ? lse(m0, m3) - lse(m1, m2) : lse(m0, m1) - lse(m2, m3)) >> 1; o[i] = (int8_t)(r > 127 ? 127 : r < -127 ? -127 : r); }
            if (second) { int j = (odd ? lse(m0, m1) - lse(m2, m3) : lse(m1, m2) - lse(m0, m3)) >> 1; o[i + DAB_K] = (int8_t)(j > 127 ? 127 : j < -127 ? -127 : j); }
        }
    }
    DABS_TICK(6);
    d->records++;
    ready(d, d->records & 15);
    DABS_TICK(7);
    /* the clocks drift apart by some millionths, and the frequency a little */
    if (trust[sure] == 256) {
        d->slip = -s0 / (DABS_FS * 1e-6);
        d->epoch += 0.05 * d->slip;
        d->per += 0.0005 * d->slip;
    }
    if (ns > 1 && !d->clicked) d->fc += 0.02 * turns / (ns - 1) / (DAB_L / (double)DAB_RATE);
    part(d, no, d->bits + (d->start - 48 * d->first) * 64);
    DABS_TICK(8);
    return 0;
}

/* The silence before a frame (1297 us) in n pairs, 2.5 million a second: the pair where it starts, or -1. The power in it must be under
 * seven tenths of the power on each side of it: a block that can be received at all does that */
int dabs_silence(const uint32_t *ring, uint32_t at, uint32_t mask, int n)
{
    enum { B = 64, W = 46, SIDE = 6, LONG = 3242 };         /* pairs a step; steps in the window, a bit less than the silence, and at least so many on each side */
    static uint32_t e[512];
    int nb = n / B, sh = 0, best = 0;
    int32_t hi = 1;
    uint64_t all = 0, win = 0, left = 0, least;
    if (nb > 512) nb = 512;
    if (nb < W + 2 * SIDE) return -1;
    for (int j = 0; j < n; j += 7) { int32_t v = abs(RE(ring[(at + (uint32_t)j) & mask])); if (v > hi) hi = v; }
    while (hi >> sh > 2000) sh++;
    for (int b = 0; b < nb; b++) {
        uint32_t s = 0;
        for (int j = 0; j < B; j += 2) {
            uint32_t p = ring[(at + (uint32_t)(b * B + j)) & mask];
            int32_t u = RE(p) >> sh, v = IM(p) >> sh;
            if (u > 5000 || u < -5000) u = 5000;            /* (32 pairs of these still fit in 32 bits) */
            if (v > 5000 || v < -5000) v = 5000;
            s += (uint32_t)(u * u) + (uint32_t)(v * v);
        }
        e[b] = s; all += s;
        if (b < W) win += s;
    }
    least = UINT64_MAX;
    for (int b = W; b < nb - SIDE; b++) {
        win += e[b]; win -= e[b - W];
        if (win < least && b - W + 1 >= SIDE) { least = win; best = b - W + 1; }
    }
    for (int b = 0; b < best; b++) left += e[b];
    if (least * 10 * (uint64_t)best >= left * 7 * W || least * 10 * (uint64_t)(nb - W - best) >= (all - left - least) * 7 * W) return -1;
    return best * B - (LONG - W * B) / 2;
}
