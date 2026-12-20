/* mpart.c - the part tester's arithmetic (mpart.h, docs/METER.md). */
#include "mpart.h"
#include <math.h>
#include <string.h>

/* ========================================================== the curve */
/* Every sample goes to its place in the generator's period. A place then has
 * thirty samples a record: the converter's steps of 1/25 division average
 * out, and the curve is drawn finer than the screen has it */
int pt_fold(pt_acc_t *a, const int16_t *x1, const int16_t *x2, int n, double w, const double k[2], const double z[2])
{
    mc_sine_t s;
    if (mc_sine(x1, n, w, &s) || cabs(s.a) < 4) return -1;
    /* x1 = |a| cos(w i + arg a): its rising zero is at w i + arg a = -90 degrees */
    double ph = (carg(s.a) + M_PI / 2) / (2 * M_PI) * PT_N, dp = w / (2 * M_PI) * PT_N;
    ph -= PT_N * floor(ph / PT_N);
    /* (32-bit fractions: no FPU) */
    uint32_t p = (uint32_t)(ph / PT_N * 4294967296.0), d = (uint32_t)(dp / PT_N * 4294967296.0);
    int32_t t1[PT_N] = { 0 }, t2[PT_N] = { 0 };
    int c[PT_N] = { 0 };
    int64_t sq = 0;
    for (int i = 0; i < s.n; i++, p += d) {
        int b = (int)(p >> 25);
        t1[b] += x1[i]; t2[b] += x2[i]; c[b]++;
        sq += (int32_t)x2[i] * x2[i];
    }
    double e = (double)sq;
    for (int b = 0; b < PT_N; b++) {
        if (c[b]) e -= (double)t2[b] * t2[b] / c[b];
        a->s1[b] += (t1[b] - c[b] * z[0]) * k[0];
        a->s2[b] += (t2[b] - c[b] * z[1]) * k[1];
        a->k[b] += c[b];
    }
    a->v1 += cabs(s.a) * k[0];
    a->wild += e / s.n * k[1] * k[1];
    a->n++;
    return 0;
}

/* what of x (a period) is not smooth: the difference of neighbours, rms / 1.22 */
static double noise(const float *x)
{
    double e = 0;
    for (int b = 0; b < PT_N; b++) {
        double d = x[b] - (x[(b + PT_N - 1) % PT_N] + x[(b + 1) % PT_N]) / 2;
        e += d * d;
    }
    return sqrt(e / PT_N / 1.5);
}

void pt_curve(const pt_acc_t *a, double r, double rin, pt_curve_t *c)
{
    memset(c, 0, sizeof *c);
    if (!a->n) return;
    for (int b = 0; b < PT_N; b++) {
        int k = a->k[b];
        if (!k) return;
        double v1 = a->s1[b] / k, v2 = a->s2[b] / k;
        c->v[b] = (float)v2;
        c->i[b] = (float)((v1 - v2) / r - v2 / rin);
    }
    c->n = PT_N;
    c->v1 = a->v1 / a->n;
    c->wild = sqrt(fmax(a->wild / a->n, 0));
    c->r = r;
    c->nv = noise(c->v);
    c->ni = noise(c->i);
}

/* the sine at the generator's frequency in x, and what is left: rms */
static cpx first(const float *x, double *rest)
{
    double re = 0, im = 0, m = 0, p = 0;
    for (int b = 0; b < PT_N; b++) {
        double q = 2 * M_PI * (b + 0.5) / PT_N;
        re += x[b] * cos(q); im -= x[b] * sin(q); m += x[b];
    }
    re *= 2.0 / PT_N; im *= 2.0 / PT_N; m /= PT_N;
    for (int b = 0; b < PT_N; b++) p += (x[b] - m) * (x[b] - m);
    p = p / PT_N - (re * re + im * im) / 2;
    *rest = p > 0 ? sqrt(p) : 0;
    return re + im * I;
}

void pt_look(const pt_curve_t *c, pt_look_t *o)
{
    double rv, ri;
    memset(o, 0, sizeof *o);
    o->linear = 1;
    o->z = 1e12;
    if (!c->n) return;
    cpx v = first(c->v, &rv), i = first(c->i, &ri);
    for (int b = 0; b < PT_N; b++) {
        if (c->i[b] > o->imax[0]) o->imax[0] = c->i[b];
        if (-c->i[b] > o->imax[1]) o->imax[1] = -c->i[b];
    }
    /* either the current or the voltage is bent: a diode cuts pieces out of
     * the one, two of them against each other flatten the other */
    double full = c->v1 / c->r, bi = 0, bv = 0;
    if (ri > 4 * c->ni && ri > 0.004 * full) bi = ri * sqrt(2) / fmax(cabs(i), 1e-12);
    if (rv > 4 * c->nv && rv > 0.004 * c->v1) bv = rv * sqrt(2) / fmax(cabs(v), 1e-12);
    o->bent = fmax(bi, bv);
    o->linear = o->bent < 0.2;
    if (o->linear) {
        if (cabs(i) > 4 * c->ni / sqrt(PT_N / 2) && cabs(i) > 0.002 * full) { cpx z = v / i; o->z = cabs(z); o->deg = carg(z) * 180 / M_PI; o->dz = (c->nv + c->ni * o->z) / sqrt(PT_N / 2) / cabs(i); }
        return;
    }
    /* Where the zeros of the two channels lie is known to a few codes, which
     * looks like a current the other way round: 6 % of the most there can be.
     * And channels that differ by 3 % show one in step with the voltage: a
     * small current must come late, at the top of the voltage only */
    for (int d = 0; d < 2; d++) {
        double sg = d ? -1 : 1, top = 0, hi = 0, mid = 0;
        int nh = 0, nm = 0;
        for (int b = 0; b < PT_N; b++) if (sg * c->v[b] > top) top = sg * c->v[b];
        for (int b = 0; b < PT_N; b++) {
            double u = sg * c->v[b] / fmax(top, 1e-6);
            if (u > 0.95) { hi += sg * c->i[b]; nh++; } else if (u > 0.4 && u < 0.6) { mid += sg * c->i[b]; nm++; }
        }
        int late = !nh || !nm || mid / nm < 0.3 * hi / nh;
        o->on[d] = o->imax[d] > 0.06 * full && o->imax[d] > 0.05 * o->imax[!d] && (late || o->imax[d] > 0.3 * full);
    }
}

/* what the current reads where there is none: the difference of the two
 * channels' zeros */
static double zero_i(const pt_curve_t *c, double sg, double below)
{
    double s = 0;
    int n = 0;
    for (int b = 0; b < c->n; b++) if (sg * c->v[b] < below && sg * c->v[b] > -0.5) { s += sg * c->i[b]; n++; }
    return n >= 4 ? s / n : 0;
}

static double drop(const pt_curve_t *c, int dir, double want, double i0, double *at)
{
    double most = 0, sg = dir ? -1 : 1;
    for (int b = 0; b < c->n; b++) if (sg * c->i[b] - i0 > most) most = sg * c->i[b] - i0;
    double i = want > 0 ? want : most > 1.1e-3 ? 1e-3 : 0.8 * most;
    if (at) *at = i;
    if (!(most > 0) || i > most) return 0;
    /* a line through the points around it */
    for (double win = 0.15; win < 1; win *= 1.6) {
        double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (int b = 0; b < c->n; b++) {
            double x = sg * c->i[b] - i0 - i, y = sg * c->v[b];
            if (fabs(x) > win * i + 2 * c->ni) continue;
            n++; sx += x; sy += y; sxx += x * x; sxy += x * y;
        }
        if (n < 4) continue;
        double det = n * sxx - sx * sx;
        double v = det > 1e-12 * n * sxx ? (sy * sxx - sx * sxy) / det : sy / n;
        return v > 0 ? v : 0;
    }
    return 0;
}

double pt_drop(const pt_curve_t *c, int dir, double want, double *at)
{
    double v = drop(c, dir, want, 0, at);
    if (v > 0.1) v = drop(c, dir, want, zero_i(c, dir ? -1 : 1, 0.55 * v), at);
    return v;
}

/* ================================================ a part of two leads */
void pt_diode(const double v[2], const double i[2], const double v01[2], pt_two_t *o)
{
    memset(o, 0, sizeof *o);
    int a = v[0] > 0, b = v[1] > 0;
    if (!a && !b) { o->kind = PK_NOTHING; o->what = "Nothing"; return; }
    o->dir = a && b ? v[1] < v[0] : b;                       /* both ways: the lower one is forward */
    int d = o->dir;
    o->vf = v[d]; o->iff = i[d]; o->vf01 = v01[d];
    if (a && b) {
        o->vz = v[!d]; o->iz = i[!d];
        if (o->vz < 1.25 * o->vf + 0.05) {
            if (o->vf < 1.3) { o->kind = PK_PAIR; o->what = o->vf < 0.42 ? "Two Schottky diodes, crossed" : "Two diodes, crossed"; }
            else { o->kind = PK_TVS; o->what = "Two-way: TVS, two zeners, or two LEDs"; }
        } else if (o->vz < 1.3) { o->kind = PK_PAIR; o->what = "Two unlike diodes, crossed"; }
        else if (o->vf > 1.3) { o->kind = PK_TVS; o->what = "Two-way, unequal: two LEDs or zeners"; }
        else { o->kind = PK_ZENER; o->what = "Zener diode"; }
        return;
    }
    o->kind = PK_DIODE;
    if (o->vf < 0.42) o->what = "Schottky or germanium diode";
    else if (o->vf < 0.9) { o->what = "Silicon diode"; o->note = "A zener above 3 V looks the same: more volts than there are here"; }
    else if (o->vf < 1.35) { o->what = "Infrared LED"; o->note = "Or two silicon diodes in a row"; o->kind = PK_LED; }
    else {
        o->kind = PK_LED;
        o->what = o->vf < 1.74 ? "LED, red" : o->vf < 1.92 ? "LED, red, orange or yellow" : o->vf < 2.25 ? "LED, yellow or green" : "LED, blue, white or bright green";
    }
}

/* What tells a capacitor from a resistor is what it does at 100 Hz, and a
 * coil from a wire what it does at the top: each frequency has its own
 * reading with its own error. A C or an L that is certain somewhere goes
 * before R, unless the part carries DC: then it is a resistor with something
 * beside it */
int pt_rlc(const mc_part_t p[MC_NF], const double unc[MC_NF], const uint8_t st[MC_NF])
{
    int best[MF_N] = { -1, -1, -1, -1, -1 }, low = -1;
    for (int f = 0; f < MC_NF; f++) {
        if (!st[f]) continue;
        if (low < 0) low = f;
        int k = p[f].fn;
        if (k > 0 && k < MF_N && (best[k] < 0 || unc[f] < unc[best[k]])) best[k] = f;
    }
    if (low < 0) return -1;
    int c = best[MF_C], l = best[MF_L], r = best[MF_R];
    if (c >= 0 && (unc[c] > 0.25 || (p[low].fn == MF_R && unc[low] < 0.1))) c = -1;
    if (l >= 0 && unc[l] > 0.25) l = -1;
    /* an electrolytic is a coil above its resonance, a coil a capacitor above its own: the lower one is the part */
    if (c >= 0 && l >= 0) { int fc = 0, fl = 0; while (!st[fc] || p[fc].fn != MF_C) fc++; while (!st[fl] || p[fl].fn != MF_L) fl++; return fc < fl ? c : l; }
    if (c >= 0) return c;
    if (l >= 0) return l;
    if (r >= 0) return r;
    /* nothing is certain: the least uncertain */
    int m = low;
    for (int f = 0; f < MC_NF; f++) if (st[f] && unc[f] < unc[m]) m = f;
    return m;
}

/* Each reading takes a second or more, so only those are made that can still
 * change the answer: the first where the part is about as many ohms as the
 * known resistor, after that the one that is better for what was found. Any
 * reading says what a capacitor or a coil is that is hardly anything else; a
 * resistor has to be one at a high frequency too, or it is the wire of a coil */
int pt_next(const pt_look_t *l, double r, const mc_part_t p[MC_NF], const double unc[MC_NF], const uint8_t st[MC_NF], int best)
{
    static const int ORDER[] = { 4, 2, 5, 3, 0 };            /* 100 kHz, 1 kHz, 1 MHz, 10 kHz, 100 Hz */
    int n = 0, left = -1, dc = l->z < 1e11 && fabs(l->deg) < 30;
    uint8_t ok[MC_NF];
    for (int f = 0; f < MC_NF; f++) { n += st[f] != PR_NONE; ok[f] = st[f] == PR_OK; }
    for (int k = 4; k >= 0; k--) if (st[ORDER[k]] == PR_NONE) left = ORDER[k];
    if (!n) {
        double x = l->z * sin(l->deg * M_PI / 180), f;
        if (l->z > 1e11 || l->z < 0.0005 * r || (l->z < 0.003 * r && l->deg > -30)) return 4;       /* (a large electrolytic is little at 100 Hz too) */
        if (fabs(l->deg) < 8) return 2;
        f = x < 0 ? -x / r * MC_F[0] : r / x * MC_F[0];
        int b = 0;
        for (int k = 2; k < MC_NF; k++) if (fabs(log(MC_F[k] / f)) < fabs(log(MC_F[b] / f))) b = k;
        return b;
    }
    int b = pt_rlc(p, unc, ok);
    if (b < 0) {
        if (st[4] == PR_OPEN && l->z > 1e11) return -1;      /* nothing there */
        if (st[4] == PR_SHORT && st[5] != PR_NONE) return -1;
        return st[4] == PR_SHORT ? 5 : left;
    }
    const mc_part_t *q = &p[b];
    if (q->fn == MF_R) {
        if (st[2] == PR_NONE) return 2;
        if (st[2] == PR_OK && p[2].fn == MF_R && p[2].az > 0.1 * r && fabs(p[2].deg) < 2 && (unc[2] < 0.1 || p[2].az > 10 * r)) return -1;
        return st[4] == PR_NONE ? 4 : -1;
    }
    if (q->fn != MF_C && q->fn != MF_L) return best >= 0 && st[best] == PR_NONE ? best : left;
    if (q->fn == MF_C && dc && st[2] == PR_NONE) return 2;   /* it carries DC: a resistor with something beside it? */
    int sure = 0;
    for (int f = 0; f < MC_NF; f++) sure |= ok[f] && p[f].fn == q->fn && fabs(p[f].xs) >= 3 * fabs(p[f].rs) && unc[f] <= 0.25;
    if (sure && unc[b] <= 0.025) return -1;
    if (best >= 0 && st[best] == PR_NONE) return best;
    if (sure) return -1;
    /* as much wire as coil: a higher frequency tells them apart, for a capacitor and its ESR a lower one */
    int d = q->fn == MF_L ? 1 : -1, f = b + d;
    if (f == 1) f += d;
    return f >= 0 && f < MC_NF && st[f] == PR_NONE ? f : left;
}

/* ============================================== a part of three leads */
void pt_net_put(pt_net_t *t, int a, int b, const pt_curve_t *c, double open)
{
    pt_look_t k;
    pt_look(c, &k);
    t->d[a][b] = t->d[b][a] = t->r[a][b] = t->r[b][a] = 0;
    if (k.linear) {
        if (k.z < open && fabs(k.deg) < 45) t->r[a][b] = t->r[b][a] = k.z;
        return;
    }
    for (int d = 0; d < 2; d++) if (k.on[d]) {
        double v = pt_drop(c, d, 0, NULL);
        if (d) t->d[b][a] = v; else t->d[a][b] = v;
    }
}

void pt_three(const pt_net_t *t, pt_three_t *o)
{
    int nd = 0, nr = 0, out[3] = { 0 }, in[3] = { 0 };
    memset(o, 0, sizeof *o);
    o->b = o->c = o->e = -1;
    for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) {
        if (a == b) continue;
        if (t->d[a][b] > 0) { nd++; out[a]++; in[b]++; }
        if (a < b && t->r[a][b] > 0) nr++;
    }
    if (!nd && !nr) { o->kind = P3_NOTHING; return; }
    if (!nd) {
        int a = 0, b = 1;
        for (int x = 0; x < 3; x++) for (int y = x + 1; y < 3; y++) if (t->r[x][y] > t->r[a][b]) { a = x; b = y; }
        o->ohm = t->r[a][b];
        if (nr == 3) {
            /* the end-to-end resistance is the two others together */
            o->kind = o->ohm < 3 ? P3_SHORT : P3_POT;
            o->b = 3 - a - b;
            return;
        }
        for (int x = 0; x < 3; x++) for (int y = x + 1; y < 3; y++) if (t->r[x][y] > 0) o->b = 3 - x - y;
        o->kind = nr == 1 ? P3_CHARGED : P3_OTHER;           /* one pair, the third open: a MOSFET whose gate holds a charge */
        return;
    }
    if (nr == 1 && nd == 2) {                                /* a channel, and a gate with a diode to both its ends */
        for (int g = 0; g < 3; g++) {
            int x = (g + 1) % 3, y = (g + 2) % 3;
            if (!(t->r[x][y] > 0) || (out[g] != 2 && in[g] != 2)) continue;
            o->kind = out[g] == 2 ? P3_JFET_N : P3_JFET_P;
            o->b = g; o->ohm = t->r[x][y];
            o->v[0] = out[g] == 2 ? t->d[g][x] : t->d[x][g];
            o->v[1] = out[g] == 2 ? t->d[g][y] : t->d[y][g];
            return;
        }
    }
    if (nr) { o->kind = P3_OTHER; return; }
    if (nd == 1) {
        for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) if (a != b && t->d[a][b] > 0) {
            /* N channel: the body diode goes from source to drain */
            o->kind = P3_MOS; o->e = a; o->c = b; o->b = 3 - a - b; o->v[0] = t->d[a][b];
        }
        return;
    }
    for (int b = 0; b < 3; b++) {
        int npn = out[b] == 2 && !in[b], x = (b + 1) % 3, y = (b + 2) % 3;
        if (!npn && !(in[b] == 2 && !out[b])) continue;
        double vx = npn ? t->d[b][x] : t->d[x][b], vy = npn ? t->d[b][y] : t->d[y][b];
        double xy = t->d[x][y], yx = t->d[y][x];
        if (nd == 3) {
            /* two diodes in a row: the far pin shows both drops together */
            double far = vx > vy ? vx : vy, near = vx > vy ? vy : vx, third = xy > 0 ? xy : yx;
            if (fabs(far - near - third) < 0.15 * far) {
                o->kind = P3_CHAIN;
                int end = vx > vy ? x : y;
                if (npn) { o->e = b; o->c = end; } else { o->e = end; o->c = b; }
                o->b = 3 - b - end;
                o->v[0] = near; o->v[1] = third;
                return;
            }
            o->damper = 1;
        } else if (nd != 2) break;
        o->kind = npn ? P3_NPN : P3_PNP;
        o->b = b;
        /* the emitter is doped more: its junction needs a little more. With a
         * damper the diode says it: from emitter to collector in an NPN */
        int e = vx > vy ? x : y;
        if (o->damper) {
            /* One pin feeds both others, one is fed by both, and the emitter
             * is between them: an NPN with its base first, or a PNP with its
             * base last. The drops make a guess, the gain tells (pt_other) */
            int from = npn ? b : xy > 0 ? x : y, to = npn ? (xy > 0 ? y : x) : b;
            e = 3 - from - to;
            npn = t->d[from][e] >= t->d[e][to];
            o->kind = npn ? P3_NPN : P3_PNP;
            o->b = npn ? from : to; o->c = npn ? to : from; o->e = e;
            o->v[0] = npn ? t->d[from][e] : t->d[e][to]; o->v[1] = t->d[from][to];
            return;
        }
        o->e = e; o->c = 3 - b - e;
        o->v[0] = e == x ? vx : vy; o->v[1] = e == x ? vy : vx;
        return;
    }
    o->kind = P3_OTHER;
}

void pt_other(pt_three_t *o)
{
    int b = o->b;
    o->kind = o->kind == P3_NPN ? P3_PNP : P3_NPN;
    o->b = o->c; o->c = b;
}

double pt_hfe(const pt_curve_t *c, int pnp, double vbe, double rb, double *ic)
{
    double sg = pnp ? -1 : 1, best = 0, sb = 0, sc = 0, i0 = zero_i(c, sg, vbe - 0.15);
    if (ic) *ic = 0;
    for (int b = 0; b < c->n; b++) if (sg * c->i[b] - i0 > best) best = sg * c->i[b] - i0;
    if (best < 5 * c->ni || best < 1e-5) return 0;
    /* around the top of the sine: currents and base current from the mean there */
    for (int b = 0; b < c->n; b++) {
        double i = sg * c->i[b] - i0, v = sg * c->v[b];
        if (i < 0.9 * best) continue;
        double ib = (v - vbe) / rb;
        if (ib <= 0) continue;
        sb += ib; sc += i - ib;
    }
    if (!(sb > 0) || sc <= 0) return 0;
    if (ic) {
        int n = 0;
        for (int b = 0; b < c->n; b++) if (sg * c->i[b] - i0 >= 0.9 * best && sg * c->v[b] > vbe) n++;
        *ic = n ? sc / n : 0;
    }
    return sc / sb;
}
