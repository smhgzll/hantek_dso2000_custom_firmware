/* cvbs.c - composite video: levels, syncs, fields, colour (cvbs.h, docs/VIDEO_IN.md).
 *
 * Integers where it runs for every sample or pixel (the processor has no
 * floating point unit), floats once a line or a piece. Places within a piece
 * are samples in Q12, places in the stream doubles. */
#include "cvbs.h"
#include "tvmath.h"
#include <math.h>
#include <string.h>

#define Q     4096
#define MAXP  160                                /* pulses in a piece (49 lines of 10 MSa/s: up to 2 a line around a vertical sync) */
#define MAXL  96
#define LMAX  1900                               /* samples of a line's picture at most (31 MSa/s, 52.6 us, and the filters) */
#define CELLS (TV_W / 4)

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

static uint16_t g_px[3][1280];                   /* a pixel's red, green, blue for a value of -384 .. 895, in place in the word */
static int g_px_swap = -1;

static void px_init(int swap)
{
    if (g_px_swap == swap) return;
    g_px_swap = swap;
    for (int i = 0; i < 1280; i++) {
        int v = i - 384;
        v = v < 0 ? 0 : v > 255 ? 255 : v;
        int hi = (v >> 3) << 11, lo = v >> 3;
        g_px[0][i] = (uint16_t)(swap ? lo : hi);
        g_px[1][i] = (uint16_t)((v >> 2) << 5);
        g_px[2][i] = (uint16_t)(swap ? hi : lo);
    }
}
static inline int pxi(int v) { return v < -384 ? 0 : v > 895 ? 1279 : v + 384; }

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
        if (b < m) s = block(x, b, D);
        if (!in) { if (s < lo) { in = 1; b0 = b; } continue; }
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

uint64_t cv_next(const cv_t *c, uint64_t at, uint64_t end)
{
    if (c->vlock != 1 || !c->lh || !(c->P > 0)) return at;
    int first, vis = visible(c->lh, &first);
    double Tf = c->P * c->lh / 2, lead = 3 * c->P, a = (double)at - c->v0 + lead, j = floor(a / Tf);
    if (a - j * Tf < lead + (first / 2.0 + vis + 1.5) * c->P) return at;
    double k = floor(((double)end - c->v0 + lead) / Tf);
    if ((c->lh & 1) && ((int64_t)(k - j) & 1) == 0) k -= 1;
    if (k <= j) k = j + 1;
    double to = c->v0 + k * Tf - lead;
    uint64_t t = to > 0 ? (uint64_t)to & ~7ull : 0;
    return t > at ? t : at;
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

/* PAL or NTSC on fsc: the bursts of the lines, each against the one before. PAL's swing by 90 degrees to and fro */
static int look_burst(const cv_t *c, const uint8_t *x, cline_t *l, int nl, double fsc, float S, look_t *r, int force)
{
    const int32_t us = (int32_t)(c->us * Q);
    uint32_t dpsi = fsc == c->fsc ? c->dpsi : (uint32_t)llround(fsc / c->fs * 4294967296.0);
    cpx_t z[MAXL], p1 = { 0, 0 }, p2 = { 0, 0 };
    float am[MAXL], amp = 0, tot = 0;
    int good = 0, cnt = 1, pairs = 0;
    for (int i = 0; i < nl; i++) {
        z[i] = corr(x, l[i].s + us * 58 / 10, l[i].s + us * 76 / 10, dpsi, &cnt);
        am[i] = 2 * cabs_(z[i]) / (float)cnt;
        l[i].zr = (int32_t)(z[i].r * 64); l[i].zi = (int32_t)(z[i].i * 64);
        if (am[i] > 0.12f * S) { amp += am[i]; good++; }
    }
    r->amp = good ? amp / (float)good : 0;
    if (good < 3 || good * 2 < nl) return 0;
    for (int i = 0; i + 1 < nl; i++) {
        if (l[i + 1].k != l[i].k + 1 || am[i] < 0.12f * S || am[i + 1] < 0.12f * S) continue;
        cpx_t q = { z[i + 1].r * z[i].r + z[i + 1].i * z[i].i, z[i + 1].i * z[i].r - z[i + 1].r * z[i].i };
        float m = cabs_(q);
        q.r /= m; q.i /= m;
        p1.r += q.r; p1.i += q.i;
        if (l[i].k & 1) { p2.r -= q.r; p2.i -= q.i; } else { p2.r += q.r; p2.i += q.i; }
        tot += 1; pairs++;
    }
    if (pairs < 2) return 0;
    float a1 = cabs_(p1) / tot, a2 = cabs_(p2) / tot;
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
static int32_t g_yf[LMAX + 2];
static uint32_t g_pc[LMAX + 1], g_ps[LMAX + 1];

typedef struct { int32_t p0, ds; int blk, gq, boff; } hgeo_t;    /* first pixel and a pixel's step, Q12; levels (Q6), gain, brightness */

/* the chroma of a line, a cell of 4 pixels: the samples turned down to 0 Hz, summed over W of them. Each sample's products
 * once, a cell is a difference of running sums (right even where those wrap). 0: it does not fit */
static int chroma_sums(const cv_t *c, const uint8_t *x, int n, const hgeo_t *h, uint32_t th, int *jA_)
{
    const int D = c->D, W = c->W, dc = 4 * h->ds, pc = h->p0 + h->ds * 3 / 2 - (W - 1) * Q / 2 + Q / 2;
    int jA = pc >> 12, jB = ((pc + (CELLS - 1) * dc) >> 12) + W;
    if (jA - D < 0 || jB + D > n || jB - jA > LMAX) return 0;
    uint32_t dpsi = c->dpsi, psi = (uint32_t)jA * dpsi + th, ac = 0, as = 0;
    g_pc[0] = g_ps[0] = 0;
    for (int j = jA; j < jB; j++, psi += dpsi) {
        int v = 2 * x[j] - x[j - D] - x[j + D];
        ac += (uint32_t)((v * g_sin[((psi >> 22) + 256) & 1023]) >> 4);
        as += (uint32_t)((v * g_sin[psi >> 22]) >> 4);
        g_pc[j - jA + 1] = ac; g_ps[j - jA + 1] = as;
    }
    *jA_ = pc - jA * Q;
    return 1;
}

/* U and V of the cells (255: white's height), into uv */
static int chroma_uv(cv_t *c, const uint8_t *x, int n, const cline_t *l, const hgeo_t *h, float gain, double at, int16_t uv[][2])
{
    int off, W = c->W, dc = 4 * h->ds;
    if (!chroma_sums(c, x, n, h, c->csys == CV_SECAM ? 0 : l->th, &off)) return 0;
    int whole = fabs(at - c->cprev - c->P) < 0.2 * c->P;     /* the line before is still there */
    if (c->csys != CV_SECAM) {
        /* the burst is 3 / 14 of white high in PAL, 1 / 5 in NTSC; the sums are W / 2 times the amplitude, 1024 for 1 */
        float k = (c->csys == CV_PAL ? 3.f / 14 : 0.2f) * 255.f / c->st.burst * 2.f / ((float)W * c->hp * 1024.f) * gain * (1.f + (float)c->sat / 100.f);
        int ku = (int)lrintf(k * 16777216.f);
        if (ku > 32767) ku = 32767;
        int kv = l->sw < 0 ? -ku : ku, pal = c->csys == CV_PAL && whole;
        for (int i = 0; i < CELLS; i++, off += dc) {
            int j = off >> 12;
            int U = ((int32_t)(g_ps[j + W] - g_ps[j]) >> 7) * ku >> 17, V = ((int32_t)(g_pc[j + W] - g_pc[j]) >> 7) * kv >> 17;
            /* PAL's delay line: the mean with the line before */
            uv[i][0] = (int16_t)(pal ? (U + c->ch[i][0]) >> 1 : U); uv[i][1] = (int16_t)(pal ? (V + c->ch[i][1]) >> 1 : V);
            c->ch[i][0] = (int16_t)U; c->ch[i][1] = (int16_t)V;
        }
        c->cprev = at;
        return 1;
    }
    /* SECAM: the subcarrier's frequency, from the angle between two cells. A line has one of the two colours, the other
     * one is the line before's */
    double turn = dc / (double)Q / c->fs, rest = ((l->sw > 0 ? F_DB : F_DR) - FSC_SECAM) * turn * 65536;    /* 65536ths of a turn a cell */
    float full = l->sw > 0 ? 0.493f * 255.f / 1.505f / 230e3f : -0.877f * 255.f / 1.902f / 280e3f;
    int kq = (int)lrintf(full * gain * (1.f + (float)c->sat / 100.f) / (float)(turn * 65536) * 65536.f), r0 = (int)lrint(rest);
    int m = l->sw > 0 ? 0 : 1, prev = 0, x1 = 0, y1 = 0;
    /* de-emphasis (85 kHz, a step of one cell, 0.35 us): Q12 */
    double K = 2 / (2 * M_PI * 85e3) / turn;
    int b0 = (int)lrint((1 + K / 3) / (1 + K) * 4096), b1 = (int)lrint((1 - K / 3) / (1 + K) * 4096), a1 = (int)lrint((K - 1) / (1 + K) * 4096);
    for (int i = 0; i < CELLS; i++, off += dc) {
        int j = off >> 12, a = iatan2(-((int32_t)(g_ps[j + W] - g_ps[j]) >> 4), (int32_t)(g_pc[j + W] - g_pc[j]) >> 4);
        /* the cells lie j Q12 apart, but their windows begin on whole samples: what the rounding is worth */
        int d = i ? (int16_t)(a - prev) : r0;
        prev = a;
        if (i) {
            int step = j - ((off - dc) >> 12);
            d = (int)(((int64_t)d * dc / step) >> 12);
        }
        d -= r0;
        if (d > 14000) d = 14000; else if (d < -14000) d = -14000;
        int y = (b0 * d + b1 * x1 + a1 * y1) >> 12;
        x1 = d; y1 = y;
        int v = (int)(((int64_t)y * kq) >> 16);
        v = v > 400 ? 400 : v < -400 ? -400 : v;
        uv[i][m] = (int16_t)v; uv[i][!m] = whole ? c->ch[i][!m] : 0;
        c->ch[i][m] = (int16_t)v;
    }
    c->cprev = at;
    return 1;
}

/* a line into its row. 0: it is not all there */
static int draw_line(cv_t *c, const uint8_t *x, int n, const cline_t *l, const hgeo_t *h, int colour, float gain, double at)
{
    const int D = c->D, lum = c->csys == CV_PAL || c->csys == CV_NTSC || c->csys == CV_SECAM ? colour : 0;
    int kA = h->p0 >> 12, kB = ((h->p0 + (TV_W - 1) * h->ds) >> 12) + 2;
    if (kA - 2 * D < 0 || kB + 2 * D > n || kB - kA > LMAX) return 0;
    if (lum) {
        const int c0 = c->c0, c1 = c->c1, c2 = c->c2;
        for (int k = kA; k < kB; k++)
            g_yf[k - kA] = (c0 * x[k] + c1 * (x[k - D] + x[k + D]) + c2 * (x[k - 2 * D] + x[k + 2 * D])) >> 2;
    } else for (int k = kA; k < kB; k++) g_yf[k - kA] = x[k] << 6;
    if (!(l->row & 7)) {                         /* the brightest, for the gain: 8 samples together, without what the noise adds there */
        int32_t top = 0;
        for (int k = 0; k + 7 < kB - kA; k += 4) {
            int32_t v = g_yf[k] + g_yf[k + 1] + g_yf[k + 2] + g_yf[k + 3] + g_yf[k + 4] + g_yf[k + 5] + g_yf[k + 6] + g_yf[k + 7];
            if (v > top) top = v;
        }
        float t = (float)top / 512.f - (float)h->blk / 64.f - c->st.noise;
        if (t > c->peak) c->peak += (t - c->peak) * 0.5f;
        if (t > c->pkw || !c->pkn) c->pkw = t;
        if (++c->pkn >= 36) {                    /* about a field's worth of lines: darker than before, half a second to follow, however few of the fields are decoded */
            double dt = at > c->pkat ? (at - c->pkat) / c->fs : 0.02;
            if (c->pkw < c->peak) c->peak += (c->pkw - c->peak) * (float)(1 - exp(-dt / 0.5));
            c->pkn = 0; c->pkat = at;
        }
    }
    int16_t uv[CELLS + 1][2];
    int col = colour && chroma_uv(c, x, n, l, h, gain, at, uv);
    uint16_t *o = c->pix[l->row];
    int32_t pos = h->p0 - kA * Q, ds = h->ds;
    const int blk = h->blk, gq = h->gq, boff = h->boff;
#define LUMA(p) ({ int k_ = (p) >> 12, f_ = (p) & 4095, a_ = g_yf[k_]; (((a_ + (((g_yf[k_ + 1] - a_) * f_) >> 12)) - blk) * gq >> 16) + boff; })
    if (col) {
        const uint16_t *R = g_px[0] + 384, *G = g_px[1] + 384, *B = g_px[2] + 384;
        uv[CELLS][0] = uv[CELLS - 1][0]; uv[CELLS][1] = uv[CELLS - 1][1];
        int r0 = 0, g0 = 0, b0 = 0;
        for (int i = 0; i <= CELLS; i++) {       /* (what the colour adds to red, green, blue: Q2, in a straight line from cell to cell) */
            int U = uv[i][0], V = uv[i][1];
            int r1 = (V * 1167) >> 8, g1 = -((U * 404 + V * 595) >> 8), b1 = (U * 2081) >> 8;
            if (i) {
                int dr = (r1 - r0) >> 2, dg = (g1 - g0) >> 2, db = (b1 - b0) >> 2;
                for (int j = 0; j < 4; j++, pos += ds, r0 += dr, g0 += dg, b0 += db) {
                    int Y = LUMA(pos), r = Y + (r0 >> 2), g = Y + (g0 >> 2), b = Y + (b0 >> 2);
                    if ((unsigned)(r + 384) > 1279) r = pxi(r) - 384;
                    if ((unsigned)(g + 384) > 1279) g = pxi(g) - 384;
                    if ((unsigned)(b + 384) > 1279) b = pxi(b) - 384;
                    *o++ = R[r] | G[g] | B[b];
                }
            }
            r0 = r1; g0 = g1; b0 = b1;
        }
        c->st.colour++;
    } else {
        for (int i = 0; i < TV_W; i++, pos += ds) { int y = pxi(LUMA(pos)); *o++ = g_px[0][y] | g_px[1][y] | g_px[2][y]; }
    }
#undef LUMA
    c->age[l->row] = l->fld + 1;
    c->dirty[l->row] = 1;
    c->st.drawn++;
    return 1;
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
    px_init(c->swap);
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
    int32_t at[MAXL + 1];
    float lb[MAXL + 1], tk[MAXL + 1];            /* a line's own blanking; its sync's bottom */
    if (done > MAXL) done = MAXL;
    for (int k = 0; k <= done && k <= MAXL; k++) {
        int32_t g = (int32_t)lrint(a + k * b);
        at[k] = g; tk[k] = -1;
        while (hp < h && p[hi[hp]].t0 < g - tol) hp++;
        if (hp < h && own[hp] && p[hi[hp]].t0 <= g + tol) { at[k] = p[hi[hp]].t0; tk[k] = p[hi[hp]].tip; }
    }
    double Tf = c->lh ? P * c->lh / 2 : 0;
    for (int k = 0; k < done; k++) {
        cline_t *L = &l[nl];
        int32_t s = at[k];
        if (k > 0 && k + 1 <= done) s = (at[k - 1] + 2 * s + at[k + 1]) >> 2;
        L->s = s; L->k = k; L->row = -1; L->sw = 0; L->th = 0;
        if (s + (int32_t)((act0 + actw) * us) + (c->W + 3 * c->D + 2) * Q > n * Q) { done = k; break; }
        if (c->lh && c->vlock) {
            double t = base + s / (double)Q - c->v0, j = floor((t + 0.25 * P) / Tf);
            int hd = (int)floor((t - j * Tf) / P * 2 + 0.5), r = hd - fv;
            if (!(c->lh & 1)) r >>= 1;
            if (r >= 0 && r < vis << (c->lh & 1)) {
                L->row = r;
                L->fld = c->field + (uint32_t)(int32_t)j;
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
    g.ds = (int32_t)lrint(actw * c->us / TV_W * Q);
    g.gq = (int)lrintf(255.f / w * (1.f + (float)c->contrast / 100.f) * 1024.f);
    g.boff = c->bright * 255 / 200;
    for (int i = 0; i < nl; i++) {               /* each line's own blanking: hum, and what the AC coupling does */
        float w0 = tk[l[i].k] >= 0 ? tk[l[i].k] + S : c->blk;
        lb[i] = mean_at(x, n, l[i].s + us * 54 / 10, l[i].s + us * 90 / 10);
        if (lb[i] < 0 || fabsf(lb[i] - w0) > 0.4f * S) lb[i] = w0;
    }
    for (int i = 0; i < nl; i++) {
        g.p0 = l[i].s + (int32_t)(act0 * us);
        float sum = 0;                           /* (five lines together: less noise, no streaks) */
        int m = 0;
        for (int j = i - 2; j <= i + 2; j++) if (j >= 0 && j < nl) { sum += lb[j]; m++; }
        g.blk = (int)lrintf(sum / (float)m * 64.f);
        double at = base + l[i].s / (double)Q;
        if (col && c->csys == CV_SECAM && i + 1 < nl && fabs(at - c->cprev - c->P) >= 0.2 * c->P) {
            /* SECAM's other colour comes from the line before, which is not there: the one after it has the same */
            hgeo_t g1 = g;
            int16_t uv[CELLS + 1][2];
            g1.p0 = l[i + 1].s + (int32_t)(act0 * us);
            if (l[i + 1].k == l[i].k + 1 && chroma_uv(c, x, n, &l[i + 1], &g1, wn / w, at + c->P, uv)) c->cprev = at - c->P;
        }
        draw_line(c, x, n, &l[i], &g, col, wn / w, at);
    }
    return used;
}
