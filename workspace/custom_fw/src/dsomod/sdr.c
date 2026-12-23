/* sdr.c - a station's I/Q pairs to sound (sdr.h, docs/SDR.md) */
#include "ddcw.h"
#include "ddch.h"
#include "sdr.h"
#include "fir16.h"
#include "spec_dsp.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

const char *const SDR_NAMES[SDR_MODES] = { "wfm", "nfm", "am", "usb", "lsb", "cw" };
const double SDR_BW[SDR_MODES] = { 200e3, 12.5e3, 10e3, 2.8e3, 2.8e3, 500 };

#define TURN 65536                          /* sdr_atan2()'s unit: a turn */
#define FRAC 32                             /* the sound in tmp: that many parts of x */
#define SOUND 9                             /* the shift that gives them: Q15 by x / 2 */
#define LIM 23170                           /* 2 * LIM^2 < 2^31 */

/* ---------------------------------------------------------------- tables */
static int16_t g_cs[1024 + 256];            /* sin, Q15; cos 256 further */
static uint32_t g_at[258];                  /* atan(k / 256), 1/16 of 1/65536 turn */
static uint32_t g_rec[258];                 /* 2^34 / (32768 + 128 k): no division for each sample */
static uint16_t g_rec2[512], g_at2[1025];   /* the same two for phase(): 1 / (512.5 + k), atan((k + 0.5) / 1024) */

static void tables(void)
{
    if (g_cs[256]) return;
    for (int i = 0; i < 1024 + 256; i++) g_cs[i] = (int16_t)lrint(32767 * sin(2 * M_PI * i / 1024));
    for (int i = 0; i < 258; i++) g_rec[i] = (uint32_t)llrint(17179869184.0 / (32768 + 128 * i));
    for (int i = 0; i < 258; i++) g_at[i] = (uint32_t)lrint(atan(i / 256.0) / (2 * M_PI) * TURN * 16);
    for (int i = 0; i < 512; i++) g_rec2[i] = (uint16_t)lrint(512 * 65535 / (512.5 + i));
    for (int i = 0; i < 1025; i++) g_at2[i] = (uint16_t)lrint(atan((i + 0.5) / 1024) / (2 * M_PI) * TURN);
}

int sdr_atan2(int32_t y, int32_t x)
{
    tables();
    uint32_t ax = x < 0 ? 0u - (uint32_t)x : (uint32_t)x, ay = y < 0 ? 0u - (uint32_t)y : (uint32_t)y;
    int swap = ay > ax;
    if (swap) { uint32_t t = ax; ax = ay; ay = t; }
    if (!ax) return 0;
    int s = 16 - __builtin_clz(ax);                  /* to 32768 .. 65535: 16 bits are enough for the ratio */
    if (s > 0) { ax >>= s; ay >>= s; } else { ax <<= -s; ay <<= -s; }
    uint32_t j = (ax - 32768) >> 7, rec = g_rec[j] - ((g_rec[j] - g_rec[j + 1]) * (ax & 127) >> 7);
    uint32_t q = (uint32_t)((uint64_t)ay * rec >> 18);       /* 0 .. 65536 */
    if (q > 65536) q = 65536;
    uint32_t i = q >> 8, f = q & 255, a = (g_at[i] * 256 + (g_at[i + 1] - g_at[i]) * f + 2048) >> 12;
    int r = (int)a;
    if (swap) r = TURN / 4 - r;
    if (x < 0) r = TURN / 2 - r;
    return y < 0 ? -r : r;
}

/* where the pair (x, y), at most 16 bits each, points, 1/65536 turn; within
 * 12 of them (75 dB under an FM station's swing), in a quarter of the time */
static inline int32_t phase(int32_t y, int32_t x)
{
    uint32_t ax = x < 0 ? 0u - (uint32_t)x : (uint32_t)x, ay = y < 0 ? 0u - (uint32_t)y : (uint32_t)y, t;
    int swap = ay > ax;
    if (swap) { t = ax; ax = ay; ay = t; }
    if (!ax) return 0;
    int s = __builtin_clz(ax) - 16;                  /* to 32768 .. 65535 */
    t = (ay << s) * g_rec2[((ax << s) >> 6) - 512] >> 21;     /* the ratio, 0 .. 1024 */
    int32_t r = g_at2[t];
    if (swap) r = TURN / 4 - r;
    if (x < 0) r = TURN / 2 - r;
    return y < 0 ? -r : r;
}

int sdr_phase(int32_t y, int32_t x) { tables(); return phase(y, x); }

static uint32_t isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    for (; b; b >>= 2) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
    }
    return r;
}

/* --------------------------------------------------------------- filters */
static double bessel0(double x)
{
    double s = 1, t = 1;
    for (int k = 1; k < 30; k++) { t *= x / (2 * k) * (x / (2 * k)); s += t; }
    return s;
}

/* a low-pass: -6 dB at fc, 55 dB down tw / 2 further; returns the taps */
static int lowpass(int16_t *h, int max, double fs, double fc, double tw)
{
    max -= 4;
    int n = (int)ceil(47 / (14.36 * tw / fs)) | 1;
    if (n > max - 1) n = max - 1;                    /* (max is even) */
    if (n < 3) n = 3;
    double v[SDR_MAXT2], sum = 0, b0 = bessel0(5.1);
    for (int i = 0; i < n; i++) {
        double t = i - (n - 1) / 2.0, u = 2 * t / (n - 1), a = 2 * M_PI * fc / fs * t;
        v[i] = (fabs(t) < 1e-9 ? 1 : sin(a) / a) * bessel0(5.1 * sqrt(1 - u * u > 0 ? 1 - u * u : 0)) / b0;
        sum += v[i];
    }
    for (int i = 0; i < n; i++) { long c = lrint(v[i] / sum * 32768); h[i] = (int16_t)(c > 32767 ? 32767 : c); }
    do h[n++] = 0; while (n & 3);                    /* (fir16.h; one at least, for the second h2) */
    return n;
}

/* the first half of n taps, the same from both ends: a low-pass to fc, -6 dB
 * there, with the slope that so many taps give. droop: what the CIC before
 * it took from the band's edge is given back (its output is at fs) */
static void half_taps(int16_t *h, int n, double fs, double fc, int droop)
{
    double v[SDR_MAXT2 / 2], sum = 0, b0 = bessel0(5.1);
    for (int i = 0; i < n / 2; i++) {
        double t = i - (n - 1) / 2.0, u = 2 * t / (n - 1), a = 0;
        if (!droop) a = sin(2 * M_PI * fc / fs * t) / (M_PI * t);
        else for (int k = 0; k < 64; k++) {
            double f = (k + 0.5) / 64 * fc / fs, c = sin(M_PI * f) / (M_PI * f);
            a += 2 * cos(2 * M_PI * f * t) / (c * c * c) * fc / fs / 64;
        }
        v[i] = a * bessel0(5.1 * sqrt(1 - u * u)) / b0;
        sum += 2 * v[i];
    }
    for (int i = 0; i < n / 2; i++) h[i] = (int16_t)lrint(v[i] / sum * 32768);
}

/* FM for a stream: every pair is demodulated at the rate that it comes at.
 * Taps the same from both ends and an even d2: fir16_even() needs that */
static int plan_lite(sdr_t *p)
{
    if (p->mode == SDR_FM && p->holes) {
        p->d1 = 1; p->d2 = 1; p->shift = 0;
        p->r1 = 1 / p->Tr; p->rate = fmh_out(p->Tr) / p->Tr;          /* (r1: the sound is in turns a run) */
        return fmh_plan(p->holes, p->points, 1 / p->fs, p->Tr, p->off, p->mirror);
    }
    if (p->mode != SDR_FM || p->fs < 1.2 * p->bw || p->fs < 70000) return -1;
    p->d1 = 1; p->r1 = p->fs; p->shift = 0;
    if (p->clean) p->n1 = 1;
    else p->n1 = (int)ceil(47 / (14.36 * 0.25 * p->bw / p->fs) / 4) * 4;
    if (p->n1 > SDR_MAXT1) p->n1 = SDR_MAXT1;
    if (p->runs) {                                   /* short ones: each run loses their length (fm_runs(); n2: the pairs of 1/19000 s) */
        p->n1 = 8; p->n2 = (int)lrint(p->fs / 19000); p->d2 = SDR_RUNS_HOP; p->rate = p->fs / SDR_RUNS_HOP;
        half_taps(p->h1, p->n1, p->fs, p->bw / 2, 1);
        return 0;
    }
    if (!p->clean) half_taps(p->h1, p->n1, p->fs, p->bw / 2, 1);
    /* 13 kHz of sound at 31 kSa/s and a little more: what folds back lands above it (and the 19 kHz pilot stays out). Less to
     * filter here and to send over the air than with room for both slopes */
    double fa = p->hifi ? 15000 : 13000;
    p->d2 = (int)(p->r1 / (2 * fa + (p->hifi ? 8000 : 5000)) * 1.0001) & ~1;
    if (p->d2 < 2) return -1;
    p->rate = p->r1 / p->d2;
    double tw = p->hifi ? 4000 : p->rate - 2 * fa < 5500 ? p->rate - 2 * fa : 5500;
    p->n2 = (int)ceil(47 / (14.36 * tw / p->r1) / 8) * 8;
    if (p->n2 > SDR_MAXT2 - 8) p->n2 = SDR_MAXT2 - 8;
    half_taps(p->h2[0], p->n2, p->r1, fa + tw / 2, 0);
    return 0;
}

int sdr_plan(sdr_t *p)
{
    tables();
    if (!(p->bw > 0)) p->bw = SDR_BW[p->mode];
    if (p->lite) return plan_lite(p);
    if (!(p->fs >= 1.2 * p->bw)) return -1;
    double need = 1.25 * p->bw > 8000 ? 1.25 * p->bw : 8000;
    p->d1 = (int)(p->fs / need * 1.0001);
    if (p->d1 < 1) p->d1 = 1;
    p->r1 = p->fs / p->d1;
    p->n1 = lowpass(p->h1, SDR_MAXT1, p->fs, p->bw / 2, 0.25 * p->bw);
    p->shift = p->mode == SDR_USB ? p->bw / 2 : p->mode == SDR_LSB ? -p->bw / 2 : 0;
    double fa = p->mode == SDR_FM ? 15000 : p->mode == SDR_NFM ? 0.3 * p->bw : p->mode == SDR_AM ? p->bw / 2 :
                p->mode == SDR_CW ? SDR_CWTONE + p->bw / 2 : p->bw;
    if (fa > 15000) fa = 15000;
    if (p->mode == SDR_FM && fa > 0.4 * p->bw) fa = 0.4 * p->bw;
    /* the 19 kHz pilot and what is above it stay out of an FM station's sound */
    double tw = fa >= 14000 ? 4000 : 0.28 * fa;
    if (fa + tw > 0.5 * p->r1) { fa = 0.43 * p->r1; tw = 0.07 * p->r1; }
    double rate = 2 * (fa + tw) > 8000 ? 2 * (fa + tw) : 8000;
    p->d2 = (int)(p->r1 / rate * 1.0001);
    if (p->d2 < 1) p->d2 = 1;
    p->rate = p->r1 / p->d2;
    p->n2 = lowpass(p->h2[0], SDR_MAXT2, p->r1, fa + tw / 2, tw);
    p->h2[1][0] = 0;
    memcpy(p->h2[1] + 1, p->h2[0], (size_t)(p->n2 - 1) * sizeof p->h2[0][0]);
    return 0;
}

/* ------------------------------------------------------------- the piece */
static inline int32_t clamp(int32_t v, int32_t m) { return v > m ? m : v < -m ? -m : v; }

/* a histogram's value below which the share q of the entries lies */
static int hist_q(const uint32_t *h, int n, double q)
{
    uint32_t all = 0, s = 0;
    for (int i = 0; i < n; i++) all += h[i];
    for (int i = 0; i < n; i++) { s += h[i]; if (s >= q * all && s) return i; }
    return n - 1;
}

/* FM in a stream, down to the sound before its gain (tmp). As sdr_run()'s own
 * loop, for less: what the mixer would take out, a carrier that is a little
 * off the middle, stays and becomes a constant in the sound, which goes with
 * its middle; a pair's phase less the last one's in place of a product of
 * both; the reports are worked out from some of the pairs. The pairs have to
 * stay under 16384 */
static int fm_lite(const sdr_t *p, const int16_t *iq, int n, int32_t *tmp, int max, sdr_res_t *r, sdr_mpx_t mpx, void *arg)
{
    static uint32_t hist[256];
    sdr_cont_t *c = p->cont;
    int go = c->on, have = go ? c->have : 0, nx = go ? c->nx : 0, sk = go ? c->skx : 0, out = 0, n1 = p->n1, n2 = p->n2, first = !go;
    int32_t last = go ? c->li : 0;
    int64_t pow2 = 0, env1 = 0, env2 = 0, sumx = 0;
    uint32_t ne = 0, nsx = 0;
    /* the pilot and a place beside it, in about 20 ms */
    uint32_t pp[2] = { 0, 0 }, dpp[2] = { (uint32_t)llrint(19000 / p->r1 * 4294967296.0), (uint32_t)llrint(20700 / p->r1 * 4294967296.0) };
    int64_t pc[2] = { 0, 0 }, pd[2] = { 0, 0 };
    int pn = 0, plen = (int)(p->r1 / 50);
    memset(hist, 0, sizeof hist);
    for (int at = 0; at < n; ) {
        int m = n - at < SDR_BLOCK ? n - at : SDR_BLOCK, k = 0;
        memcpy(c->bz + have, iq + 2 * at, (size_t)m * 4);
        at += m; have += m;
        if (p->tick) p->tick();
        int cnt = have - n1 + 1;
        int16_t *o = c->bx + nx;
        const int32_t *z = c->bz;
        int32_t s = 0;
        if (first && cnt > 0) {
            int32_t si = 16384, sq = 16384;
            if (p->clean) last = phase(z[0] >> 16, (int16_t)z[0]);
            else { fir16_iq_even(z, p->h1, n1 / 2, &si, &sq); last = phase(sq >> 15, si >> 15); }
            first = 0;
        }
        for (; k < cnt; k++) {
            int32_t si = 16384, sq = 16384;
            if (p->clean) { si = (int16_t)z[k]; sq = z[k] >> 16; }
            else { fir16_iq_even(z + k, p->h1, n1 / 2, &si, &sq); si >>= 15; sq >>= 15; }
            int32_t a = phase(sq, si), v = (int16_t)(a - last);
            last = a;
            s += v;
            o[k] = (int16_t)(v >> 1);
            if (k & 15) continue;
            uint32_t e2 = (uint32_t)(si * si) + (uint32_t)(sq * sq), e = isqrt(e2);
            pow2 += e2; env1 += e; env2 += (int64_t)e * e; ne++;
            hist[(v + TURN / 2) >> 8 & 255]++;
        }
        if (cnt > 0) {
            if (p->mirror) for (k = 0; k < cnt; k++) o[k] = (int16_t)-o[k];
            if (mpx) mpx(arg, o, cnt);
            sumx += s; nsx += (uint32_t)cnt;
            memmove(c->bz, c->bz + cnt, (size_t)(have - cnt) * 4);
            have -= cnt; nx += cnt;
            for (k = 0; k < cnt && pn < plen; k++, pn++)
                for (int q = 0; q < 2; q++) {
                    pc[q] += o[k] * g_cs[(pp[q] >> 22) + 256];
                    pd[q] += o[k] * g_cs[pp[q] >> 22];
                    pp[q] += dpp[q];
                }
        }
        int i = sk;
        for (; i + n2 <= nx && out < max; i += p->d2) tmp[out++] = fir16_even(c->bx + i, p->h2[0], n2 / 2) >> SOUND;
        /* what the filter still needs, from an even place on */
        if (i > nx) { sk = i - nx; nx = 0; }
        else { memmove(c->bx, c->bx + i, (size_t)(nx - i) * 2); nx -= i; sk = 0; }
    }
    c->have = have; c->nx = nx; c->skx = sk; c->li = last;
    if (!out || !ne) return 0;
    double hz = p->r1 / TURN, mean = (double)env1 / ne, var = (double)env2 / ne - mean * mean, w[2];
    r->level = sqrt((double)pow2 / ne);
    r->snr = var > 0 && mean > 0 ? 10 * log10(mean * mean / (2 * var)) : 60;
    if (r->snr > 60) r->snr = 60;
    r->offset = (double)sumx / nsx * hz - p->off;
    if (p->mirror) r->offset = -r->offset;
    r->dev = (hist_q(hist, 256, 0.99) - hist_q(hist, 256, 0.01)) * 256 * hz / 2;
    for (int q = 0; q < 2 && pn; q++) { double a = pc[q] / 32767.0 / pn, b = pd[q] / 32767.0 / pn; w[q] = 4 * sqrt(a * a + b * b) * hz; }
    r->pilot = pn == plen && w[0] > 2.5 * w[1] && w[0] > 1500 ? sqrt(w[0] * w[0] - w[1] * w[1]) : 0;
    return out;
}

/* the same for runs with parts left out between them (p->runs). There is no
 * time for a long filter at both ends of each run: a sound sample is how far
 * the phase went in 1/19000 s. Such a sum is zero at 19 kHz, where the pilot
 * is, and at 38 and 57 kHz, in the middle of what stereo and RDS add */
static int fm_runs(const sdr_t *p, const int16_t *iq, int32_t *tmp, int max, sdr_res_t *r)
{
    static uint32_t hist[256];
    static int32_t sum[1024];
    sdr_runs_t *u = p->runs;
    sdr_cont_t *c = p->cont;
    int len = p->n2, n1 = p->n1, k1 = u->pairs - n1, each = (k1 - 2 - len) / SDR_RUNS_HOP + 1, out = 0;     /* (2: the pairs until the mixer is full) */
    int64_t pow2 = 0, env1 = 0, env2 = 0, sumx = 0;
    uint32_t ne = 0, nsx = 0;
    int32_t scale = (FRAC << 16) / len;
    memset(hist, 0, sizeof hist);
    u->nmarks = 0;
    if (k1 >= 1024 || each < 1 || u->n < 1) return 0;
    uint32_t at = c->on ? c->u : u->at[0];               /* the sample that tmp[0] is */
    int32_t v0 = c->v;
    int any = c->on;
    u->from = at;
    for (int i = 0; i < u->n; i++, iq += 2 * u->pairs) {
        int o = (int)(u->at[i] - at);
        if (p->tick && !(i & 31)) p->tick();
        if (o < out || o + each > max || u->nmarks >= u->max) continue;
        memcpy(c->bz, iq, (size_t)u->pairs * 4);
        const int32_t *z = c->bz;
        int32_t last = 0, s = 0;
        for (int k = 2; k <= k1; k++) {
            int32_t si = 16384, sq = 16384;
            fir16_iq_even(z + k, p->h1, n1 / 2, &si, &sq);
            si >>= 15; sq >>= 15;
            int32_t a = phase(sq, si);
            if (k > 2) s += (int16_t)(a - last);
            last = a;
            sum[k - 2] = s;
            if (k & 15) continue;
            uint32_t e2 = (uint32_t)(si * si) + (uint32_t)(sq * sq), e = isqrt(e2);
            pow2 += e2; env1 += e; env2 += (int64_t)e * e; ne++;
            hist[((sum[k - 2] - sum[k - 3]) + TURN / 2) >> 8 & 255]++;
        }
        sumx += s; nsx += (uint32_t)(k1 - 2);
        int32_t *t = tmp + o;
        for (int j = 0; j < each; j++) {
            int64_t v = (int64_t)(sum[SDR_RUNS_HOP * j + len] - sum[SDR_RUNS_HOP * j]) * scale >> 16;
            t[j] = p->mirror ? -(int32_t)v : (int32_t)v;
        }
        /* a straight line from the last sample that is known */
        if (!any) { v0 = t[0]; any = 1; }
        for (int j = out, m = o - out + 1; j < o; j++) tmp[j] = v0 + (int32_t)((int64_t)(t[0] - v0) * (j - out + 1) / m);
        v0 = t[each - 1];
        u->marks[u->nmarks][0] = (int16_t)o; u->marks[u->nmarks++][1] = (int16_t)each;
        out = o + each;
    }
    c->u = at + (uint32_t)out; c->v = v0;
    if (!out || !ne) return 0;
    double hz = p->r1 / TURN, mean = (double)env1 / ne, var = (double)env2 / ne - mean * mean;
    r->level = sqrt((double)pow2 / ne);
    r->snr = var > 0 && mean > 0 ? 10 * log10(mean * mean / (2 * var)) : 60;
    if (r->snr > 60) r->snr = 60;
    r->offset = (double)sumx / nsx * hz - p->off;
    if (p->mirror) r->offset = -r->offset;
    r->dev = (hist_q(hist, 256, 0.99) - hist_q(hist, 256, 0.01)) * 256 * hz / 2;
    r->pilot = 0;
    return out;
}

/* and for short ones with short holes: fmh.h has it all */
static int fm_holes(const sdr_t *p, const int16_t *iq, int n, int32_t *tmp, int max, sdr_res_t *r)
{
    fmh_res_t h;
    int out = fmh_run(p->holes, iq, n / p->points, tmp, max, &h);
    for (int i = 0; i < out; i++) tmp[i] *= TURN * FRAC / (1 << 20);
    r->level = h.level; r->snr = h.snr; r->offset = h.offset; r->dev = h.dev; r->pilot = h.pilot; r->doubt = h.doubt; r->missing = h.missing; r->cut = h.cut;
    return out;
}

#define PAIR(i, q) (int32_t)((uint32_t)(q) << 16 | (uint16_t)(i))
int sdr_run(const sdr_t *p, const int16_t *iq, int n, int16_t *pcm, int32_t *tmp, int max, double *gain, sdr_res_t *r,
            sdr_mpx_t mpx, void *arg)
{
    static int32_t sbz[SDR_BLOCK + SDR_MAXT1];       /* I below, Q above */
    static int16_t sbx[SDR_BLOCK + SDR_MAXT2] __attribute__((aligned(4)));     /* what is demodulated, halved */
    static uint32_t hist[1024];
    sdr_cont_t *c = p->cont;
    int go = c && c->on;                             /* Gapless: on from the last call */
    int32_t *bz = c ? c->bz : sbz;
    int16_t *bx = c ? c->bx : sbx;
    double off = p->off + (p->mirror ? -p->shift : p->shift);
    uint32_t ph = go ? c->ph : 0, dph = (uint32_t)(int32_t)llrint(off / p->fs * 4294967296.0);
    uint32_t ps = go ? c->ps : 0, dps = (uint32_t)(int32_t)llrint((p->mode == SDR_CW ? SDR_CWTONE : p->shift) / p->r1 * 4294967296.0);
    int have = go ? c->have : 0, skip = go ? c->skip : 0, nx = go ? c->nx : 0, seen = nx, skx = go ? c->skx : 0, out = 0;
    int fm = p->mode == SDR_FM || p->mode == SDR_NFM;
    int32_t li = go ? c->li : 0, lq = go ? c->lq : 0;        /* FM: the pair before */
    int first = !go, every = 0;
    int64_t pow2 = 0, env1 = 0, env2 = 0, sumx = 0;
    uint32_t np = 0, ne = 0, nsx = 0;
    /* the pilot and a place beside it, 20 ms at a time */
    int pil = p->mode == SDR_FM && p->r1 > 45000, pn = 0, plen = (int)(p->r1 / 50);
    uint32_t pp[2] = { 0, 0 }, dpp[2] = { (uint32_t)llrint(19000 / p->r1 * 4294967296.0), (uint32_t)llrint(20700 / p->r1 * 4294967296.0) };
    int64_t pc[2] = { 0, 0 }, pd[2] = { 0, 0 };
    double pw[2] = { 0, 0 };
    int pblocks = 0, pall = 0;                       /* (measured in one block of four: it only tells whether it is there) */
    memset(r, 0, sizeof *r);
    memset(hist, 0, sizeof hist);
    r->snr = r->depth = NAN;
    tables();
    double hz = p->r1 / TURN;
    if (p->lite) {
        out = !c ? 0 : p->holes ? fm_holes(p, iq, n, tmp, max, r) : p->runs ? fm_runs(p, iq, tmp, max, r) : fm_lite(p, iq, n, tmp, max, r, mpx, arg);
        if (!out) return 0;
        r->n = out;
        goto sound;
    }
    for (int at = 0; at < n; ) {
        int m = n - at;
        if (m > SDR_BLOCK) m = SDR_BLOCK;
        int32_t *o = bz + have;
        const int16_t *x = iq + 2 * at;
        if (dph || p->mirror)
            for (int k = 0; k < m; k++, x += 2) {
                int32_t c = g_cs[(ph >> 22) + 256], s = g_cs[ph >> 22], a = x[0], b = x[1];
                ph += dph;
                int32_t u = (a * c + b * s) >> 15, v = (b * c - a * s) >> 15;
                u = clamp(u, LIM); v = clamp(p->mirror ? -v : v, LIM);
                o[k] = PAIR(u, v);
            }
        else for (int k = 0; k < m; k++, x += 2) { int32_t u = clamp(x[0], LIM), v = clamp(x[1], LIM); o[k] = PAIR(u, v); }
        at += m;
        have += m;
        if (p->tick) p->tick();
        int j = skip;
        for (; j + p->n1 <= have; j += p->d1) {
            int32_t si = 16384, sq = 16384;
            fir16_iq(bz + j, p->h1, p->n1, &si, &sq);
            int32_t zi = clamp(si >> 15, LIM), zq = clamp(sq >> 15, LIM);
            uint32_t e2 = (uint32_t)(zi * zi) + (uint32_t)(zq * zq);
            pow2 += e2; np++;
            int32_t v;
            if (fm) {
                v = first ? 0 : sdr_atan2(zq * li - zi * lq, zi * li + zq * lq);
                li = zi; lq = zq;
                if (!(++every & 15)) { uint32_t e = isqrt(e2 << 2); env1 += e; env2 += (int64_t)e * e; ne++; }
                if (first) { first = 0; continue; }
                sumx += v; nsx++;
                hist[(v + TURN / 2) >> 6 & 1023]++;
                if (pil) {
                    if (!(pall & 3)) for (int q = 0; q < 2; q++) {
                        pc[q] += (int64_t)v * g_cs[(pp[q] >> 22) + 256];
                        pd[q] += (int64_t)v * g_cs[pp[q] >> 22];
                        pp[q] += dpp[q];
                    }
                    if (++pn == plen) {
                        for (int q = 0; q < 2; q++) {
                            if (pall & 3) { pp[q] += dpp[q] * (uint32_t)plen; continue; }
                            double c = pc[q] / 32767.0 / plen, s = pd[q] / 32767.0 / plen;
                            pw[q] += 4 * (c * c + s * s);
                            pc[q] = pd[q] = 0;
                        }
                        if (!(pall & 3)) pblocks++;
                        pn = 0; pall++;
                    }
                }
            } else if (p->mode == SDR_AM) v = (int32_t)isqrt(e2);
            else {                                   /* the side band back to its place, the real part */
                v = (zi * g_cs[(ps >> 22) + 256] - zq * g_cs[ps >> 22]) >> 15;
                ps += dps;
            }
            bx[nx++] = (int16_t)(v >> 1);
            if (nx == SDR_BLOCK + p->n2) {
                int i = skx;
                if (mpx) mpx(arg, bx + seen, nx - seen);
                for (; i + p->n2 <= nx && out < max; i += p->d2) {
                    tmp[out++] = fir16(bx + (i & ~1), p->h2[i & 1], p->n2) >> SOUND;
                }
                skx = i > nx ? i - nx : 0;
                int keep = i > nx ? 0 : nx - i;
                memmove(bx, bx + nx - keep, (size_t)keep * 2);
                nx = seen = keep;
            }
        }
        skip = j > have ? j - have : 0;
        int keep = j > have ? 0 : have - j;
        memmove(bz, bz + have - keep, (size_t)keep * 4);
        have = keep;
    }
    if (mpx && nx > seen) mpx(arg, bx + seen, nx - seen);
    {
        int i = skx;
        for (; i + p->n2 <= nx && out < max; i += p->d2) tmp[out++] = fir16(bx + (i & ~1), p->h2[i & 1], p->n2) >> SOUND;
        if (c) {                                     /* for the next call: what the filters still need */
            int keep = i > nx ? 0 : nx - i;
            memmove(bx, bx + nx - keep, (size_t)keep * 2);
            c->skx = i > nx ? i - nx : 0; c->nx = keep;
            c->have = have; c->skip = skip; c->ph = ph; c->ps = ps; c->li = li; c->lq = lq;
        }
    }
    if (!out || !np) return 0;
    r->n = out;
    r->level = sqrt((double)pow2 / np);
    if (fm && ne && nsx) {
        double m = (double)env1 / ne, var = (double)env2 / ne - m * m;
        r->snr = var > 0 && m > 0 ? 10 * log10(m * m / (2 * var)) : 60;
        if (r->snr > 60) r->snr = 60;
        r->offset = (double)sumx / nsx * hz;
        r->dev = (hist_q(hist, 1024, 0.99) - hist_q(hist, 1024, 0.01)) * 64 * hz / 2;
        if (pblocks) {
            double a = sqrt(pw[0] / pblocks) * hz, b = sqrt(pw[1] / pblocks) * hz;
            r->pilot = a > 2.5 * b && a > 1500 ? sqrt(a * a - b * b) : 0;
        }
    }
sound:;
    /* the middle out, and the sound's extremes: 99.5 % of the samples */
    int64_t sum = 0;
    int32_t lo = tmp[0], hi = tmp[0];
    for (int i = 0; i < out; i++) { sum += tmp[i]; if (tmp[i] < lo) lo = tmp[i]; if (tmp[i] > hi) hi = tmp[i]; }
    int32_t mean = (int32_t)(sum / out);
    if (p->mode == SDR_AM && hi > lo) {
        memset(hist, 0, sizeof hist);
        uint32_t w = (uint32_t)(hi - lo) / 1023 + 1;
        for (int i = 0; i < out; i++) hist[(uint32_t)(tmp[i] - lo) / w]++;
        double a = lo + (double)w * (hist_q(hist, 1024, 0.01) + 0.5), b = lo + (double)w * (hist_q(hist, 1024, 0.99) + 0.5);
        r->depth = a + b > 0 ? (b - a) / (b + a) : 0;
    }
    int32_t a = p->deemph > 0 ? (int32_t)lrint(32768 * (1 - exp(-1 / (p->deemph * p->rate)))) : 0, top = 0;
    int64_t y = go ? c->y : 0;
    /* Gapless: the middle followed at 20 Hz, from the first piece's on */
    int64_t ad = llrint(8388608 * (1 - exp(-2 * M_PI * (p->runs ? 2 : 20) / p->rate)));       /* (with parts left out: slower, a tone and the parts beat) */
    int64_t dc = go ? c->dc : (int64_t)mean * 65536;
    for (int i = 0; i < out; i++) {
        int32_t v = tmp[i] - mean;
        if (c) { v = tmp[i] - (int32_t)(dc >> 16); dc += ((int64_t)tmp[i] * 65536 - dc) * ad >> 23; }
        if (a) { y += ((int64_t)v * 256 - y) * a >> 15; v = (int32_t)(y >> 8); }
        tmp[i] = v;
        if (v < 0) v = -v;
        if (v > top) top = v;
    }
    memset(hist, 0, sizeof hist);
    uint32_t w = (uint32_t)top / 1023 + 1;
    for (int i = 0; i < out; i++) hist[(uint32_t)(tmp[i] < 0 ? -tmp[i] : tmp[i]) / w]++;
    double pk = (double)w * (hist_q(hist, 1024, 0.995) + 1);
    r->peak = pk / FRAC * (fm ? hz : 1);
    /* quiet is quiet: noise is not turned up as loud as speech */
    double least = p->mode == SDR_FM ? 2000 / hz : p->mode == SDR_NFM ? 250 / hz : p->mode == SDR_AM ? 0.03 * r->level : 4;
    if (pk < least * FRAC) pk = least * FRAC;
    double g = 0.7 * 32767 / pk, g0;
    if (*gain > 0 && g > *gain) g = *gain + 0.35 * (g - *gain);      /* louder slowly, quieter at once */
    g0 = *gain > 0 ? *gain : g;
    *gain = g;
    while (g >= 32000) g /= 2;                       /* (cannot be) */
    while (g0 >= 32000) g0 /= 2;
    /* Gapless: from the last piece's gain to this one, along the piece (quieter: in its first eighth) */
    int64_t gq = llrint(g * 65536), gi = c ? llrint(g0 * 65536) : gq;
    int len = gq < gi ? out / 8 + 1 : out;
    int64_t dg = (gq - gi) / len;
    for (int i = 0; i < out; i++) {
        if (i >= len) gi = gq;
        int64_t v = tmp[i] * gi >> 16;
        pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
        gi += dg;
    }
    if (c) { c->y = y; c->dc = dc; c->on = 1; }
    return out;
}

void sdr_cont_scale(const sdr_t *p, int dj, double *gain)
{
    sdr_cont_t *c = p->cont;
    if (!c || !c->on || dj <= 0) return;
    for (int k = 0; k < c->have; k++) {
        int32_t v = c->bz[k];
        c->bz[k] = PAIR((int16_t)(v & 0xffff) >> dj, (int16_t)(v >> 16) >> dj);
    }
    if (p->mode == SDR_FM || p->mode == SDR_NFM) return;        /* (the sound is how the phase turns: the same) */
    for (int k = 0; k < c->nx; k++) c->bx[k] = (int16_t)(c->bx[k] >> dj);
    c->dc >>= dj; c->y >>= dj;
    *gain = ldexp(*gain, dj);
}

/* ------------------------------------------------------------- the rates */
double sdr_alias(double fc, double fs, int *mirror)
{
    double k = floor(fc / fs), f = fc - k * fs;
    int m = f > fs / 2;
    if (mirror) *mirror = m;
    return m ? fs - f : f;
}

/* the power between two places (bins << 28), out of the running sum */
static uint64_t between(const uint64_t *sum, int nbins, int64_t from, int64_t to)
{
    int64_t a = (from + (1 << 28) - 1) >> 28, b = (to >> 28) + 1;
    if (a < 0) a = 0;
    if (b > nbins) b = nbins;
    return b > a ? sum[b] - sum[a] : 0;
}

/* a spectrum as whole numbers and their running sum: a place is one subtraction, however many bins it has. NULL: not to be had */
static uint64_t *sum_of(const float *p, int nbins, float *unit)
{
    float big = 0;
    for (int i = 0; i < nbins; i++) if (p[i] > big) big = p[i];
    uint64_t *sum = big > 0 ? malloc((size_t)(nbins + 1) * sizeof *sum) : NULL;
    if (!sum) return NULL;
    *unit = 1.7592186e13f / big;                                     /* 2^44 */
    sum[0] = 0;
    for (int i = 0; i < nbins; i++) sum[i + 1] = sum[i] + (p[i] > 0 ? (uint64_t)(p[i] * *unit) : 0);
    return sum;
}
static struct { const float *p; uint64_t *sum; } F;                  /* sdr_gapless() asks for hundreds of rates */

double sdr_fold(const float *p, int nbins, double df, double fc, double bw, double fs)
{
    double own = 0, all = 0, fa = sdr_alias(fc, fs, NULL), end = nbins * df;
    if (fa < bw / 2 || fa > fs / 2 - bw / 2) return -99;      /* on its own mirror */
    /* thousands of places at a low rate, and no floating point unit: they are counted in bins << 28 */
    const double Q = 268435456;
    int64_t two = llrint(2 * fa / df * Q), next = llrint(fs / df * Q), half = llrint(bw / 2 / df * Q), last = llrint((end + bw) / df * Q);
    int64_t mine = llrint(fc / df * Q), near = half / 2;
    if (F.sum && F.p == p && half > (2 << 28)) {             /* (bins well under a channel) */
        uint64_t me = 0, sum = 0;
        for (int64_t k = -llrint(fa / df * Q); k < last; k += next)
            for (int side = 0; side < 2; side++) {
                int64_t f = side ? k + two : k;
                if (f < 0) continue;
                uint64_t v = between(F.sum, nbins, f - half, f + half);
                if (f - mine < near && mine - f < near) me = v; else sum += v;
            }
        return !me ? -99 : sum ? 10 * log10((double)me / (double)sum) : 99;
    }
    float part[2] = { 0, 0 };                                /* what falls onto it, by whether the place has an even number of bins */
    int num[2] = { 0, 0 };                                   /* that number (there are two: the bins between its ends are n or n + 1) */
    for (int64_t k = -llrint(fa / df * Q); k < last; k += next)
        for (int side = 0; side < 2; side++) {
            int64_t f = side ? k + two : k;
            if (f < 0) continue;
            int a = (int)((f - half + (int64_t)Q - 1) >> 28), b = (int)((f + half) >> 28);
            if (b <= a) { a = (int)(f >> 28); b = a + 1; }   /* narrower than the bins: those on both sides of it */
            float s = 0;
            for (int i = a < 0 ? 0 : a; i <= b && i < nbins; i++) s += p[i];
            if (f - mine < near && mine - f < near) { own = s; continue; }
            int c = b - a + 1;
            part[c & 1] += s; num[c & 1] = c;
        }
    /* bins wider than the channel: what is in them hits it that often */
    for (int i = 0; i < 2; i++) all += num[i] * df > bw ? part[i] * bw / (num[i] * df) : part[i];
    if (!(own > 0)) return -99;
    return all > 0 ? 10 * log10(own / all) : 99;
}

int sdr_split(int d, int *m, int *d2)
{
    int best = 1;
    *m = *d2 = 1;
    for (int a = 8; a >= 2; a--) {
        int b = d / a;
        if (b > 1024) b = 1024;
        if (b < 1 || a * b <= best || (b > 1 && a < 5)) continue;
        best = a * b; *m = a; *d2 = b;
    }
    return best;
}

static struct { int depth; double tdiv, fs; } g_rates[16];
static int g_nrates;
void sdr_rate_is(int depth, double tdiv, double fs)
{
    int i = 0;
    while (i < g_nrates && (g_rates[i].depth != depth || fabs(g_rates[i].tdiv / tdiv - 1) > 0.01)) i++;
    if (i == 16) return;
    if (i == g_nrates) g_nrates++;
    g_rates[i].depth = depth; g_rates[i].tdiv = tdiv; g_rates[i].fs = fs;
}

static double rate_of(int depth, double tdiv)
{
    for (int i = 0; i < g_nrates; i++) if (g_rates[i].depth == depth && fabs(g_rates[i].tdiv / tdiv - 1) < 0.01) return g_rates[i].fs;
    return spd_rate(depth, tdiv, 1);
}

int sdr_look(const float *p, int nbins, double df, double lo, double hi, double t, spd_rec_t *r, double *base, int *mirror)
{
    static const int DEPTH[2] = { 400000, 4000000 };
    static const double TDIV[6] = { 100e-6, 200e-6, 500e-6, 1e-3, 2e-3, 5e-3 };
    double mid = (lo + hi) / 2, best = -1e9;
    for (int i = 0; i < 2; i++) for (int k = 0; k < 6; k++) {
        double fs = rate_of(DEPTH[i], TDIV[k]), z = floor(lo / (fs / 2) + 1e-9);
        if (hi > (z + 1) * fs / 2) continue;                 /* over an edge */
        int m;
        double fa = sdr_alias(mid, fs, &m), half = (hi - lo) / 2;
        spd_want_t w = { .f_lo = fa - half, .f_hi = fa + half, .t = t, .nch = 1, .nread = 1, .depth = DEPTH[i], .tdiv = TDIV[k], .fixed = 1 };
        spd_rec_t c;
        if (w.f_lo < 0) w.f_lo = 0;
        if (spd_plan_record(&w, &c) || c.t < 0.3 * t) continue;
        /* half a second more of reading is worth 4 dB */
        double fold = sdr_fold(p, nbins, df, mid, hi - lo, fs), late = c.n * 2e-6 - 1, score = (fold > 30 ? 30 : fold) - (late > 0 ? 4 * late : 0) - 20 * (c.t < 0.8 * t ? log2(0.8 * t / c.t) : 0);
        if (score <= best) continue;
        best = score;
        *r = c; *mirror = m;
        *base = m ? mid + fa : mid - fa;
    }
    return best > -1e8 ? 0 : -1;
}

#define DIVS 120
int sdr_choose(const float *p, int nbins, double df, double fc, double bw, int mode, int how, double per, int anydiv, sdr_rec_t *r)
{
    static const int DEPTH[4] = { 40000, 400000, 4000000, 8000000 };
    static const double TDIV[9] = { 100e-6, 200e-6, 500e-6, 1e-3, 2e-3, 5e-3, 10e-3, 20e-3, 50e-3 };
    /* what is heard of it: an FM signal takes over from the weaker ones */
    double need = (mode == SDR_FM ? 14 : mode == SDR_NFM ? 12 : mode == SDR_CW ? 10 : 18) + (how == SDR_LONG ? -7 : how == SDR_CLEAN ? 10 : how == SDR_SMOOTH ? -11 : 0), best = 0;
    float fold[DIVS + 1];
    for (int q = 1; q <= DIVS; q++) fold[q] = 250e6 / q < 4 * bw ? -99 : anydiv ? (float)sdr_fold(p, nbins, df, fc, bw, 250e6 / q) : 1000;
    for (int i = 0; i < 4; i++) {
        double stock[9];
        for (int k = 0; k < 9; k++) stock[k] = rate_of(DEPTH[i], TDIV[k]);
        for (int q = -8; q <= DIVS; q++) {                   /* phoenix's own rates, then every divider */
            double fs, f, full = 1;                          /* full: how much of the memory is of this capture */
            int k = -q, div = 0;
            if (q <= 0) {
                fs = stock[k];
                div = fs <= 125.1e6 ? (int)lrint(250e6 / fs) : 0;
                f = div && div <= DIVS && fold[div] < 999 ? fold[div] : sdr_fold(p, nbins, df, fc, bw, fs);
                div = 0;
            } else {
                if (!anydiv || q < 2 || fold[q] < -90) continue;
                /* the time base nearest to it; the FPGA has other settings for 2-3, 4-7, 8-15 and from 16 on.
                 * phoenix gives the part before the trigger a time, not a number of samples: with a time
                 * base of a higher rate it is not filled when the trigger comes, so a lower one is better */
                double near = 1e9;
                k = -1;
                for (int j = 0; j < 9; j++) {
                    double d = 250e6 / stock[j];
                    #define CLASS(d) ((d) < 3.9 ? 0 : (d) < 7.9 ? 1 : (d) < 15.9 ? 2 : 3)
                    if (d < 1.9 || CLASS(d) != CLASS(q)) continue;
                    double cost = d > q - 0.1 ? log(d / q) : 10 + log(q / d);
                    if (cost < near) { near = cost; k = j; }
                }
                if (k < 0) continue;
                fs = 250e6 / q; f = fold[q]; div = q;
                if (stock[k] > fs * 1.001) full = 0.5 + 0.49 * fs / stock[k];
            }
            if (fs < 4 * bw || f < -90) continue;
            double fa = sdr_alias(fc, fs, NULL), step = 8 * floor(fa / fs * 512 + 0.5), res = fabs(fa - step * fs / 4096);   /* (steps of 8: ddc.h's table repeats after 512 and stays in the cache) */
            double out = mode == SDR_FM ? 2.5 * bw + 2 * res : 4 * bw + 4 * res;
            if (out < 20000) out = 20000;
            int m, d2, D = sdr_split((int)(fs / out), &m, &d2);
            if (D < 2) continue;
            sdr_rec_t c = { .depth = DEPTH[i], .tdiv = TDIV[k], .fs = fs, .n = DEPTH[i] - 16, .m = m, .d2 = d2, .step = (uint32_t)step, .fold = f, .out = fs / D, .div = div };
            double room = (double)(1 << 19) * D;
            if (room > 1.6 * fs) room = 1.6 * fs;
            if (room > DEPTH[i] * full - 16) room = DEPTH[i] * full - 16;
            if (c.n > room) c.n = (int)room & ~7;
            c.t = c.n / fs;
            if (c.t < 0.012) continue;
            /* the sound, against the time that goes by: the capture runs to its end, then it is read */
            double score = c.t / (DEPTH[i] / fs + c.n * per + 0.7) * c.t / (c.t + 0.15) / (1 + pow(10, (need - f) / 4));
            if (how == SDR_SMOOTH) score = c.t / (DEPTH[i] / fs + c.n * per + 0.7) / (1 + pow(10, (need - f) / 3));   /* the share of the time that is heard */
            if (score > best * 1.0001) { best = score; *r = c; }
        }
    }
    return best > 0 ? 0 : -1;
}

/* the place f (of the rate, 0 .. 0.5) in ddcw.h's table: the nearest k / (8 blocks); returns that */
static double wide_near(double f, int *blocks)
{
    double best = 1, at = 0;
    for (int b = 4; b <= DDCW_BLOCKS; b++) {
        double k = floor(f * 8 * b + 0.5) / (8 * b), e = fabs(f - k);
        if (e < best * 0.999) { best = e; at = k; *blocks = b; }
        if (best < 1e-9) break;
    }
    return at;
}

void sdr_wide_table(const sdr_rec_t *r, int32_t *tab)
{
    int len = 8 * r->wide, k = (int)lrint(r->mid / r->fs * len);
    for (int b = 0; b < r->wide; b++, tab += DDCW_ROW) {
        int32_t si = 0, sq = 0;
        for (int j = 0; j < DDCW_M; j++) {
            double a = 2 * M_PI * ((8 * b + j) * k % len) / len;
            int32_t c = (int32_t)lrint(16383 * cos(a)), s = (int32_t)lrint(-16383 * sin(a));
            tab[2 + j] = (int32_t)((uint32_t)s << 16 | (uint16_t)c);
            si += c; sq += s;
        }
        tab[0] = -128 * si; tab[1] = -128 * sq;
    }
}

int sdr_wide_plan(double fc, double bw, int mode, int div, sdr_rec_t *r)
{
    double fs = 250e6 / div, fa = sdr_alias(fc, fs, NULL);
    int blocks = 0;
    double mid = wide_near(fa / fs, &blocks) * fs, out = (mode == SDR_FM ? 1.25 : 4) * bw + 4 * fabs(fa - mid);
    if (out < 20000) out = 20000;
    int d2 = (int)(fs / 8 / out);
    if (d2 > DDCW_MAXD2) d2 = DDCW_MAXD2;
    if (fs < 32 * bw || d2 < 2) return -1;               /* (a sum of 8 samples has to be short beside the channel) */
    *r = (sdr_rec_t){ .fs = fs, .m = DDCW_M, .d2 = d2, .out = fs / 8 / d2, .div = div, .wide = blocks, .mid = mid };
    return 0;
}

/* how clean FM radio's sound is, dB, when all that falls onto its place is so far below it: calculated with music as the
 * programme, for three and for ten other stations and for noise, and the mean of the three */
static double by_line(const double (*a)[2], int n, double x)
{
    if (x <= a[0][0]) return a[0][1];
    for (int i = 1; i < n; i++) if (x < a[i][0]) return a[i - 1][1] + (a[i][1] - a[i - 1][1]) * (x - a[i - 1][0]) / (a[i][0] - a[i - 1][0]);
    return a[n - 1][1];
}
static double fm_clean(double fold)
{
    static const double A[][2] = { { -10, 0 }, { 1, 5 }, { 2, 8 }, { 3, 12 }, { 4, 15 }, { 5, 20 }, { 6, 25 }, { 7, 30 }, { 8, 34.5 }, { 10, 40 }, { 14, 44 }, { 17, 47 } };
    return by_line(A, 12, fold);
}

/* Below 10 dB FM ticks: for a moment the others are stronger together, and the phase slips by a turn. So many a second:
 * 2 at 9 dB, 20 at 8, 60 at 7, 150 at 6, 280 at 5. An ear forgives a tick much less than its power says; what they cost
 * here, 10 log10(1 + ticks / 10), agrees with a real scope: the same station at 5 dB in a whole stream had 13 to 16 dB
 * more above 4 kHz than at 9 dB with half of it left out, and at 8 dB with 40 % received it ticked, at 14 with 35 not */
static double fm_ticks(double fold)
{
    static const double A[][2] = { { 3, 15 }, { 4, 15 }, { 5, 14.5 }, { 6, 12 }, { 7, 8.5 }, { 8, 4.8 }, { 9, 1 }, { 10, 0 } };
    return by_line(A, 8, fold);
}

/* and with what the parts left out cost (sound with a spectrum learnt from itself in them, tried on a PC: 24 dB with
 * 78 % received, 18 with 58, 11 with 39, 7 with 31). 3 dB less than that, since what is wrong there is like the sound itself */
double sdr_clean(double fold, double share)
{
    double c = fm_clean(fold);
    if (share < 1) c = -10 * log10(pow(10, -c / 10) + pow(10, -(35 * share - 0.3) / 10));
    return c - fm_ticks(fold);
}

/* a stream with parts left out: runs of 13.6 KB, a sound sample every eight pairs. A longer run leaves longer parts out,
 * which are harder to fill in; a shorter one loses more at its ends */
#define RUN_BYTES 13600
#define RUNS_SHARE 0.29                                  /* less than that received is not worth it: up to 27.8 MSa/s */
int sdr_runs_plan(double fc, double bw, int mode, int div, sdr_rec_t *r)
{
    if (mode != SDR_FM || sdr_wide_plan(fc, bw, mode, div, r)) return -1;
    r->unit = SDR_RUNS_HOP * DDCW_M * r->d2;
    r->run = RUN_BYTES / r->unit * r->unit;
    int pairs = r->run / (DDCW_M * r->d2), each = (pairs - 8 - 2 - (int)lrint(r->out / 19000)) / SDR_RUNS_HOP + 1;       /* (fm_runs()) */
    r->share = each * r->unit / r->fs / (r->run / 12.2e6 + 230e-6);       /* (between two runs, measured: the reader wakes up, the ring's end in a run) */
    if (each < 4 || r->share <= 0) return -1;
    if (r->share > 1) r->share = 1;
    return 0;
}

/* Short holes: the read of a run costs the wire 2 us more than its bytes, 24 of which come before the samples, and the
 * interrupt between two takes 2 (measured). Of the time that is left 6 % stay for the rest: phoenix wants the port as
 * well. The period: a part of the ring, so that no run goes over its end, near to 92 us. Longer ones have longer holes,
 * shorter ones lose more at the runs' ends, and there are more interrupts */
#ifndef HOLES_WIRE
#define HOLES_WIRE 0.88     /* the share of the time that the port is to be busy: other interrupts want theirs */
#endif
int sdr_holes_plan(double fc, double bw, int mode, int div, int dense, sdr_rec_t *r)
{
    static const int PERIOD[] = { 640, 1024, 1280, 2048, 2560, 4096 };
    double fs = 250e6 / div, fa = sdr_alias(fc, fs, NULL), best = 1e9, T = dense ? 48e-6 : 92e-6;
    int blocks = 0;
    if (mode != SDR_FM || div < 8 || div > 31 || fs < 32 * bw || fs > 32e6) return -1;
    *r = (sdr_rec_t){ .fs = fs, .m = DDCW_M, .d2 = 1, .div = div, .mid = wide_near(fa / fs, &blocks) * fs };
    r->wide = blocks;
    for (unsigned i = 0; i < sizeof PERIOD / sizeof PERIOD[0]; i++) {
        double e = fabs(log(PERIOD[i] / fs / T));
        if (e < best) { best = e; r->period = PERIOD[i]; }
    }
    int bytes = (int)((HOLES_WIRE * r->period / fs * 1e6 - 3.8) / 0.08) & ~15, least = r->period / 16 * 13;
    r->run = (bytes - 24) & ~7;
    if (r->run > least) r->run = least & ~7;             /* (slow enough to be read whole: three quarters say as much, for less work) */
    if (r->run > 8 * DDCH_MAXN) r->run = 8 * DDCH_MAXN;
    /* the filter: 9 us, less for a short run, a window without sharp ends; a point every 3.8 us or less */
    T = r->period / fs;
    r->half = (int)lrint((T > 72e-6 ? 9e-6 : T / 8) * fs / 8 / 4) * 2;
    if (r->half > DDCH_HALF) r->half = DDCH_HALF;
    if (r->half < 2) r->half = 2;
    r->hop = (int)lrint((T > 76.8e-6 ? 3.84e-6 : T / 20) * fs / 8);
    if (r->hop < 2) r->hop = 2;
    double w[DDCH_HALF], sum = 0;
    for (int i = 0; i < r->half; i++) { double u = 2.0 * i / (2 * r->half - 1) - 1; w[i] = bessel0(2.2 * sqrt(1 - u * u)); sum += 2 * w[i]; }
    for (int i = 0; i < r->half; i++) r->taps[i] = (int16_t)lrint(w[i] / sum * 32768);
    while ((r->points = (r->run / 8 - 2 * r->half) / r->hop + 1) > FMH_MAXM) r->hop++;
    if (r->points < 5) return -1;
    r->run = 8 * (2 * r->half + (r->points - 1) * r->hop);
    r->out = fs / 8 / r->hop;
    r->share = (double)r->run / r->period;
    return 0;
}

/* a third of the noise less heard in a run of half the time, and the whole turns are less sure: 1.5 dB at 45 %. What is
 * lost in the holes themselves of a programme as loud as they are: about 35 dB with 45 % received (a real record) */
double sdr_clean_holes(double fold, double share)
{
    double f = fold - 2.7 * (1 - share), c = -10 * log10(pow(10, -fm_clean(f) / 10) + pow(10, -(26 + 20 * share) / 10));
    return c - fm_ticks(f);
}

static int gapless_pick(const float *p, int nbins, double df, double fc, double bw, int mode, double fsmax, double fswide, double fsrun, int holes, uint64_t skip, sdr_rec_t *r)
{
    if (mode != SDR_FM) holes = 0;
    if (holes) fswide = fsrun = 0;
    /* what is enough: FM's sound gets no better from there on */
    double best = -1e9, most = mode == SDR_FM ? 25 : 40;
    /* the fast ones first */
    for (int q = fswide > fsmax ? (int)ceil(250e6 / fswide - 1e-9) : 20; fswide > fsmax && q >= 20; q++) {
        double fs = 250e6 / q, f;
        if (fs < fsmax * 1.001) break;
        if (q < 64 && skip >> q & 1) continue;
        if ((f = sdr_fold(p, nbins, df, fc, bw, fs)) < -90) continue;
        /* a fast stream takes more of the processor: it has to be worth it */
        double score = (f > most ? most : f) - 3 - 0.6 * log2(fs / 1e6);
        sdr_rec_t c;
        if (score <= best || sdr_wide_plan(fc, bw, mode, q, &c)) continue;
        best = score;
        c.fold = f; c.share = 1; c.clean = sdr_clean(f, 1);
        *r = c;
    }
    int lo = (int)ceil(250e6 / fsmax - 1e-9);
    if (lo < 20) lo = 20;
    /* hundreds of rates: in a band full of stations all of them are hopeless, and one in 16 tells that */
    double some = holes ? -99 : 99;
    for (int q = lo; holes && q <= 25000 && q <= 4 * lo; q += q / 16) { double f = 250e6 / q < 4 * bw ? -99 : sdr_fold(p, nbins, df, fc, bw, 250e6 / q); if (f > some) some = f; }
    for (int q = lo; some > 3 && q <= 25000 && q <= 4 * lo; q += q / 128 > 1 ? q / 128 : 1) {       /* (slower still: more falls onto it) */
        double fs = 250e6 / q, f;
        if (fs < 4 * bw) break;
        if ((f = sdr_fold(p, nbins, df, fc, bw, fs)) < -90) continue;
        double fa = sdr_alias(fc, fs, NULL), step = 8 * floor(fa / fs * 512 + 0.5), res = fabs(fa - step * fs / 4096);
        double out = mode == SDR_FM ? 1.25 * bw + 2 * res : 4 * bw + 4 * res;     /* (FM: fm_lite() takes every pair) */
        if (out < 20000) out = 20000;
        int m, d2, D = sdr_split((int)(fs / out), &m, &d2);
        if (D < 2) continue;
        /* the least that falls onto it, as far as that is heard; then the lower rate: less for the processor */
        double score = (f > most ? most : f) - 0.3 * log2(fs / 1e5);
        if (score <= best) continue;
        best = score;
        sdr_rec_t c = { .fs = fs, .m = m, .d2 = d2, .step = (uint32_t)step, .fold = f, .out = fs / D, .div = q, .mid = step * fs / 4096, .share = 1, .clean = sdr_clean(f, 1) };
        *r = c;
    }
    if (holes) {                                             /* (compared as below) */
        double sure = best > -1e8 ? sdr_clean(r->fold - 1.5, 1) : -99;
        for (int q = 8; q < 32; q++) {
            double f;
            sdr_rec_t c;
            if (skip >> q & 1 || (f = sdr_fold(p, nbins, df, fc, bw, 250e6 / q)) < -90 || sdr_holes_plan(fc, bw, mode, q, holes == 2, &c)) continue;
            c.fold = f;
            c.clean = sdr_clean_holes(f, c.share);
            double s = sdr_clean_holes(f - 1.5, c.share);
            if (s <= sure) continue;
            best = 0; sure = s; *r = c;
        }
        return best > -1e8 ? 0 : -1;
    }
    /* faster than the wire: when that is cleaner. Compared by what is left when the spectrum promises 1.5 dB too much:
     * from 5 to 3 dB FM falls off a cliff */
    double sure = best > -1e8 ? sdr_clean(r->fold - 1.5, 1) : -99;
    if (mode == SDR_FM && fsrun > 0 && sure < 26)
        for (int q = (int)ceil(250e6 / fsrun - 1e-9); q < 20 && q >= 5; q++) {
            double f;
            sdr_rec_t c;
            if (skip >> q & 1 || (f = sdr_fold(p, nbins, df, fc, bw, 250e6 / q)) < -90 || sdr_runs_plan(fc, bw, mode, q, &c) || c.share < RUNS_SHARE) continue;
            c.fold = f;
            c.clean = sdr_clean(f, c.share);
            double s = sdr_clean(f - 1.5, c.share);
            if (s <= sure) continue;
            best = 0; sure = s; *r = c;
        }
    return best > -1e8 ? 0 : -1;
}

int sdr_gapless(const float *p, int nbins, double df, double fc, double bw, int mode, double fsmax, double fswide, double fsrun, int holes, uint64_t skip, sdr_rec_t *r)
{
    float unit;
    F.p = p;
    F.sum = bw > 4 * df ? sum_of(p, nbins, &unit) : NULL;
    int rc = gapless_pick(p, nbins, df, fc, bw, mode, fsmax, fswide, fsrun, holes, skip, r);
    free(F.sum);
    F.sum = NULL;
    return rc;
}

static int by_value(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

int sdr_stations(const float *p, int nbins, double f0, double df, double lo, double hi, double base, double step, double bw,
                 double mid, double min_db, sdr_st_t *st, int max)
{
    int k0 = (int)ceil((lo - base) / step - 1e-6), k1 = (int)floor((hi - base) / step + 1e-6), n = k1 - k0 + 1, got = 0;
    if (n < 1 || n > 20000) return 0;
    float *c = malloc((size_t)n * 2 * sizeof *c), *q = c + n;
    if (!c) return 0;
    for (int k = 0; k < n; k++) {
        double f = base + (k0 + k) * step + mid - f0, s = 0;
        int a = (int)ceil((f - bw / 2) / df), b = (int)floor((f + bw / 2) / df);
        if (b < a) a = b = (int)lrint(f / df);
        for (int i = a < 0 ? 0 : a; i <= b && i < nbins; i++) s += p[i];
        c[k] = q[k] = (float)s;
    }
    qsort(q, (size_t)n, sizeof *q, by_value);
    double quiet = q[n / 5] > 0 ? q[n / 5] : 1e-30, few = bw / df;
    min_db += 10 * log10(1 + 4 / sqrt(few > 1 ? few : 1));       /* a channel of few bins is uneven by chance */
    int near = (int)ceil(0.75 * bw / step);
    if (near < 1) near = 1;
    if (near < 2.5 * df / step) near = (int)(2.5 * df / step + 1);     /* (a carrier's skirts in the window's) */
    for (int k = 0; k < n && got < max; k++) {
        double db = 10 * log10(c[k] / quiet + 1e-30);
        if (db < min_db) continue;
        int top = 1;
        for (int j = k - near; j <= k + near && top; j++) if (j >= 0 && j < n && j != k && (c[j] > c[k] || (c[j] == c[k] && j < k))) top = 0;
        if (!top) continue;
        int e = k;
        while (e + 1 < n && e < k + near && c[e + 1] > 0.98f * c[k]) e++;
        st[got++] = (sdr_st_t){ base + (k0 + (k + e) / 2) * step, c[k], db, 0 };
    }
    free(c);
    return got;
}

int sdr_band(const float *p, int nbins, double df, double lo, double hi, double base, double step, double bw, double min_q, sdr_st_t *st, int max)
{
    const double Q = 268435456;
    int k0 = (int)ceil((lo - base) / step - 1e-6), k1 = (int)floor((hi - base) / step + 1e-6), n = k1 - k0 + 1, got = 0;
    if (n < 5 || n > 20000 || nbins < 16 || max < 1) return 0;
    float unit = 1;
    uint64_t *sum = sum_of(p, nbins, &unit), *c = malloc((size_t)n * sizeof *c);
    if (!sum || !c) { free(sum); free(c); return 0; }
    int64_t narrow = llrint(0.225 * bw / df * Q), half = llrint(bw / 2 / df * Q), end = (int64_t)nbins << 28;
    uint64_t low[4] = { UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX };
    for (int k = 0; k < n; k++) {
        int64_t at = llrint((base + (k0 + k) * step) / df * Q);
        c[k] = between(sum, nbins, at - narrow, at + narrow);
        for (int i = 0; i < 4; i++) if (c[k] < low[i]) { for (int j = 3; j > i; j--) low[j] = low[j - 1]; low[i] = c[k]; break; }
    }
    uint64_t quiet = (low[0] / 4 + low[1] / 4 + low[2] / 4 + low[3] / 4) + 1;
    for (int k = 0; k < n && got < max; k++) {
        if (c[k] < 2 * quiet || (k && c[k] < c[k - 1]) || (k + 1 < n && c[k] <= c[k + 1])) continue;
        double f = base + (k0 + k) * step;
        int64_t at = llrint(f / df * Q);
        uint64_t own = between(sum, nbins, at - half, at + half);
        double best = 0;
        for (int q = 8; q < 32; q++) {
            double fs = 250e6 / q, fa = sdr_alias(f, fs, NULL);
            if (fa < bw / 2 || fa > fs / 2 - bw / 2) continue;
            int64_t two = llrint(2 * fa / df * Q), next = llrint(fs / df * Q);
            uint64_t all = 0;
            for (int64_t x = -llrint(fa / df * Q); x < end + half; x += next) {
                all += between(sum, nbins, x - half, x + half);
                all += between(sum, nbins, x + two - half, x + two + half);
            }
            all = all > own ? all - own : 1;                         /* (its own place is among them) */
            double r = (double)own / (double)all;
            if (r > best) best = r;
        }
        double d = best > 0 ? 10 * log10(best) : -99;
        if (d < min_q) continue;
        st[got++] = (sdr_st_t){ f, (double)own / unit, 10 * log10((double)c[k] / (double)quiet), d };
    }
    free(sum); free(c);
    return got;
}
