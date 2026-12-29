/* cvbs.c - composite video: levels, syncs, fields, colour (cvbs.h, docs/VIDEO_IN.md).
 *
 * Integers where it runs for every sample or pixel (the processor has no
 * floating point unit), floats once a piece or for a few of its lines. Places
 * within a piece are samples in Q12, places in the stream doubles.
 *
 * What the scope's processor (ARM926, 408 MHz) taught, measured there: a word
 * that is not in the cache (16 KB) costs as much as 70 instructions, and
 * writing does not bring it there. Hence few and small tables, one load a
 * sample, a line of pixels put together in the cache and copied in one go;
 * and three loops in its own language, each with the same thing in C beside
 * it, bit for bit (a PC runs that one, and tests/tv/arm.sh compares them). */
#include "cvbs.h"
#include "tvmath.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define Q     4096
#define MAXP  160                                /* pulses in a piece (49 lines of 10 MSa/s: up to 2 a line around a vertical sync) */
#define MAXL  96
#define LMAX  1900                               /* samples of a line's picture at most (31 MSa/s, 52.6 us, and the filters) */
#define CELLS (TV_W / 4)                         /* SECAM: a colour for four pixels */
#define PAIRS (TV_W / 2)                         /* PAL, NTSC: for two */

#define FSC_PAL   4433618.75
#define FSC_NTSC  3579545.4545
#define FSC_PALM  3575611.49                     /* PAL with 525 lines (Brazil) and with 625 at 3.58 MHz (Argentina) */
#define FSC_PALN  3582056.25
#define F_DB      4250000.0                      /* SECAM: the two subcarriers at rest */
#define F_DR      4406250.0
#define FSC_SECAM ((F_DB + F_DR) / 2)

typedef struct { int32_t t0, t1; int kind; float tip; } cpulse_t;     /* t0 -1: it began before the piece; t1 -1: it has not ended; tip: its bottom's level, -1: too short to say */
enum { PK_NONE, PK_H, PK_E, PK_B };

typedef struct {
    int32_t s;                                   /* the line's start, Q12 */
    int k;                                       /* which line of the piece */
    int row;                                     /* of the frame, -1: not in the picture */
    uint32_t fld;
    int sw;                                      /* PAL: 1 V as it is, -1 turned round; SECAM: 1 Db, -1 Dr; NTSC 1 */
    int32_t zr, zi;                              /* the burst against the subcarrier's phase: sum of v e^-j psi */
    uint32_t th;                                 /* the subcarrier's phase, Q32 */
} cline_t;

/* 5 and 6 bits of a level: a pixel's luminance (-192 .. 960, 0 being 128 below black) and what the colour adds (0 .. 511, 256
 * being nothing) added up are the place in the first half; green's table is the second one */
#define TPX   1664
static uint8_t g_px[2 * TPX];
static uint32_t g_cs[512];                       /* cos in the lower half, sin in the upper one, Q15: a turn in 256; then the same with the halves changed */

static void tables(void)
{
    if (g_cs[0]) return;
    for (int i = 0; i < TPX; i++) {
        int v = i - 192 - 128 - 256;
        v = v < 0 ? 0 : v > 255 ? 255 : v;
        g_px[i] = (uint8_t)(v >> 3); g_px[i + TPX] = (uint8_t)(v >> 2);
    }
    for (int i = 0; i < 256; i++) {
        int c = (int)lrint(cos(2 * M_PI * i / 256) * 32767), q = (int)lrint(sin(2 * M_PI * i / 256) * 32767);
        g_cs[i] = (uint32_t)(c & 0xFFFF) | (uint32_t)q << 16; g_cs[i + 256] = g_cs[i] << 16 | g_cs[i] >> 16;
    }
}

/* --------------------------------------------------------------- setup */
/* the filters for the subcarrier f */
static void filters(cv_t *c, double f)
{
    double w = 2 * M_PI * f * c->D / c->fs, m = 0.5 * w;
    /* luminance: 1 at 0 Hz, 0 on the subcarrier, and 1 again half way to it (flatter there than 3 taps would be) */
    double a1 = 2 * cos(w) - 2, a2 = 2 * cos(2 * w) - 2, b1 = 2 * cos(m) - 2, b2 = 2 * cos(2 * m) - 2;
    double det = a1 * b2 - a2 * b1, c1 = -b2 / det, c2 = b1 / det;       /* H(w) - 1 = c1 a1 + c2 a2 = -1, H(m) - 1 = 0 */
    c->c1 = (int)lrint(c1 * 256); c->c2 = (int)lrint(c2 * 256); c->c0 = 256 - 2 * (c->c1 + c->c2);
    c->hp = (float)(2 - 2 * cos(w));
    /* the chroma's window: a zero on twice the subcarrier, up to 0.8 us */
    double f2 = 2 * f / c->fs, best = 1e9;
    int most = (int)(0.8 * c->us), least = (int)(0.45 * c->us + 0.5);
    c->W = most;
    for (int k = least; k <= most; k++) {
        double r = fabs(sin(M_PI * k * f2) / (k * sin(M_PI * f2))) + fabs(sin(M_PI * k * f2 / 2) / (k * sin(M_PI * f2 / 2)));
        if (r < best) { best = r; c->W = k; }
    }
    c->dpsi = (uint32_t)llround((f + c->dfsc) / c->fs * 4294967296.0);
}

static void csys_to(cv_t *c, int sys, double fsc)
{
    if (c->csys == sys && c->fsc == fsc) return;
    c->csys = sys;
    c->fsc = fsc;
    c->dfsc = 0;
    c->sref = 0;
    c->cprev = -1e18;
    if (fsc > 0) filters(c, fsc);
}

void cv_init(cv_t *c, double fs)
{
    cv_t was = *c;
    memset(c, 0, sizeof *c);
    c->sys = was.sys; c->swap = was.swap; c->bright = was.bright; c->contrast = was.contrast; c->sat = was.sat; c->tint = was.tint;
    c->pix = was.pix; c->age = was.age; c->dirty = was.dirty;
    c->geom = was.geom + 1;
    c->fs = fs;
    c->us = fs * 1e-6;
    c->D = fs > 15.6e6 ? (int)lrint(fs / 10.4e6) : 1;
    c->tip = -1;
    c->cprev = -1e18;
    sin_init();
    tables();
    at_init();
}

void cv_break(cv_t *c)
{
    if (c->vlock == 1) c->vlock = 0;
    c->nvh = 0; c->vbad = 0; c->sref = 0; c->cprev = -1e18;
}

const char *cv_sys_name(int sys)
{
    static const char *const N[] = { "Auto", "PAL", "NTSC", "SECAM", "B/W" };
    return N[sys < 0 || sys > 4 ? 0 : sys];
}
double cv_lines(const cv_t *c) { return c->vlock == 1 && c->lh ? c->lh / 2.0 : 0; }
double cv_line_hz(const cv_t *c) { return c->P > 0 ? c->fs / c->P : 0; }
double cv_field_hz(const cv_t *c) { return c->vlock == 1 && c->lh && c->P > 0 ? c->fs / (c->P * c->lh / 2) : 0; }

/* which lines of a field are seen: from `first` half lines after the vertical sync's start on, so many */
static int visible(int lh, int *first)
{
    int l625 = lh >= 574;
    if (first) *first = l625 ? 44 : (lh & 1) ? 33 : 34;
    return l625 ? 288 : 243;
}

/* ---------------------------------------------------------------- syncs */
/* the mean of 4 D samples from x on, times 4 D */
static inline uint32_t sum4(const uint8_t *x)
{
    uint32_t w = ld4(x), h = (w & 0x00FF00FFu) + (w >> 8 & 0x00FF00FFu);
    return (h & 0xFFFF) + (h >> 16);
}

/* where the samples cross T (two of them summed: 2 T), from place `k` on in steps of dir, at most `most`; Q12, -1: nowhere */
static int32_t edge_at(const uint8_t *x, int n, int k, int dir, int most, int T2)
{
    for (int i = 0; i < most; i++, k += dir) {
        if (k < 0 || k + 1 >= n) return -1;
        int v = x[k] + x[k + 1];
        if (v < T2) continue;
        int j = k - dir, u = j < 0 || j + 1 >= n ? v : x[j] + x[j + 1];      /* (u below, v above) */
        int f = v > u ? (v - T2) * Q / (v - u) : 0;
        if (f > Q) f = Q;
        return k * Q - dir * f + Q / 2;
    }
    return -1;
}

/* the sum of block b of 4 D samples */
static inline uint32_t block(const uint8_t *x, int b, int D)
{
    uint32_t s = 0;
    for (int i = 0; i < D; i++) s += sum4(x + 4 * (b * D + i));
    return s;
}

/* the pulses below T: looked for in steps of 4 D samples (so the colour in the picture does not count), their edges then
 * between two samples. With the syncs' depth known (dep > 0) the threshold goes along with them, half way up from the
 * bottom of the last one: under a hum, or after a jump that the scope's AC coupling lets through, they lie elsewhere
 * from line to line. It starts from the lowest place of the first line and a bit */
static int find_pulses(const cv_t *c, const uint8_t *x, int n, float T, float hy, float dep, cpulse_t *p)
{
    const int D = c->D, S = 4 * D, m = n / S;
    if (dep > 0) {
        int q = (int)(70 * c->us) / S;
        uint32_t least = ~0u;
        for (int b = 0; b < q && b < m; b++) { uint32_t s = block(x, b, D); if (s < least) least = s; }
        T = (float)least / (float)S + dep / 2;
    }
    int T2 = (int)lrintf(2 * T);
    uint32_t lo = (uint32_t)lrintf(fmaxf(T - hy, 0) * (float)S), hi = (uint32_t)lrintf((T + hy) * (float)S);
    const int32_t wE = (int32_t)(1.2 * c->us * Q), wH = (int32_t)(3.2 * c->us * Q), wH1 = (int32_t)(8.0 * c->us * Q), wB = (int32_t)(10.0 * c->us * Q);
    int np = 0, in = 0, b0 = 0;
    for (int b = 0; b <= m; b++) {
        uint32_t s = hi + 1;
        if (!in) {
            if (D == 1) {                        /* (between two pulses every second block will do: one that counts is six long or more) */
                const uint8_t *q = x + 4 * b, *e = x + 4 * m;
                while (q < e && (s = sum4(q)) >= lo) q += 8;
                b = (int)(q - x) >> 2;
                if (b >= m) break;
                if (b > 0 && sum4(x + 4 * (b - 1)) < lo) b--;
                in = 1; b0 = b;
                continue;
            }
            if (b < m) s = block(x, b, D);
            if (s < lo) { in = 1; b0 = b; }
            continue;
        }
        if (b < m) s = block(x, b, D);
        if (s <= hi) continue;
        in = 0;
        if (np >= MAXP) break;
        int32_t t0 = -1, t1 = -1;
        if (b0 > 0) t0 = edge_at(x, n, (b0 + 1) * S - 2, -1, 3 * S, T2);
        if (b < m) t1 = edge_at(x, n, (b - 1) * S + 1, 1, 3 * S, T2);
        int32_t w = (t1 >= 0 ? t1 : n * Q) - (t0 >= 0 ? t0 : 0);
        p[np].t0 = t0; p[np].t1 = t1; p[np].tip = -1;
        if (b - b0 >= 4) {                       /* (without its first and last block, where the edges are) */
            uint32_t z = 0;
            int e = b - 1 > b0 + 9 ? b0 + 9 : b - 1;
            for (int j = b0 + 1; j < e; j++) z += block(x, j, D);
            p[np].tip = (float)z / (float)((e - b0 - 1) * S);
            if (dep > 0) {
                T += (p[np].tip + dep / 2 - T) * 0.5f;
                T2 = (int)lrintf(2 * T);
                lo = (uint32_t)lrintf(fmaxf(T - hy, 0) * (float)S); hi = (uint32_t)lrintf((T + hy) * (float)S);
            }
        }
        p[np].kind = w >= wB ? PK_B : t0 < 0 || t1 < 0 ? PK_NONE : w >= wH && w < wH1 ? PK_H : w >= wE && w < wH ? PK_E : PK_NONE;
        np++;
    }
    return np;
}

static float mean_at(const uint8_t *x, int n, int32_t from, int32_t to)    /* Q12; -1: not all of it there */
{
    int a = (from + Q - 1) / Q, b = to / Q;
    if (from < 0 || b >= n || b < a) return -1;
    uint32_t s = 0;
    for (int k = a; k <= b; k++) s += x[k];
    return (float)s / (float)(b - a + 1);
}

/* the sync tip and a threshold without knowing anything: the lowest 3 of 100 places are syncs (7 are); 15 % of all the
 * height above them is half a sync when the picture has white in it, and still inside it when it is black */
static int levels_guess(cv_t *c, const uint8_t *x, int n, float *T, float *hy)
{
    uint16_t h[256];
    memset(h, 0, sizeof h);
    int m = n / 4, acc = 0, lo = 0, hi = 255;
    for (int b = 0; b < m; b++) h[sum4(x + 4 * b) >> 2]++;
    for (; lo < 255; lo++) if ((acc += h[lo]) >= m * 3 / 100) break;
    for (acc = 0; hi > 0; hi--) if ((acc += h[hi]) >= m * 3 / 100) break;
    c->tip = -1;
    if (hi - lo < 10) return -1;
    *T = (float)lo + 0.15f * (float)(hi - lo);
    *hy = 0.03f * (float)(hi - lo) + 0.3f;
    return 0;
}

/* tip and blanking of the line syncs among p */
static int levels_measure(const cv_t *c, const uint8_t *x, int n, const cpulse_t *p, int np, float *tip, float *blk, float *noise)
{
    const int32_t us = (int32_t)(c->us * Q);
    float t = 0, b = 0, v2 = 0;
    int k = 0, kn = 0;
    for (int i = 0; i < np; i++) {
        if (p[i].kind != PK_H) continue;
        float a = mean_at(x, n, p[i].t0 + us, p[i].t0 + us * 7 / 2), d = mean_at(x, n, p[i].t1 + us * 3 / 4, p[i].t0 + us * 9);
        if (a < 0 || d < 0) continue;
        t += a; b += d; k++;
        if (kn < 8) {                            /* the noise: in the sync's bottom, where there is no burst */
            int k0 = (p[i].t0 + us) / Q + 1, k1 = (p[i].t0 + us * 7 / 2) / Q;
            float s = 0;
            for (int j = k0; j <= k1; j++) s += ((float)x[j] - a) * ((float)x[j] - a);
            v2 += s / (float)(k1 - k0 > 0 ? k1 - k0 : 1); kn++;
        }
    }
    if (!k) return -1;
    *tip = t / (float)k; *blk = b / (float)k; *noise = sqrtf(v2 / (float)kn);
    return *blk - *tip >= 5 ? 0 : -1;
}

/* ---------------------------------------------------------------- fields */
static void geometry(cv_t *c, int lh)
{
    int rows = visible(lh, NULL) << (lh & 1);
    c->lh = lh;
    if (rows == c->rows) return;
    c->rows = rows;
    c->geom++;
    if (c->age) memset(c->age, 0, TV_H * sizeof *c->age);
}

/* how many half lines lie between two vertical syncs: the number that all the distances so far are multiples of */
static int fields_vote(const cv_t *c)
{
    int best = 0;
    float bs = 0;
    int32_t D[CV_HIST];
    int nd = 0;
    for (int i = 1; i < c->nvh; i++) { double d = (c->vh[0] - c->vh[i]) / (c->P / 2); if (d > 400 && d < 8000) D[nd++] = (int32_t)lrint(d * 256); }
    if (!nd) return 0;
    for (int h = 480; h <= 700; h++) {
        float s = 0;
        int hit = 0;
        for (int i = 0; i < nd; i++) {
            int k = (D[i] + h * 128) / (h * 256), e = D[i] - k * h * 256;
            if (k < 1) { s -= 0.5f; continue; }
            if (e < 0) e = -e;
            if (e < 100) { s += 1.f / (float)k; hit++; } else s -= 0.3f / (float)k;
        }
        if (hit * 4 >= nd * 3 && s > bs) { bs = s; best = h; }
    }
    return best;
}

static void vsync_at(cv_t *c, double v)
{
    c->st.vsync++;
    if (c->vlock == 2) { c->lh = 0; c->vlock = 0; }
    if (c->lh && !c->vlock) { c->v0 = v; c->vlock = 1; c->field++; }       /* (after cv_break()) */
    if (c->lh) {
        double Tf = c->P * c->lh / 2, k = floor((v - c->v0) / Tf + 0.5);
        if (fabs(v - c->v0 - k * Tf) < 0.3 * c->P) {
            c->vbad = 0;
            if (k >= 1) {
                double Pn = (v - c->v0) / (k * c->lh / 2);
                if (fabs(Pn / c->P - 1) < 3e-4) c->P += (Pn - c->P) * 0.5;
                c->field += (uint32_t)k;
                c->v0 = v;
            }
        } else if (++c->vbad >= 3) { c->lh = 0; c->vlock = 0; c->nvh = 0; c->vbad = 0; }
    }
    if (c->nvh && v < c->vh[0] + 100 * c->P) return;       /* (the same one again) */
    memmove(c->vh + 1, c->vh, (CV_HIST - 1) * sizeof c->vh[0]);
    c->vh[0] = v;
    if (c->nvh < CV_HIST) c->nvh++;
    if (c->lh) return;
    int h = fields_vote(c);
    if (!h && c->nvh == CV_HIST) h = c->P > 63.8 * c->us ? 624 : 524;      /* (no regular number: about where it belongs) */
    if (!h) return;
    geometry(c, h);
    c->v0 = v; c->vlock = 1; c->vbad = 0;
}

/* A picture ends only two lines before the next field's vertical sync, and the next one's lines begin 17 to 22 lines after
 * that. So a field is taken from LEAD lines before its vertical sync on (the short pulses there tell where it is), and one
 * whose last line has begun is over: that many lines after its vertical sync, sooner where the next field comes sooner. */
#define LEAD 1.5
static double over(const cv_t *c)
{
    int first, vis = visible(c->lh, &first);
    double o = first / 2.0 + vis - 0.4, m = c->lh / 2.0 - LEAD - 0.1;
    return o < m ? o : m;
}
/* the field whose picture that sample lies in or before, counted from the one at c->v0 */
static double field_of(const cv_t *c, uint64_t at)
{
    return floor(((double)at - c->v0 - over(c) * c->P) / (c->P * c->lh / 2)) + 1;
}

uint64_t cv_next(const cv_t *c, uint64_t at, uint64_t end)
{
    if (c->vlock != 1 || !c->lh || !(c->P > 0)) return at;
    int first;
    double Tf = c->P * c->lh / 2, j = field_of(c, at), lead = LEAD * c->P;
    visible(c->lh, &first);
    if ((double)at - c->v0 - j * Tf > (first / 2.0 - 1) * c->P) return at;       /* in the midst of a picture */
    double k = floor(((double)end - c->v0 + lead) / Tf);
    if (k < j) k = j;
    if ((c->lh & 1) && ((int64_t)(k - j) & 1)) k -= 1;
    double to = c->v0 + k * Tf - lead;
    uint64_t t = to > 0 ? (uint64_t)to & ~7ull : 0;
    return t > at ? t : at;
}

uint64_t cv_end(const cv_t *c, uint64_t at)
{
    if (c->vlock != 1 || !c->lh || !(c->P > 0)) return 0;
    double e = c->v0 + field_of(c, at) * c->P * c->lh / 2 + (over(c) + 1.6) * c->P;
    return e > (double)at ? ((uint64_t)e + 7) & ~7ull : 0;
}

/* ---------------------------------------------------------------- colour */
typedef struct { float r, i; } cpx_t;

/* v e^-j psi summed over the samples Q12 a .. b, their mean taken off; the amplitude is 2 |sum| / count */
static cpx_t corr(const uint8_t *x, int32_t a, int32_t b, uint32_t dpsi, int *cnt)
{
    int k0 = (a + Q - 1) / Q, k1 = b / Q, n = k1 - k0 + 1;
    int32_t sx = 0, sc = 0, ss = 0, tc = 0, ts = 0;
    uint32_t psi = (uint32_t)k0 * dpsi;
    for (int k = k0; k <= k1; k++, psi += dpsi) {
        int co = g_sin[((psi >> 22) + 256) & 1023], si = g_sin[psi >> 22], v = x[k];
        sx += v; tc += co; ts += si;
        sc += v * co; ss += v * si;
    }
    float mu = (float)sx / (float)n;
    if (cnt) *cnt = n;
    return (cpx_t) { ((float)sc - mu * (float)tc) / 16384.f, -((float)ss - mu * (float)ts) / 16384.f };
}
static inline float cabs_(cpx_t z) { return sqrtf(z.r * z.r + z.i * z.i); }

typedef struct {
    int sys;                                     /* what the lines look like; CV_MONO: no burst */
    double fsc;
    int par;                                     /* 1: the even lines of the piece are the kind sw = 1 */
    float amp;                                   /* the burst's amplitude, codes */
    float drift;                                 /* turns a line against the subcarrier's step (PAL, NTSC) */
} look_t;

static uint32_t isqrt(uint32_t v)
{
    uint32_t r = 0, b = v ? 1u << ((31 - __builtin_clz(v)) & ~1) : 0;
    for (; b; b >>= 2) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; }
    return r;
}

/* the burst of a line: v e^-j psi summed, the mean taken off, Q3; the number of samples */
static int burst(const uint8_t *x, int32_t a, int32_t b, uint32_t dpsi, int32_t *zr, int32_t *zi)
{
    int k0 = (a + Q - 1) / Q, n = b / Q - k0 + 1;
    int32_t sx = 0, sc = 0, ss = 0, tc = 0, ts = 0;
    uint32_t psi = (uint32_t)k0 * dpsi + (1u << 23);
    x += k0;
    for (int k = 0; k < n; k++, psi += dpsi) {
        int32_t w = (int32_t)g_cs[psi >> 24], co = (int16_t)w, si = w >> 16, v = x[k];
        sx += v; tc += co; ts += si;
        sc += v * co; ss += v * si;
    }
    tc >>= 4; ts >>= 4;                          /* (sx tc: 25 x 255 x 25 x 2048 at most, 2^29) */
    *zr = ((sc >> 4) - sx * tc / n) >> 8; *zi = -(((ss >> 4) - sx * ts / n) >> 8);
    return n;
}

/* PAL or NTSC on fsc: the bursts of the lines, each against the one before. PAL's swing by 90 degrees to and fro */
static int look_burst(const cv_t *c, const uint8_t *x, cline_t *l, int nl, double fsc, float S, look_t *r, int force)
{
    const int32_t us = (int32_t)(c->us * Q);
    uint32_t dpsi = fsc == c->fsc ? c->dpsi : (uint32_t)llround(fsc / c->fs * 4294967296.0);
    int32_t am[MAXL], p1r = 0, p1i = 0, p2r = 0, p2i = 0, tot = 0, amp = 0, least = 0;
    int good = 0, pairs = 0, cnt = 1;
    for (int i = 0; i < nl; i++) {
        cnt = burst(x, l[i].s + us * 58 / 10, l[i].s + us * 76 / 10, dpsi, &l[i].zr, &l[i].zi);
        am[i] = (int32_t)isqrt((uint32_t)(l[i].zr * l[i].zr) + (uint32_t)(l[i].zi * l[i].zi));
        if (!i) least = (int32_t)(0.12f * S * (float)cnt * 4.f);     /* (an amplitude A is 8 A cnt / 2 here) */
        if (am[i] > least) { amp += am[i]; good++; }
    }
    r->amp = good ? (float)amp / ((float)good * 4.f * (float)cnt) : 0;
    if (good < 3 || good * 2 < nl) return 0;
    for (int i = 0; i + 1 < nl; i++) {
        if (l[i + 1].k != l[i].k + 1 || am[i] < least || am[i + 1] < least) continue;
        /* (|z| is 8 x 127 x 38 / 2 at most: products of 2^29, a 64th of it from each of a piece's 96 lines) */
        int32_t ar = l[i].zr, ai = l[i].zi, br = l[i + 1].zr, bi = l[i + 1].zi, qr = (br * ar + bi * ai) >> 6, qi = (bi * ar - br * ai) >> 6;
        p1r += qr; p1i += qi;
        if (l[i].k & 1) { p2r -= qr; p2i -= qi; } else { p2r += qr; p2i += qi; }
        tot += (am[i] * am[i + 1]) >> 6; pairs++;
    }
    if (pairs < 2 || tot < 1) return 0;
    cpx_t p1 = { (float)p1r, (float)p1i }, p2 = { (float)p2r, (float)p2i };
    float a1 = cabs_(p1) / (float)tot, a2 = cabs_(p2) / (float)tot;
    if (force == CV_PAL || (force != CV_NTSC && a2 > 0.6f && a1 < 0.6f)) {
        if (a2 < 0.35f) return 0;
        r->sys = CV_PAL;
        r->par = p2.i > 0;
        float t = atan2f(p2.i, p2.r) / (float)(2 * M_PI) - (r->par ? 0.25f : -0.25f);
        r->drift = pairs >= 6 ? t : 0;
    } else if (force == CV_NTSC || a1 > 0.7f) {
        if (a1 < 0.35f) return 0;
        r->sys = CV_NTSC;
        r->par = 1;
        r->drift = pairs >= 6 ? atan2f(p1.i, p1.r) / (float)(2 * M_PI) : 0;
    } else return 0;
    r->fsc = fsc;
    return 1;
}

/* SECAM: the subcarrier runs all through the back porch, and its frequency goes up and down by 156 kHz from line to line */
static int look_secam(const cv_t *c, const uint8_t *x, cline_t *l, int nl, float S, look_t *r)
{
    const int32_t us = (int32_t)(c->us * Q);
    uint32_t dpsi = (uint32_t)llround(FSC_SECAM / c->fs * 4294967296.0);
    float sum = 0, amp = 0, spread = 0;
    float f[MAXL];
    int n = 0, cnt = 1, idx[MAXL];
    for (int i = 0; i < nl; i++) {
        cpx_t a = corr(x, l[i].s + us * 60 / 10, l[i].s + us * 76 / 10, dpsi, &cnt);
        float aa = 2 * cabs_(a) / (float)cnt;
        cpx_t b = corr(x, l[i].s + us * 80 / 10, l[i].s + us * 96 / 10, dpsi, &cnt);
        float ab = 2 * cabs_(b) / (float)cnt;
        if (aa < 0.08f * S || ab < 0.5f * aa || ab > 2 * aa) continue;
        f[n] = atan2f(b.i * a.r - b.r * a.i, b.r * a.r + b.i * a.i) / (float)(2 * M_PI) / 2.0e-6f;      /* Hz from the middle */
        sum += l[i].k & 1 ? -f[n] : f[n];
        amp += (aa + ab) / 2;
        idx[n++] = l[i].k;
    }
    r->amp = n ? amp / (float)n : 0;
    if (n < 3 || n * 2 < nl) return 0;
    sum /= (float)n;
    for (int i = 0; i < n; i++) spread += fabsf((idx[i] & 1 ? -f[i] : f[i]) - sum);
    spread /= (float)n;
    if (fabsf(sum) < 40e3f || fabsf(sum) > 130e3f || spread > 60e3f) return 0;
    r->sys = CV_SECAM;
    r->fsc = FSC_SECAM;
    r->par = sum < 0;                            /* the even lines are the lower ones: Db */
    r->drift = 0;
    return 1;
}

/* what the lines' back porches say; into c what is to be believed, and each line's kind and phase. 1: with colour */
static int colour_look(cv_t *c, const uint8_t *x, cline_t *l, int nl, double abs0, float S)
{
    if (c->sys == CV_MONO) { csys_to(c, CV_MONO, 0); return 0; }
    look_t r = { CV_MONO, 0, 0, 0, 0 };
    int ok = 0, known = c->csys == CV_PAL || c->csys == CV_NTSC || c->csys == CV_SECAM;
    if (known && c->sys != CV_AUTO && c->sys != c->csys) known = 0;
    if (known) ok = c->csys == CV_SECAM ? look_secam(c, x, l, nl, S, &r) : look_burst(c, x, l, nl, c->fsc, S, &r, c->sys == CV_AUTO ? 0 : c->sys);
    else if (c->csys == CV_MONO && c->sys == CV_AUTO && (c->st.runs & 3)) return 0;       /* (without colour: a look now and then) */
    if (!ok || (known && r.sys != c->csys)) {
        /* something else, or nothing yet: every system in turn. The strongest burst; SECAM first, its porch also holds
         * something at PAL's frequency */
        look_t q = { CV_MONO, 0, 0, 0, 0 };
        if ((c->sys == CV_AUTO || c->sys == CV_SECAM) && look_secam(c, x, l, nl, S, &q)) r = q;
        else if (c->sys != CV_SECAM) {
            look_t a = { CV_MONO, 0, 0, 0, 0 }, b = a;
            int f = c->sys == CV_AUTO ? 0 : c->sys;
            int ob = look_burst(c, x, l, nl, FSC_NTSC, S, &b, f), oa = look_burst(c, x, l, nl, FSC_PAL, S, &a, f);
            q = ob && (!oa || b.amp > a.amp) ? b : a;
            if (!oa && !ob) q.sys = CV_MONO;
            if (q.sys == CV_PAL && q.fsc == FSC_NTSC && c->lh) q.fsc = c->lh >= 574 ? FSC_PALN : FSC_PALM;
            r = q;
        }
        /* three pieces in a row that say so (from nothing: two) */
        if (r.sys == c->cwant) c->ccount++; else { c->cwant = r.sys; c->ccount = 1; }
        int need = c->csys == CV_AUTO ? 2 : r.sys == CV_MONO ? 10 : 3;
        if (c->ccount < need || nl < 6) return 0;
        c->ccount = 0;
        csys_to(c, r.sys, r.fsc);
        if (r.sys == CV_MONO) return 0;
        ok = c->csys == CV_SECAM ? look_secam(c, x, l, nl, S, &r) : look_burst(c, x, l, nl, c->fsc, S, &r, c->sys == CV_AUTO ? 0 : c->sys);
        if (!ok) return 0;
    } else { c->cwant = r.sys; c->ccount = 0; }

    c->st.burst = c->st.burst > 0 ? c->st.burst + (r.amp - c->st.burst) * 0.2f : r.amp;
    /* which lines are which: from this piece when it has a few, else on from the last one */
    int par = r.par;
    if (c->csys != CV_NTSC) {
        double nref = floor(((abs0 + l[0].s / (double)Q) - c->sref) / c->P + 0.5);
        if (nl < 5 && c->sref > 0) {
            int sw0 = ((int64_t)nref & 1) ? -c->sref_sw : c->sref_sw;         /* line l[0]'s */
            par = (sw0 > 0) == !(l[0].k & 1);
        } else { c->sref = abs0 + l[0].s / (double)Q; c->sref_sw = (par ^ (l[0].k & 1)) ? 1 : -1; }
    }
    for (int i = 0; i < nl; i++) l[i].sw = c->csys == CV_NTSC ? 1 : (par ^ (l[i].k & 1)) ? 1 : -1;
    if (c->csys == CV_SECAM) return 1;

    /* the subcarrier's phase: each burst turned back by what it stands at (NTSC 90 degrees, PAL 45 or 135), the mean of
     * five lines */
    int32_t ur[MAXL], ui[MAXL];
    for (int i = 0; i < nl; i++) {
        int32_t a = l[i].zr, b = l[i].zi;
        if (c->csys == CV_NTSC) { ur[i] = b; ui[i] = -a; }                    /* times -j */
        else if (l[i].sw > 0) { ur[i] = (a + b) * 181 >> 8; ui[i] = (b - a) * 181 >> 8; }
        else { ur[i] = (b - a) * 181 >> 8; ui[i] = (-a - b) * 181 >> 8; }
    }
    uint32_t tint = c->csys == CV_NTSC ? (uint32_t)(int32_t)(c->tint * (536870912.0 / 100)) : 0;
    for (int i = 0; i < nl; i++) {
        int32_t sr = 0, si = 0;
        for (int j = i - 2; j <= i + 2; j++) if (j >= 0 && j < nl) { sr += ur[j]; si += ui[j]; }
        l[i].th = ((uint32_t)iatan2(si, sr) << 16) + tint;
    }
    if (r.drift != 0) {                          /* the subcarrier as this source sends it: nearer with every piece */
        double f = c->dfsc + 0.3 * r.drift * c->fs / c->P;
        c->dfsc = f > 3800 ? 3800 : f < -3800 ? -3800 : f;
        c->dpsi = (uint32_t)llround((c->fsc + c->dfsc) / c->fs * 4294967296.0);
    }
    return 1;
}

/* ------------------------------------------------------------- the picture */
#define SPARE 16                                 /* the loops may go on for so many samples more than asked for */
static uint32_t g_yw[LMAX + SPARE];              /* a line's luminance at the samples: Q4, 128 added (0 .. 768), in the lower half; how much the next is above the last in the upper one */
static uint32_t g_cc[LMAX + SPARE + 1];          /* the running sums of the chroma, turned down to 0 Hz: cos in the lower half, sin in the upper one */
static uint32_t g_grey[PAIRS];                        /* what the colour adds, for two pixels: green (10 bits, with its table's place), red, blue (10 each) */
_Static_assert(offsetof(cv_t, ch) == offsetof(cv_t, add) + 4 * PAIRS, "cv_t: ch[] behind add[]");
#define NEUTRAL ((uint32_t)(256 + TPX) << 20 | 256u << 10 | 256u)

/* the three loops. k: numbers that stay; both versions do the same, bit for bit */
typedef struct { int32_t bias; uint32_t g01; int32_t g2, y0, y1; } klum_t;       /* y0, y1: the luminance before the first sample, and there */
typedef struct { uint32_t psi, dpsi; const uint32_t *cs; } kmix_t;
typedef struct { int32_t pos, ds; const uint8_t *px; uint32_t *end; } kpix_t;
/* k0, g0: what a sum's lower half is worth in the pixel's red (or blue) and in green, 65536ths; k1, g1: its upper half in blue (or
 * red) and green. lim, out: whether both are small enough for all three to stay within 255. flip: V's half */
typedef struct { int32_t off, dc; const uint32_t *hi; int32_t k0, k1, g0, g1; uint32_t lim, out, c, flip, *end; } kchr_t;

static inline int32_t clip_y(int32_t v) { v >>= 8; return v < 0 ? 0 : v > 768 * 16 ? 768 * 16 : v; }

/* x: the sample before the first one; luminance with the subcarrier taken out by five taps D apart. (In steps of 15 samples when D is 1) */
static void luma_c(const uint8_t *x, uint32_t *o, uint32_t *end, const klum_t *k, int D)
{
    const int g0 = (int16_t)k->g01, g1 = (int32_t)k->g01 >> 16, g2 = k->g2;
    int32_t yp = k->y0, y = k->y1;
    for (x += 2; o < end; x++) {
        int32_t n = clip_y(k->bias + x[0] * g0 + (x[-D] + x[D]) * g1 + (x[-2 * D] + x[2 * D]) * g2);
        *o++ = (uint32_t)y + ((uint32_t)(n - yp) << 16);
        yp = y; y = n;
    }
}
/* x: the first sample. (In steps of 3 when D is 1) */
static void mix_c(const uint8_t *x, uint32_t *o, uint32_t *end, const kmix_t *k, int D)
{
    uint32_t psi = k->psi, ac = 0, as = 0;
    for (; o < end; x++, psi += k->dpsi) {
        int32_t v = (2 * x[0] - x[-D] - x[D]) * 4, w = (int32_t)k->cs[psi >> 24];
        ac += (uint32_t)(v * (int16_t)w); as += (uint32_t)(v * (w >> 16));
        *o++ = (as & 0xFFFF0000u) | ac >> 16;
    }
}
__attribute__((unused)) static void pixels_c(uint32_t *o, const uint32_t *yw, const uint32_t *add, const kpix_t *k)
{
    int32_t pos = k->pos;
    while (o < k->end) {
        uint32_t w = *add++, v = 0;
        const uint8_t *G = k->px + (w >> 20), *R = k->px + (w << 12 >> 22), *B = k->px + (w << 22 >> 22);
        for (int i = 0; i < 32; i += 16, pos += k->ds) {
            uint32_t y = yw[(pos + 0x8000) >> 16];
            int32_t Y = ((int32_t)(y << 17) + ((int32_t)y >> 16) * (int16_t)pos) >> 21;       /* from the nearest sample along the slope there */
            v |= ((uint32_t)R[Y] << 11 | (uint32_t)G[Y] << 5 | B[Y]) << i;
        }
        *o++ = v;
    }
}

static inline int lim(int v, int m) { return v > m ? m : v < -m ? -m : v; }
static inline int32_t mulw(int32_t a, int16_t b) { return (int32_t)(((int64_t)a * b) >> 16); }

/* cc: the running sums; a window is the difference of two. pal: the mean with the line before, whose V is the other way round
 * (PAL's delay line); 2: keeps this line's only */
static void chroma_c(uint32_t *o, const uint32_t *cc, const kchr_t *k, int pal)
{
    int32_t off = k->off;
    for (; o < k->end; o++, off += k->dc) {
        uint32_t t = k->hi[off >> 16] - cc[off >> 16];
        if (pal) { uint32_t w = t ^ k->flip; if (pal == 1) t += o[PAIRS]; o[PAIRS] = w; }
        int16_t lo = (int16_t)t, up = (int16_t)(t >> 16);
        int32_t a = mulw(k->k0, lo), b = mulw(k->k1, up), g = mulw(k->g0, lo) + mulw(k->g1, up);
        if ((t + k->lim) & k->out) { a = lim(a, 255); b = lim(b, 255); g = lim(g, 255); }
        *o = k->c + (uint32_t)b + ((uint32_t)a << 10) + ((uint32_t)g << 20);
    }
}

#if defined(__arm__) && defined(__ARM_FEATURE_DSP) && !defined(CV_PLAIN_C)
#define ASM_FN __attribute__((naked, noinline, target("arm")))
/* (the samples' five places and the three of the results take turns in the registers: 15 steps until all is as before) */
#define L1(a, b, c, d, e, yp, y, n) \
    "ldrb " e ", [r0], #1\n smlabb " n ", " c ", r4, r3\n add r2, " b ", " d "\n smlabt " n ", r2, r4, " n "\n add r2, " a ", " e "\n smlabb " n ", r2, r5, " n "\n" \
    "mov " n ", " n ", asr #8\n bic " n ", " n ", " n ", asr #31\n cmp " n ", #0x3000\n movgt " n ", #0x3000\n" \
    "sub r2, " n ", " yp "\n add r2, " y ", r2, lsl #16\n str r2, [r1], #4\n"
#define L5(p, q, s) L1("r6", "r7", "r8", "r9", "r10", p, q, s) L1("r7", "r8", "r9", "r10", "r6", q, s, p) L1("r8", "r9", "r10", "r6", "r7", s, p, q) \
    L1("r9", "r10", "r6", "r7", "r8", p, q, s) L1("r10", "r6", "r7", "r8", "r9", q, s, p)
ASM_FN static void luma_1(const uint8_t *x, uint32_t *o, uint32_t *end, const klum_t *k)
{
    __asm__(
        "stmfd sp!, {r2, r4-r11, lr}\n"
        "ldmia r3, {r3, r4, r5, r11, r12}\n"
        "ldrb r6, [r0], #1\n ldrb r7, [r0], #1\n ldrb r8, [r0], #1\n ldrb r9, [r0], #1\n"
        "1:\n" L5("r11", "r12", "lr") L5("lr", "r11", "r12") L5("r12", "lr", "r11")
        "ldr r2, [sp]\n cmp r1, r2\n blo 1b\n"
        "ldmfd sp!, {r2, r4-r11, pc}\n");
}
#define M1(a, b, c) \
    "ldrb " c ", [r0], #1\n rsb r12, " a ", " b ", lsl #1\n mov lr, r3, lsr #24\n ldr lr, [r5, lr, lsl #2]\n sub r12, r12, " c "\n mov r12, r12, lsl #2\n add r3, r3, r4\n" \
    "smlabb r7, r12, lr, r7\n smlabt r8, r12, lr, r8\n and lr, r6, r7, lsr #16\n bic r12, r8, r6\n orr lr, lr, r12\n str lr, [r1], #4\n"
ASM_FN static void mix_1(const uint8_t *x, uint32_t *o, uint32_t *end, const kmix_t *k)
{
    __asm__(
        "stmfd sp!, {r4-r11, lr}\n"
        "ldmia r3, {r3, r4, r5}\n"
        "mvn r6, #0\n mov r6, r6, lsr #16\n mov r7, #0\n mov r8, #0\n"
        "ldrb r9, [r0, #-1]\n ldrb r10, [r0], #1\n"
        "1:\n" M1("r9", "r10", "r11") M1("r10", "r11", "r9") M1("r11", "r9", "r10")
        "cmp r1, r2\n blo 1b\n"
        "ldmfd sp!, {r4-r11, pc}\n");
}
/* r1 the luminance, r3 the place, r4 a pixel's step, r5 the table, r6 to r8 red, green, blue in it */
#define P1 "add r10, r3, #0x8000\n mov r10, r10, asr #16\n ldr r10, [r1, r10, lsl #2]\n mov r11, r10, lsl #17\n smlatb r11, r10, r3, r11\n add r3, r3, r4\n"
#define P2 "ldr r9, [r2], #4\n" P1 \
    "add r7, r5, r9, lsr #20\n mov r12, r9, lsl #12\n add r6, r5, r12, lsr #22\n mov r12, r9, lsl #22\n add r8, r5, r12, lsr #22\n" \
    "ldrb r9, [r8, r11, asr #21]\n ldrb r12, [r7, r11, asr #21]\n ldrb r10, [r6, r11, asr #21]\n orr r9, r9, r12, lsl #5\n orr r9, r9, r10, lsl #11\n" P1 \
    "ldrb r12, [r8, r11, asr #21]\n ldrb r10, [r7, r11, asr #21]\n ldrb r11, [r6, r11, asr #21]\n orr r9, r9, r12, lsl #16\n orr r9, r9, r10, lsl #21\n orr r9, r9, r11, lsl #27\n" \
    "str r9, [r0], #4\n"
ASM_FN static void pixels_1(uint32_t *o, const uint32_t *yw, const uint32_t *add, const kpix_t *k)
{
    __asm__(
        "stmfd sp!, {r4-r11, lr}\n"
        "ldmia r3, {r3, r4, r5, lr}\n"
        "1:\n" P2 P2
        "cmp r0, lr\n blo 1b\n"
        "ldmfd sp!, {r4-r11, pc}\n");
}
/* r4 the place, r5 a step, r1 and r6 the sums, r7 to r10 the factors; [sp] k->c, k->flip, k->end */
#define C1(slow, back, PAL) \
    "mov r12, r4, asr #16\n ldr lr, [r6, r12, lsl #2]\n ldr r3, [r1, r12, lsl #2]\n ldr r12, [sp]\n add r4, r4, r5\n sub lr, lr, r3\n" PAL \
    "add r3, lr, r2\n tst r3, r11\n bne " slow "f\n" \
    "smulwt r3, r8, lr\n add r12, r12, r3\n smulwb r3, r7, lr\n add r12, r12, r3, lsl #10\n smulwb r3, r9, lr\n smlawt r3, r10, lr, r3\n add r12, r12, r3, lsl #20\n" \
    back ": str r12, [r0], #4\n"
#define C2 "cmp r3, #255\n movgt r3, #255\n cmn r3, #255\n mvnlt r3, #254\n"
#define C3(slow, back) \
    slow ": smulwt r3, r8, lr\n" C2 "add r12, r12, r3\n smulwb r3, r7, lr\n" C2 "add r12, r12, r3, lsl #10\n smulwb r3, r9, lr\n smlawt r3, r10, lr, r3\n" C2 \
    "add r12, r12, r3, lsl #20\n b " back "b\n"
#define CDEL "ldr r12, [sp, #4]\n ldr r3, [r0, #1200]\n eor r12, lr, r12\n str r12, [r0, #1200]\n ldr r12, [sp]\n add lr, lr, r3\n"
#define CALL(PAL) \
    __asm__( \
        "stmfd sp!, {r4-r11, lr}\n sub sp, sp, #12\n" \
        "ldr r3, [r2, #36]\n str r3, [sp]\n ldr r3, [r2, #40]\n str r3, [sp, #4]\n ldr r3, [r2, #44]\n str r3, [sp, #8]\n" \
        "ldmia r2, {r4-r10}\n ldr r11, [r2, #32]\n ldr r2, [r2, #28]\n" \
        "1:\n" C1("11", "21", PAL) C1("12", "22", PAL) C1("13", "23", PAL) C1("14", "24", PAL) \
        "ldr r3, [sp, #8]\n cmp r0, r3\n blo 1b\n" \
        "add sp, sp, #12\n ldmfd sp!, {r4-r11, pc}\n" \
        C3("11", "21") C3("12", "22") C3("13", "23") C3("14", "24"))
_Static_assert(PAIRS == 300 && offsetof(kchr_t, end) == 44, "the numbers in C1 and CALL");
ASM_FN static void chroma_n(uint32_t *o, const uint32_t *cc, const kchr_t *k) { CALL(""); }
ASM_FN static void chroma_p(uint32_t *o, const uint32_t *cc, const kchr_t *k) { CALL(CDEL); }
#else
static void chroma_n(uint32_t *o, const uint32_t *cc, const kchr_t *k) { chroma_c(o, cc, k, 0); }
static void chroma_p(uint32_t *o, const uint32_t *cc, const kchr_t *k) { chroma_c(o, cc, k, 1); }
static void luma_1(const uint8_t *x, uint32_t *o, uint32_t *end, const klum_t *k) { luma_c(x, o, end, k, 1); }
static void mix_1(const uint8_t *x, uint32_t *o, uint32_t *end, const kmix_t *k) { mix_c(x, o, end, k, 1); }
static void pixels_1(uint32_t *o, const uint32_t *yw, const uint32_t *add, const kpix_t *k) { pixels_c(o, yw, add, k); }
#endif

typedef struct {
    int32_t p0, ds;                              /* first pixel, Q12, and a pixel's step, Q16 */
    int blk;                                     /* the line's blanking, codes Q6 */
    float gain;                                  /* of the luminance: 255 a white, for a code */
    int notch, boff;                             /* the subcarrier taken out; brightness, of 255 */
    int32_t g0, g1, g2, gb;                      /* the luminance's filter with the gain in it, Q12 (Q4 and 8 more); gb: for a 64th of a code */
    int32_t kr, kgu, kgv, kb;                    /* PAL, NTSC: what a pair's sums are worth in red, green, blue, Q16 */
    int32_t kq[2], r0[2], b0, b1, a1;            /* SECAM: [0] Dr, [1] Db */
} hgeo_t;

/* what is the same for all lines of a piece. gain: of the colour, against white's normal height; bw: the burst's height, of white's */
static void gains(const cv_t *c, hgeo_t *h, int colour, float gain, float bw)
{
    float g = h->gain * 4096.f, k[3] = { g * 0.75f, g * 0.125f, 0 };       /* (without colour: half of a subcarrier that is there all the same) */
    if (h->notch) { k[0] = g * (float)c->c0 / 256.f; k[1] = g * (float)c->c1 / 256.f; k[2] = g * (float)c->c2 / 256.f; }
    float top = fmaxf(fabsf(k[0]), fmaxf(fabsf(k[1]), fabsf(k[2])));
    if (top > 32767.f) { float m = 32767.f / top; for (int i = 0; i < 3; i++) k[i] *= m; g *= m; }     /* (a white of 32 codes or less: not brighter than that) */
    h->g0 = (int32_t)lrintf(k[0]); h->g1 = (int32_t)lrintf(k[1]); h->g2 = (int32_t)lrintf(k[2]);
    h->g0 = (int32_t)lrintf(g) - 2 * (h->g1 + h->g2);
    if (h->g0 > 32767) h->g0 = 32767;
    h->gb = (int32_t)lrintf(g / 64.f * 64.f);
    if (!colour) return;
    float sat = gain * (1.f + (float)c->sat / 100.f);
    if (c->csys != CV_SECAM) {
        /* the burst is half as high as the sync: 3 / 14 of white with 625 lines, 1 / 5 with 525; an amplitude A gives sums of 2 A hp W / 2 (mix_c()) */
        float q = bw * 255.f / c->st.burst / ((float)c->W * c->hp) * sat * 65536.f;
        h->kr = (int32_t)fminf(q * 1.1398f, 1e6f); h->kb = (int32_t)fminf(q * 2.0321f, 1e6f);
        h->kgu = (int32_t)fminf(q * 0.3946f, 1e6f); h->kgv = (int32_t)fminf(q * 0.5806f, 1e6f);
        return;
    }
    /* 65536ths of a turn a cell; the de-emphasis (85 kHz, a step of one cell, 0.35 us): Q12 */
    double turn = 4 * h->ds / 65536.0 / c->fs, K = 2 / (2 * M_PI * 85e3) / turn;
    for (int i = 0; i < 2; i++) {
        float full = i ? 0.493f * 255.f / 1.505f / 230e3f : -0.877f * 255.f / 1.902f / 280e3f;
        h->r0[i] = (int32_t)lrint(((i ? F_DB : F_DR) - FSC_SECAM) * turn * 65536);
        h->kq[i] = (int32_t)lrintf(full * sat / (float)(turn * 65536) * 65536.f);
    }
    h->b0 = (int32_t)lrint((1 + K / 3) / (1 + K) * 4096); h->b1 = (int32_t)lrint((1 - K / 3) / (1 + K) * 4096); h->a1 = (int32_t)lrint((K - 1) / (1 + K) * 4096);
}

/* the mean of two of c->add's, each of the three by itself */
static inline uint32_t half(uint32_t a, uint32_t b) { return (a & b) + (((a ^ b) & ~(1u << 20 | 1u << 10 | 1u)) >> 1); }

/* The colour of a line into c->add: the samples turned down to 0 Hz, summed over W of them, for each pair of pixels (SECAM:
 * for four). Each sample's products once, a sum is a difference of two running ones (right even where those wrap). whole:
 * the line before was done just now. 0: it is not all there */
static int chroma(cv_t *c, const uint8_t *x, int n, const cline_t *l, const hgeo_t *h, int whole)
{
    const int secam = c->csys == CV_SECAM, D = c->D, W = c->W, px = secam ? 4 : 2, N = TV_W / px, dc = px * h->ds;
    /* (the middle of the first two or four pixels, less half a window) */
    int32_t pc = h->p0 * 16 + h->ds * (px - 1) / 2 - (W - 1) * 32768 + 32768;
    int jA = pc >> 16, m = ((pc + (N - 1) * dc) >> 16) + W - jA;
    if (jA - D < 0 || jA + m + D + SPARE > n || m > LMAX) return 0;
    kmix_t k = { (uint32_t)jA * c->dpsi + (secam ? 0 : l->th) + (1u << 23), c->dpsi, g_cs + (!secam && c->swap ? 256 : 0) };
    g_cc[0] = 0;
    if (D == 1) mix_1(x + jA, g_cc + 1, g_cc + 1 + m, &k); else mix_c(x + jA, g_cc + 1, g_cc + 1 + m, &k, D);
    int32_t off = pc - jA * 65536;
    if (!secam) {
        /* red, green, blue = V 1.14, -U 0.395 - V 0.581, U 2.032; 256 added */
        const int pal = c->csys == CV_PAL ? whole ? 1 : 2 : 0, two = pal == 1, up = c->swap != 0;
        const int32_t kr = (l->sw < 0 ? -h->kr : h->kr) >> two, gv = (l->sw < 0 ? h->kgv : -h->kgv) >> two, gu = -h->kgu >> two, kb = h->kb >> two;
        int32_t top = abs(kr) > kb ? abs(kr) : kb, e = 14;
        if (abs(gv) - gu > top) top = abs(gv) - gu;
        while (e > 0 && ((int64_t)top << e) > (255 << 16)) e--;
        kchr_t q = { off, dc, g_cc + W, up ? kb : kr, up ? kr : kb, up ? gu : gv, up ? gv : gu,
                     0x10001u << e, ~(0x10001u * ((2u << e) - 1)), NEUTRAL, up ? 0xFFFF0000u : 0xFFFFu, c->add + PAIRS };
        if (!pal) chroma_n(c->add, g_cc, &q); else if (two) chroma_p(c->add, g_cc, &q); else chroma_c(c->add, g_cc, &q, 2);
        return 1;
    }
    /* SECAM: the subcarrier's frequency, from the angle between two cells. A line has one of the two colours, the other
     * one is the line before's */
    const int db = l->sw > 0, kq = h->kq[db], r0 = h->r0[db], b0 = h->b0, b1 = h->b1, a1 = h->a1, most = db ? 125 : 223;
    /* red = V 1.14, green = -U 0.395 - V 0.581, blue = U 2.032: what a cell's one colour adds, as c->add has it, is kept for the next line */
    const int ku = db ? c->swap ? 2081 * 1024 : 2081 : c->swap ? 1167 : 1167 * 1024, kg = db ? 404 : 595;
    const int up = ku > 4096 ? 10 : 0, k1 = up ? ku >> 10 : ku;
    /* the cells lie dc apart, but their windows begin on whole samples, one of two steps: what that is worth, Q14 */
    const int s0 = dc >> 16, wide[2] = { dc / (4 * s0), dc / (4 * (s0 + 1)) };
    /* (two loops: one had more to keep than the processor has registers) */
    static int16_t dev[CELLS];                   /* how much further than at rest the subcarrier turned from cell to cell */
    int prev = 0, x1 = 0, y1 = 0, j0 = 0;
    for (int i = 0; i < CELLS; i++, off += dc) {
        int j = off >> 16;
        uint32_t t = g_cc[j + W] - g_cc[j];
        int a = iatan2(-((int32_t)t >> 16), (int16_t)t);
        dev[i] = (int16_t)lim(((int16_t)(a - prev) * wide[j - j0 > s0] >> 14) - r0, 14000);
        prev = a; j0 = j;
    }
    dev[0] = 0;
    uint32_t was = 0, *own = c->ch + (db ? 0 : CELLS), *other = c->ch + (db ? CELLS : 0), *o = c->add;
    for (int i = 0; i < CELLS; i++) {
        int d = dev[i], y = (b0 * d + b1 * x1 + a1 * y1) >> 12;
        x1 = d; y1 = y;
        int v = lim((int)(((int64_t)y * kq) >> 16), most);
        uint32_t w = ((uint32_t)((v * k1) >> 10) << up) - ((uint32_t)((v * kg) >> 10) << 20);
        own[i] = w;
        w += NEUTRAL + (whole ? other[i] : 0);
        /* (between the two: a pair of pixels lies a quarter of a cell to either side of a cell's middle) */
        if (i) { uint32_t m = half(was, w); o[2 * i - 1] = half(was, m); o[2 * i] = half(w, m); } else o[0] = w;
        was = w;
    }
    o[PAIRS - 1] = was;
    return 1;
}

/* the brightest of the m samples in g_yw, for the gain: 8 together, without what the noise adds there; codes above blanking */
static void brightest(cv_t *c, int m, const hgeo_t *h, double at)
{
    int32_t top = 0;
    if (h->gain < 1e-3f) return;                 /* Contrast all the way down: nothing of the signal is left in g_yw */
    for (int k = 0; k + 7 < m; k += 4) {
        int32_t v = 0;
        for (int i = 0; i < 8; i++) v += g_yw[k + i] & 0x7FFF;
        if (v > top) top = v;
    }
    float t = ((float)top / 128.f - 128.f - (float)h->boff) / h->gain - c->st.noise;
    if (t > c->peak) c->peak += (t - c->peak) * 0.5f;
    if (t > c->pkw || !c->pkn) c->pkw = t;
    if (++c->pkn >= 36) {                        /* about a field's worth of lines: darker than before, half a second to follow, however few of the fields are decoded */
        double dt = at > c->pkat ? (at - c->pkat) / c->fs : 0.02;
        if (c->pkw < c->peak) c->peak += (c->pkw - c->peak) * (float)(1 - exp(-dt / 0.5));
        c->pkn = 0; c->pkat = at;
    }
}

/* a line into its row. 0: it is not all there */
static int draw_line(cv_t *c, const uint8_t *x, int n, const cline_t *l, const hgeo_t *h, int colour, int whole, double at)
{
    static uint32_t row[PAIRS];
    const int D = c->D;
    const int32_t p = h->p0 * 16;
    int kA = p >> 16, m = ((p + (TV_W - 1) * h->ds + 0x8000) >> 16) + 1 - kA;
    if (kA - 1 - 2 * D < 0 || kA + m + 2 * D + SPARE > n || m > LMAX) return 0;
    /* (the blanking level off, brightness and 128 on; what the colour's sums lose for want of rounding, 0.3 of 255) */
    klum_t k = { (h->boff + 128) * 4096 + 128 + (colour ? 1229 : 0) - (int32_t)(((int64_t)h->blk * h->gb) >> 6), (uint32_t)(h->g0 & 0xFFFF) | (uint32_t)h->g1 << 16, h->g2, 0, 0 };
    const uint8_t *y = x + kA;
#define AT(q) clip_y(k.bias + (q)[0] * h->g0 + ((q)[-D] + (q)[D]) * h->g1 + ((q)[-2 * D] + (q)[2 * D]) * h->g2)
    k.y0 = AT(y - 1); k.y1 = AT(y);
#undef AT
    if (D == 1) luma_1(y - 1, g_yw, g_yw + m, &k); else luma_c(y - 1, g_yw, g_yw + m, &k, D);
    if (!(l->row & 7)) brightest(c, m, h, at);
    int col = colour && chroma(c, x, n, l, h, whole);
    if (!g_grey[0]) for (int i = 0; i < PAIRS; i++) g_grey[i] = NEUTRAL;
    kpix_t q = { p - kA * 65536, h->ds, g_px + 192, row + PAIRS };
    pixels_1(row, g_yw, col ? c->add : g_grey, &q);
    memcpy(c->pix[l->row], row, sizeof row);
    c->age[l->row] = l->fld + 1;
    c->dirty[l->row] = 1;
    c->st.drawn++;
    c->st.colour += (uint32_t)col;
    return 1 + col;
}

/* -------------------------------------------------------------- a piece */
int cv_run(cv_t *c, const uint8_t *x, int n, uint64_t abs0)
{
    static cpulse_t p[MAXP];
    static cline_t l[MAXL];
    const int32_t us = (int32_t)(c->us * Q);
    const double base = (double)abs0;
    n &= ~3;
    if (n < 200 * c->us || n > (1 << 18)) return n & ~7;
    c->st.runs++;

    /* levels and pulses: with what is known; when that does not fit any more, from nothing */
    float tip, blk, noise, T = 0, hy = 0;
    int np = 0, nh = 0, want = (int)(n / (66 * c->us)) / 2;
    for (int go = c->tip >= 0 ? 0 : 1; go < 2; go++) {
        if (go) {
            if (levels_guess(c, x, n, &T, &hy)) { c->st.lost++; c->hbad++; return n & ~7; }
            np = find_pulses(c, x, n, T, hy, 0, p);
            if (levels_measure(c, x, n, p, np, &tip, &blk, &noise)) { c->st.lost++; c->hbad++; return n & ~7; }
            c->tip = tip; c->blk = blk;
            c->peak = 0; c->pkn = 0;             /* (another V/div: the white of before says nothing) */
        }
        T = (c->tip + c->blk) / 2; hy = (c->blk - c->tip) * 0.12f;
        np = find_pulses(c, x, n, T, hy, c->blk - c->tip, p);
        nh = 0;
        for (int i = 0; i < np; i++) nh += p[i].kind == PK_H;
        if (nh >= want && !levels_measure(c, x, n, p, np, &tip, &blk, &noise)) break;
        if (go) { if (nh >= 3 && !levels_measure(c, x, n, p, np, &tip, &blk, &noise)) break; c->tip = -1; c->st.lost++; c->hbad++; return n & ~7; }
    }
    c->st.hsync += (uint32_t)nh;
    c->tip += (tip - c->tip) * 0.5f; c->blk += (blk - c->blk) * 0.5f;
    float S = c->blk - c->tip;
    c->st.sync = S; c->st.blank = c->blk;
    c->st.noise = c->st.noise > 0 ? c->st.noise + (noise - c->st.noise) * 0.1f : noise;

    /* the length of a line: from pulse to pulse at first */
    int hi[MAXP], h = 0;
    for (int i = 0; i < np; i++) if (p[i].kind == PK_H) hi[h++] = i;
    if (!(c->P > 0) || c->hbad > 3) {
        int32_t d[MAXP];
        int m = 0;
        for (int i = 1; i < h; i++) { int32_t v = p[hi[i]].t0 - p[hi[i - 1]].t0; if (v > 59 * us && v < 69 * us) d[m++] = v; }
        if (m < 2) { c->st.lost++; c->hbad++; return n & ~7; }
        for (int i = 1; i < m; i++) { int32_t v = d[i]; int j = i; for (; j > 0 && d[j - 1] > v; j--) d[j] = d[j - 1]; d[j] = v; }
        double P = d[m / 2] / (double)Q;
        if (c->P > 0 && fabs(P / c->P - 1) > 1e-3) { c->lh = 0; c->vlock = 0; c->nvh = 0; }
        c->P = P;
    }
    /* the pulses that belong together: the same place within a line */
    double P = c->P;
    int32_t Pq = (int32_t)lrint(P * Q), ph[MAXP], tol = us / 2 + Q;
    int best = 0, bc = 0;
    for (int i = 0; i < h; i++) ph[i] = p[hi[i]].t0 % Pq;
    for (int i = 0; i < h; i++) {
        int m = 0;
        for (int j = 0; j < h; j++) { int32_t d = ph[i] - ph[j]; if (d < 0) d = -d; if (d > Pq / 2) d = Pq - d; m += d < tol; }
        if (m > bc) { bc = m; best = i; }
    }
    if (bc < 3 || bc * 2 < h) { c->st.lost++; c->hbad++; return n & ~7; }
    /* a straight line through them: line k of the piece starts at a + b k */
    double sk = 0, st = 0, skk = 0, skt = 0;
    int cnt = 0, kmax = 0, own[MAXP];
    int32_t tb = p[hi[best]].t0;
    for (int i = 0; i < h; i++) {
        int32_t d = ph[i] - ph[best];
        if (d < 0) d = -d;
        if (d > Pq / 2) d = Pq - d;
        own[i] = 0;
        if (d >= tol) continue;
        int k = (int)lrint((double)(p[hi[i]].t0 - tb) / Pq);
        double t = p[hi[i]].t0;
        own[i] = 1;
        sk += k; st += t; skk += (double)k * k; skt += k * t; cnt++;
    }
    double den = cnt * skk - sk * sk, b = Pq, a;
    if (cnt >= 4 && den > 0) { b = (cnt * skt - sk * st) / den; if (fabs(b / Pq - 1) > 0.004) b = Pq; }
    a = (st - b * sk) / cnt;
    if (cnt >= 6 && b != Pq) {
        double nP = b / Q;
        c->P = P = fabs(nP / P - 1) > 5e-4 ? nP : P + (nP - P) * (c->vlock == 1 ? 0.01 : 0.2);
    }
    c->hbad = 0;
    double first = ceil(-a / b);                 /* the first line that starts within the piece */
    a += first * b;
    kmax = (int)floor((n * (double)Q - a) / b);  /* the last one, which is cut */

    /* the vertical sync: the first long pulse after a short one */
    for (int i = 1; i < np; i++) {
        if (p[i].kind != PK_B || p[i - 1].kind == PK_B || p[i].t0 < 0 || p[i - 1].t0 < 0) continue;
        if (p[i].t0 - p[i - 1].t0 > b * 1.3) continue;
        vsync_at(c, base + p[i].t0 / (double)Q);
        P = c->P;
        break;
    }
    if (!c->lh && !c->st.vsync && c->st.runs > 200) {         /* lines, but no vertical sync for a while: they go somewhere */
        geometry(c, P > 63.8 * c->us ? 624 : 524);
        c->v0 = base; c->vlock = 2;
    }

    /* the lines: each where its own pulse was, evened out with its neighbours'; the grid where there was none */
    const int l625 = P > 63.8 * c->us && !(c->lh && c->lh < 574);
    const double act0 = l625 ? 10.5 : 9.4, actw = l625 ? 52.0 : 52.6;
    int nl = 0, hp = 0, fv = 0, vis = c->lh ? visible(c->lh, &fv) : 0, done = kmax < 0 ? 0 : kmax;
    int32_t at[MAXL + 1], lb[MAXL + 1];          /* a line's own blanking, codes Q6 */
    float tk[MAXL + 1];                          /* its sync's bottom */
    if (done > MAXL) done = MAXL;
    for (int k = 0; k <= done && k <= MAXL; k++) {
        int32_t g = (int32_t)lrint(a + k * b);
        at[k] = g; tk[k] = -1;
        while (hp < h && p[hi[hp]].t0 < g - tol) hp++;
        if (hp < h && own[hp] && p[hi[hp]].t0 <= g + tol) { at[k] = p[hi[hp]].t0; tk[k] = p[hi[hp]].tip; }
    }
    /* where the piece begins within its field, a quarter of a line later: Q12 samples since field j's vertical sync */
    double Tf = c->lh ? P * c->lh / 2 : 0, j0 = Tf > 0 ? floor((base - c->v0 + 0.25 * P) / Tf) : 0;
    const int32_t Tq = (int32_t)lrint(Tf * Q), u0 = Tf > 0 ? (int32_t)((base - c->v0 + 0.25 * P - j0 * Tf) * Q) : 0, Pl = (int32_t)lrint(P * Q);
    for (int k = 0; k < done; k++) {
        cline_t *L = &l[nl];
        int32_t s = at[k];
        if (k > 0 && k + 1 <= done) s = (at[k - 1] + 2 * s + at[k + 1]) >> 2;
        L->s = s; L->k = k; L->row = -1; L->sw = 0; L->th = 0;
        if (s + (int32_t)((act0 + actw) * us) + (c->W + 3 * c->D + 2) * Q > n * Q) { done = k; break; }
        if (c->lh && c->vlock) {
            int64_t t = (int64_t)u0 + s;
            int32_t j = (int32_t)j0;
            while (t >= Tq) { t -= Tq; j++; }
            int r = (int)(2 * t / Pl) - fv;      /* half lines since the vertical sync (rounded: the quarter of a line) */
            if (!(c->lh & 1)) r >>= 1;
            if (r >= 0 && r < vis << (c->lh & 1)) {
                L->row = r;
                L->fld = c->field + (uint32_t)j;
                nl++;
            }
        }
        c->st.lines++;
    }
    int used = done >= kmax ? (int)((a + kmax * b) / Q) : at[done] / Q;
    used -= (int)(2.5 * c->us) + 8;              /* (the last line comes again, its sync's edge with it) */
    used &= ~7;
    if (used < 8) used = 8;
    if (!nl) return used;

    int col = colour_look(c, x, l, nl, base, S);
    float wn = S * (l625 ? 7.f / 3 : 2.5f), w = wn;           /* white above blanking: from the sync's depth; more when it is brighter */
    if (c->peak > 1.06f * wn) w = c->peak > 2.5f * wn ? 2.5f * wn : c->peak;
    c->st.white = c->peak;
    if (c->csys != CV_SECAM && col && c->st.burst < 0.12f * S) col = 0;       /* a quarter of what it should be: no colour (the colour killer) */
    hgeo_t g;
    g.ds = (int32_t)lrint(actw * c->us / TV_W * 65536);
    g.gain = 255.f / w * (1.f + (float)c->contrast / 100.f);
    g.boff = c->bright * 255 / 200;
    g.notch = col;
    gains(c, &g, col, wn / w, 0.5f * S / wn);
    const int32_t a0 = us * 54 / 10, a1 = us * 90 / 10, act = (int32_t)(act0 * us), Sq = (int32_t)(S * 64.f), off = Sq * 2 / 5, bq = (int32_t)(c->blk * 64.f);
    for (int i = 0; i < nl; i++) {               /* each line's own blanking: hum, and what the AC coupling does */
        int32_t w0 = tk[l[i].k] >= 0 ? (int32_t)(tk[l[i].k] * 64.f) + Sq : bq;
        int p0 = (l[i].s + a0 + Q - 1) / Q, p1 = (l[i].s + a1) / Q;
        int32_t v = 0;
        for (int k = p0; k <= p1; k++) v += x[k];                              /* (it is there: the whole line is) */
        v = (v << 6) / (p1 - p0 + 1);
        lb[i] = v < w0 - off || v > w0 + off ? w0 : v;
    }
    int prev = 0;                                /* the line before had its colour looked at */
    for (int i = 0; i < nl; i++) {
        g.p0 = l[i].s + act;
        int32_t sum = 0;                         /* (five lines together: less noise, no streaks) */
        int m = 0;
        for (int j = i - 2; j <= i + 2; j++) if (j >= 0 && j < nl) { sum += lb[j]; m++; }
        g.blk = sum / m;
        double t = i && (l[i].row & 7) && i + 1 < nl ? 0 : base + l[i].s / (double)Q;       /* (wanted for the first and the last line, and by brightest()) */
        int whole = !i ? fabs(t - c->cprev - c->P) < 0.2 * c->P : prev && l[i].k == l[i - 1].k + 1;
        if (col && c->csys == CV_SECAM && !whole && i + 1 < nl && l[i + 1].k == l[i].k + 1) {
            /* SECAM's other colour comes from the line before, which is not there: the one after it has the same */
            hgeo_t g1 = g;
            g1.p0 = l[i + 1].s + act;
            whole = chroma(c, x, n, &l[i + 1], &g1, 0);
        }
        prev = draw_line(c, x, n, &l[i], &g, col, whole, t) == 2;
        if (i + 1 == nl) c->cprev = prev ? t : -1e18;
    }
    return used;
}
