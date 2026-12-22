/* fmh.c - FM radio out of short runs (fmh.h; docs/SDR.md, "Short holes") */
#include "fmh.h"
#include "sdr.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define PILOT 19000.0
#define Q20   1048576.0
#define TOP   12000.0                       /* the sound's end, Hz */

static int16_t g_sin[1024 + 256];           /* Q15; cos 256 further */

/* a x = y for a positive definite a of n x n (rows after each other, destroyed) and k right sides (n values each), in place */
static void solve(double *a, int n, double *y, int k)
{
    for (int i = 0; i < n; i++) {
        for (int j = 0; j <= i; j++) {
            double s = a[i * n + j];
            for (int m = 0; m < j; m++) s -= a[i * n + m] * a[j * n + m];
            a[i * n + j] = i == j ? sqrt(s > 1e-300 ? s : 1e-300) : s / a[j * n + j];
        }
    }
    for (; k; k--, y += n) {
        for (int i = 0; i < n; i++) { for (int m = 0; m < i; m++) y[i] -= a[i * n + m] * y[m]; y[i] /= a[i * n + i]; }
        for (int i = n - 1; i >= 0; i--) { for (int m = i + 1; m < n; m++) y[i] -= a[m * n + i] * y[m]; y[i] /= a[i * n + i]; }
    }
}

static int32_t q(double v, int bits) { return (int32_t)lrint(ldexp(v, bits)); }

/* a parabola through the points, its curve held back a little; what is left of each of them behind it: pr */
static void shape(fmh_shape_t *h, int whole, int skip, double dt, double T)
{
    double x[FMH_MAXM][3], g[9] = { 0 }, w[FMH_MAXM][3], c[2][2][FMH_MAXM], pr[2][2][FMH_MAXM];
    const int m = whole - 2 * skip;
    h->skip = skip; h->m = m; h->mid = whole / 2 - skip;
    for (int i = 0; i < m; i++) {
        double t = i - (m - 1) / 2.0;
        x[i][0] = 1; x[i][1] = t; x[i][2] = t * t / 2;
        for (int j = 0; j < 2; j++) { double p = 2 * M_PI * PILOT * (j + 1) * t * dt; c[j][0][i] = cos(p); c[j][1][i] = sin(p); }
        for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) g[3 * a + b] += x[i][a] * x[i][b];
    }
    g[8] += 0.02 * pow(5.12e-6 / dt, 4);
    for (int i = 0; i < m; i++) { double a[9]; memcpy(a, g, sizeof a); memcpy(w[i], x[i], sizeof w[i]); solve(a, 3, w[i], 1); }
    #define DOT(u, v) ({ double s_ = 0; for (int i_ = 0; i_ < m; i_++) s_ += (u) * (v); s_; })
    for (int j = 0; j < 2; j++) for (int k = 0; k < 2; k++) {
        double f[3];
        for (int a = 0; a < 3; a++) f[a] = DOT(w[i_][a], c[j][k][i_]);
        for (int i = 0; i < m; i++) pr[j][k][i] = c[j][k][i] - f[0] * x[i][0] - f[1] * x[i][1] - f[2] * x[i][2];
    }
    for (int i = 0; i < m; i++) {
        h->wa[i] = q(w[i][0], 24); h->wb[i] = q(w[i][1] * T / dt, 24);
        h->w1c[i] = q(pr[0][0][i], 24); h->w1s[i] = q(pr[0][1][i], 24);
        h->w2c[i] = q(pr[1][0][i], 24); h->w2s[i] = q(pr[1][1][i], 24);
    }
    h->gc = DOT(pr[0][0][i_], c[0][0][i_]); h->gs = DOT(pr[0][1][i_], c[0][1][i_]);
    h->ka = DOT(w[i_][0], c[0][0][i_]); h->kb = DOT(w[i_][1], c[0][1][i_]) * T / dt;
    h->k2c = DOT(pr[1][0][i_], c[0][0][i_]); h->k2s = DOT(pr[1][1][i_], c[0][1][i_]);
    h->qa = q(DOT(w[i_][0], c[1][0][i_]), 15); h->qb = q(DOT(w[i_][1], c[1][1][i_]) * T / dt, 15);
    double qc = DOT(pr[1][0][i_], c[1][0][i_]), qs = DOT(pr[1][1][i_], c[1][1][i_]);
    for (int i = 0; i < 64; i++) { double a = 2 * M_PI * (i + 0.5) / 64, s = sin(a), k = cos(a); h->inv[i] = q(1 / (k * k * qc + s * s * qs + 0.3), 14); }
}

int fmh_plan(fmh_t *h, int points, double dt, double T, double off, int mirror)
{
    if (points < 5 || points > FMH_MAXM || !(dt > 0) || !(T > points * dt)) return -1;
    memset(h, 0, sizeof *h);
    if (!g_sin[256]) for (int i = 0; i < 1024 + 256; i++) g_sin[i] = (int16_t)lrint(32767 * sin(2 * M_PI * i / 1024));
    h->m = points; h->dt = dt; h->Tr = T; h->mirror = mirror;
    if (mirror) off = -off;
    h->od = (int32_t)lrint(off * dt * 65536); h->oT = q(off * T, 20);
    h->th = 0; h->dth = (uint32_t)(int64_t)llrint((PILOT * T - floor(PILOT * T)) * 4294967296.0);
    shape(&h->s[0], points, 0, dt, T);
    shape(&h->s[1], points, fmh_cut(points), dt, T);
    /* the sound's covariances: most of a programme is under 500 Hz, a little goes up to TOP */
    enum { N = 240, LAGS = 8 * 4 + 1 };
    h->out = fmh_out(T); h->grid = h->out == 2 ? 4 : 3;
    double all = 0;
    static double sum[3][LAGS];
    memset(sum, 0, sizeof sum);
    for (int i = 0; i < N; i++) {
        double f = 20 + (TOP - 20) * (i + 0.5) / N, s = 1 / (1 + f / 500 * (f / 500)) + 2e-3, o = 2 * M_PI * f;
        double c1 = cos(o * T / h->grid), s1 = sin(o * T / h->grid), a = 1, b = 0;
        all += s;
        for (int k = 0; k <= 8 * h->grid; k++) {
            sum[0][k] += s * a; sum[1][k] += s * b / o; sum[2][k] += s * a / (o * o);
            double t = a * c1 - b * s1; b = b * c1 + a * s1; a = t;
        }
    }
    for (int j = 0; j < 3; j++) for (int k = 0; k < LAGS; k++) h->lag[j][k] = (float)(sum[j][k] / all);
    return 0;
}

/* at so many steps of T / h->grid: frequency with frequency, phase with frequency, phase with phase */
static double ff(const fmh_t *h, int k) { return h->lag[0][abs(k)]; }
static double pf(const fmh_t *h, int k) { return k < 0 ? -h->lag[1][-k] : h->lag[1][k]; }
static double pp(const fmh_t *h, int k) { return h->lag[2][abs(k)]; }

/* the best weights when the noise of a is na (turns) and that of b nb (Hz) for a sound of 1 Hz */
static void weights(fmh_t *h, double na, double nb)
{
    enum { S = 2 * FMH_W + 1 };
    const int G = h->grid, O = h->out;
    static double c[(2 * S) * (2 * S)], y[FMH_OUT][2 * S];
    double big = 1e3 * pp(h, 0);
    for (int i = 0; i < S; i++) for (int j = 0; j < S; j++) {
        int d = G * (i - j);
        c[i * 2 * S + j] = pp(h, d) + big + (i == j ? na * na : 0);
        c[(S + i) * 2 * S + S + j] = ff(h, d) + (i == j ? nb * nb : 0);
        c[i * 2 * S + S + j] = c[(S + j) * 2 * S + i] = pf(h, d);
    }
    for (int o = 0; o < O; o++) for (int i = 0; i < S; i++) {
        int k = G * (i - FMH_W), at = (2 * o - O + 1) * G / (2 * O);
        y[o][i] = pf(h, k - at); y[o][S + i] = ff(h, k - at);
    }
    solve(c, 2 * S, y[0], O);
    for (int o = 0; o < O; o++) for (int i = 0; i < S; i++) { h->ws[o][i] = q(y[o][i] * h->Tr, 14); h->ws[o][S + i] = q(y[o][S + i], 14); }
    /* the phase at the next run out of a at -3 .. 0 and b at -3 .. 3 */
    for (int i = 0; i < 11; i++) for (int j = 0; j < 11; j++) {
        int ti = G * (i < 4 ? i - 3 : i - 7), tj = G * (j < 4 ? j - 3 : j - 7);
        c[i * 11 + j] = (i < 4 ? j < 4 ? pp(h, ti - tj) + big : pf(h, ti - tj) : j < 4 ? pf(h, tj - ti) : ff(h, ti - tj)) + (i != j ? 0 : i < 4 ? na * na : nb * nb);
    }
    for (int i = 0; i < 4; i++) y[0][i] = pp(h, G - G * (i - 3)) + big;
    for (int i = 0; i < 7; i++) y[0][4 + i] = pf(h, G - G * (i - 3));
    solve(c, 11, y[0], 1);
    for (int i = 0; i < 4; i++) h->wp[i] = q(y[0][i], 14);
    for (int i = 0; i < 7; i++) h->wp[4 + i] = q(y[0][4 + i] / h->Tr, 14);
    h->na = na; h->nb = nb;
}

static uint32_t root(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    for (; b; b >>= 2) if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
    return r;
}

/* sums over a block of runs, for the report */
typedef struct { int64_t e1, e2, p2, b1, b2; uint32_t ne, nb, doubt, holes, missing, cut; int32_t lo, hi; double pil; int npil; } sums_t;

/* n runs behind the FMH_KEEP that are known */
static void block(fmh_t *h, const int16_t *all, int n, sums_t *t)
{
    static int32_t v[FMH_GO][4];                         /* the pilot's two, and those of left less right */
    const int full = h->m;
    uint32_t *a = h->a + FMH_KEEP;
    int32_t *b = h->b + FMH_KEEP, *d = h->d + FMH_KEEP;
    uint8_t *ok = h->ok + FMH_KEEP;
    int64_t xc = 0, xs = 0, cc[2] = { 0 }, cs[2] = { 0 }, sb = 0, sb2 = 0, e1 = 0, e2 = 0;
    uint32_t th = h->th, num[2] = { 0 }, ne = 0;
    for (int k = 0; k < n; k++, all += 2 * full, th += h->dth) {
        const int16_t *iq = all;
        int32_t p[FMH_MAXM], last = 0;
        uint32_t any = 0, end = 0;
        for (int i = 0; i < 2 * full; i++) any |= (uint16_t)iq[i];
        for (int i = 0; i < 2 * h->s[1].skip; i++) end |= (uint16_t)iq[i];
        const int cut = !end && h->s[1].skip, m = h->s[cut].m, mid = h->s[cut].mid;
        iq += 2 * h->s[cut].skip;
        const fmh_shape_t *f_ = &h->s[cut];
        ok[k] = any ? 1 + cut : 0;                       /* (which shape, and one) */
        if (!any) { a[k] = 0; b[k] = d[k] = 0; memset(v[k], 0, sizeof v[k]); t->missing++; continue; }
        p[0] = 0;
        int32_t first = 0;
        for (int i = 0; i < m; i++) {
            int32_t g = sdr_phase(h->mirror ? -iq[2 * i + 1] : iq[2 * i + 1], iq[2 * i]);
            if (!i) first = g; else p[i] = p[i - 1] + (int16_t)(g - last - h->od);
            last = g;
        }
        int32_t o = p[mid];                              /* (small numbers: what follows has the middle at 0) */
        int64_t s[6] = { 0 };
        for (int i = 0; i < m; i++) {
            int32_t f = p[i] - o;
            s[0] += (int64_t)f * f_->wa[i]; s[1] += (int64_t)f * f_->wb[i];
            s[2] += (int64_t)f * f_->w1c[i]; s[3] += (int64_t)f * f_->w1s[i];
            s[4] += (int64_t)f * f_->w2c[i]; s[5] += (int64_t)f * f_->w2s[i];
        }
        a[k] = ((uint32_t)(first + o + mid * h->od) << 4) + (uint32_t)(int32_t)(s[0] >> 20);     /* (a's low 20 bits: the place in the turn) */
        b[k] = (int32_t)(s[1] >> 20);
        for (int i = 0; i < 4; i++) v[k][i] = (int32_t)(s[2 + i] >> 20);
        int32_t c = g_sin[(th >> 22) + 256], w = g_sin[th >> 22], x = v[k][0], y = v[k][1];
        xc += (int64_t)x * c - (int64_t)y * w; xs += (int64_t)x * w + (int64_t)y * c;
        cc[cut] += c * c; cs[cut] += c * w;
        sb += b[k]; sb2 += (int64_t)b[k] * b[k];
        num[cut]++; t->cut += (uint32_t)cut;
        if (k & 3) continue;
        for (int i = 0; i < m; i += 2) {
            uint32_t e = (uint32_t)(iq[2 * i] * iq[2 * i]) + (uint32_t)(iq[2 * i + 1] * iq[2 * i + 1]), l = root(e);
            e1 += l; e2 += e; ne++;
        }
    }
    uint32_t good = num[0] + num[1];
    if (good < 32) { memset(ok, 0, (size_t)n); memset(b, 0, (size_t)n * sizeof b[0]); h->th = th; return; }               /* (nothing to learn from it) */
    /* the pilot: where it is, and how strong */
    double u = 1.0 / (32767.0 * 32767.0), A = 0, B = 0, D = 0;
    for (int i = 0; i < 2; i++) {
        double C = cc[i] * u, S = num[i] - C, X = cs[i] * u, gc = h->s[i].gc, gs = h->s[i].gs;
        A += gc * C + gs * S; B += (gc - gs) * X; D += gc * S + gs * C;
    }
    double det = A * D - B * B, rc = xc / 32767.0, rs = xs / 32767.0;
    double pc = det > 0 ? (rc * D - rs * B) / det : 0, ps = det > 0 ? (rs * A - rc * B) / det : 0;
    double was = atan2(h->ps, h->pc);
    if (h->on) { pc = 0.7 * h->pc + 0.3 * pc; ps = 0.7 * h->ps + 0.3 * ps; }
    h->pc = pc; h->ps = ps; h->amp = sqrt(pc * pc + ps * ps) / Q20 * 2 * M_PI * PILOT;         /* Hz */
    t->pil += h->amp; t->npil++;
    int stereo = h->amp > 2500;
    double psi = atan2(ps, pc);
    uint32_t turn = (uint32_t)(int64_t)llrint(psi / (2 * M_PI) * 4294967296.0);
    /* the sound's middle, strength and noise */
    double mean = (double)sb / good, var = (double)sb2 / good - mean * mean, e = (double)e1 / ne, ev = (double)e2 / ne - e * e;
    if (!h->on) h->fo = (int32_t)lrint(mean); else h->fo += (int32_t)lrint((mean - h->fo) / 16);
    double loud = sqrt(var > 0 ? var : 0) / Q20 / h->Tr, sn = ev > 0 ? e * e / (2 * ev) : 1e4;
    if (sn < 1) sn = 1;
    if (sn > 1e4) sn = 1e4;
    if (loud < 300) loud = 300;
    h->loud = h->on ? h->loud + (loud - h->loud) / 8 : loud; h->sn = h->on ? h->sn + (sn - h->sn) / 8 : sn;
    double f1 = 1.5 * sqrt(h->dt < 5.12e-6 ? 5.12e-6 / h->dt : 1) / sqrt(2 * h->sn) / (2 * M_PI), m = full, na = f1 / sqrt(m) / h->loud, nb = f1 / (h->dt * sqrt(m * (m * m - 1) / 12.0)) / h->loud;
    if (!h->na || na > 1.4 * h->na || na < h->na / 1.4) weights(h, na, nb);
    t->e1 += e1; t->e2 += e2; t->ne += ne; t->b1 += sb; t->b2 += sb2; t->nb += good;
    /* the pilot and left less right out of a and b */
    int32_t kk[2][4], ic = (int32_t)lrint(pc), is = (int32_t)lrint(ps);
    for (int i = 0; i < 2; i++) { const fmh_shape_t *f = &h->s[i]; kk[i][0] = q(f->ka, 14); kk[i][1] = q(f->kb, 14); kk[i][2] = q(f->k2c, 14); kk[i][3] = q(f->k2s, 14); }
    int32_t step = h->oT + h->fo;
    uint32_t acc = h->acc;
    th = h->th;
    for (int k = 0; k < n; k++, th += h->dth, acc += (uint32_t)step) {
        if (!ok[k]) continue;
        const fmh_shape_t *f = &h->s[ok[k] - 1];
        const int32_t ka = kk[ok[k] - 1][0], kb = kk[ok[k] - 1][1], kc = kk[ok[k] - 1][2], ks = kk[ok[k] - 1][3];
        int32_t c = g_sin[(th >> 22) + 256], w = g_sin[th >> 22];
        int32_t ev_ = (int32_t)(((int64_t)ic * c + (int64_t)is * w) >> 15), od = (int32_t)(((int64_t)is * c - (int64_t)ic * w) >> 15);
        a[k] -= (uint32_t)(int32_t)((int64_t)ka * ev_ >> 14) + acc;
        b[k] -= (int32_t)((int64_t)kb * od >> 14) + h->fo;
        if (!stereo) { d[k] = 0; continue; }
        uint32_t t2 = 2 * (th - turn);
        c = g_sin[(t2 >> 22) + 256]; w = g_sin[t2 >> 22];
        int32_t x = v[k][2] - (int32_t)((int64_t)kc * ev_ >> 14), y = v[k][3] - (int32_t)((int64_t)ks * od >> 14);
        int64_t s = ((int64_t)x * c - (int64_t)y * w) >> 15;
        int32_t l = (int32_t)(s * f->inv[t2 >> 26] >> 14);
        d[k] = l;
        a[k] -= (uint32_t)(int32_t)(((int64_t)l * c >> 15) * f->qa >> 15);
        b[k] += (int32_t)(((int64_t)l * w >> 15) * f->qb >> 15);
    }
    h->acc = acc; h->th = th;
    if (stereo && h->on && was != 0) {                   /* the scope's clock is not the station's */
        double by = psi - was;
        by -= 2 * M_PI * floor(by / (2 * M_PI) + 0.5);
        h->dth -= (uint32_t)(int32_t)lrint(0.3 * by / n / (2 * M_PI) * 4294967296.0);
    }
}

/* the whole turns: u of the runs from .. to - 1, each from those before it; b is known three further */
static void turns(fmh_t *h, int from, int to, sums_t *t)
{
    const int32_t *w = h->wp;
    for (int k = from; k < to; k++) {
        const int32_t *b = h->b + k - 1;
        uint32_t u = h->u[k - 1];
        int32_t go;
        if (h->ok[k - 4] && h->ok[k - 3] && h->ok[k - 2] && h->ok[k - 1] && h->ok[k]) {
            int64_t s = 8192;
            for (int i = 0; i < 3; i++) s += (int64_t)(int32_t)(h->u[k - 4 + i] - u) * w[i];
            for (int i = 0; i < 7; i++) s += (int64_t)b[i - 3] * w[4 + i];
            go = (int32_t)(s >> 14);
        } else go = (b[0] + b[1]) / 2;
        u += (uint32_t)go;
        if (h->ok[k]) {
            int32_t e = (int32_t)((h->a[k] - u) << 12) >> 12;        /* to the nearest place that a allows */
            u += (uint32_t)e;
            t->holes++; t->doubt += e > 349525 || e < -349525;
        }
        h->u[k] = u;
    }
}

int fmh_run(fmh_t *h, const int16_t *iq, int n, int32_t *sound, int max, fmh_res_t *r)
{
    sums_t t = { 0 };
    int out = 0;
    memset(r, 0, sizeof *r);
    while (n > 0) {
        int go = n < FMH_GO ? n : n < 2 * FMH_GO ? n / 2 : FMH_GO, end = FMH_KEEP + go;
        block(h, iq, go, &t);
        iq += 2 * h->m * go; n -= go;
        /* known up to `end`: b; up to end - 2: u; a sound sample needs FMH_W on both sides of its run */
        int from = FMH_KEEP - 2;
        if (!h->on) { from = FMH_KEEP + 1; h->u[FMH_KEEP] = h->a[FMH_KEEP]; }
        turns(h, from, end - 2, &t);
        for (int k = h->on ? FMH_KEEP - 2 - FMH_W : FMH_KEEP + FMH_W; k < end - 2 - FMH_W && out + h->out <= max; k++) {
            const uint32_t *u = h->u + k - FMH_W;
            const int32_t *b = h->b + k - FMH_W, *w = h->ws[0];
            uint32_t u0 = h->u[k];
            for (int o = 0; o < h->out; o++) {
                int64_t s = 8192;
                for (int i = 0; i < 2 * FMH_W + 1; i++) s += (int64_t)(int32_t)(u[i] - u0) * *w++;
                for (int i = 0; i < 2 * FMH_W + 1; i++) s += (int64_t)b[i] * *w++;
                sound[out++] = (int32_t)(s >> 14) + h->fo;
            }
        }
        h->on = 1;
        memmove(h->a, h->a + go, FMH_KEEP * sizeof h->a[0]); memmove(h->u, h->u + go, FMH_KEEP * sizeof h->u[0]);
        memmove(h->b, h->b + go, FMH_KEEP * sizeof h->b[0]); memmove(h->d, h->d + go, FMH_KEEP * sizeof h->d[0]);
        memmove(h->ok, h->ok + go, FMH_KEEP);
    }
    r->missing = (int)t.missing; r->cut = (int)t.cut;
    if (!t.ne || !t.nb) return out;
    double e = (double)t.e1 / t.ne, v = (double)t.e2 / t.ne - e * e, mean = (double)t.b1 / t.nb, vb = (double)t.b2 / t.nb - mean * mean;
    r->level = sqrt((double)t.e2 / t.ne);
    r->snr = v > 0 && e > 0 ? 10 * log10(e * e / (2 * v)) : 60;
    if (r->snr > 60) r->snr = 60;
    r->offset = mean / Q20 / h->Tr;
    r->dev = 2.3 * sqrt(vb > 0 ? vb : 0) / Q20 / h->Tr;   /* (98 % of a normal distribution) */
    r->pilot = t.npil ? t.pil / t.npil : 0;
    if (r->pilot < 2500) r->pilot = 0;
    r->doubt = t.holes ? (double)t.doubt / t.holes : 0;
    return out;
}
