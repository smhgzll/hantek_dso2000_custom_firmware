/* mcalc.c - the arithmetic of the LCR meter and the voltmeter (mcalc.h,
 * docs/METER.md). No SCPI, no screen: it is tested on a PC. */
#include "mcalc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const double MC_F[MC_NF] = { 100, 120, 1e3, 1e4, 1e5, 1e6 };
const double MC_VD[MC_NS] = { 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, .1, .2, .5, 1, 2, 5, 10 };
const double MC_R0[MC_NR] = { 47, 1e3, 10e3, 100e3 };

/* ============================================================ samples */
#define MAXN 16384

/* The scope has no FPU: the window and the sine are tables of integers,
 * worked out once for a frequency, and a record costs sums only. */
int mc_sine(const int16_t *x, int n, double w, mc_sine_t *o)
{
    static int32_t tw[MAXN], tc[MAXN], ts[MAXN];         /* window, window * cos, window * -sin; 1 = 2^14 */
    static double of_w;
    static int of_n, N;
    static double sw;
    memset(o, 0, sizeof *o);
    if (n > MAXN) n = MAXN;
    if (w <= 0 || w > 2.8 || n < 64) return -1;
    if (w != of_w || n != of_n) {
        double per = floor(n * w / (2 * M_PI));
        N = 0;
        of_w = w; of_n = n;
        if (per < 3) return -1;
        N = (int)(per * 2 * M_PI / w + 0.5);
        if (N > n) N = n;
        double cr = 1, ci = 0, c1 = cos(w), s1 = -sin(w), hc = 1, hs = 0, h1 = cos(2 * M_PI / N), k1 = sin(2 * M_PI / N), t;
        sw = 0;
        for (int i = 0; i < N; i++) {
            double win = 0.5 - 0.5 * hc;
            tw[i] = (int32_t)lrint(win * 16384);
            tc[i] = (int32_t)lrint(win * cr * 16384);
            ts[i] = (int32_t)lrint(win * ci * 16384);
            sw += tw[i];
            t = cr * c1 - ci * s1; ci = cr * s1 + ci * c1; cr = t;
            t = hc * h1 - hs * k1; hs = hc * k1 + hs * h1; hc = t;
        }
    }
    if (!N) return -1;
    int64_t sr = 0, si = 0, sm = 0, s2 = 0, cs = 0, ss = 0;
    /* the sine's top and bottom: what 1/64 of the samples reach. A sine is
     * that long within 0.1 % of its peak; a spike from outside is shorter,
     * and one sample at the edge of the screen is no overdriven channel */
    int32_t hist[256] = { 0 };
    for (int i = 0; i < N; i++) {
        int32_t v = x[i];
        hist[v < -128 ? 0 : v > 127 ? 255 : v + 128]++;
        sr += (int64_t)v * tc[i];
        si += (int64_t)v * ts[i];
        sm += (int64_t)v * tw[i];
        s2 += (int64_t)(v * v) * tw[i];
        cs += tc[i]; ss += ts[i];
    }
    int lo = -128, hi = 127, skip = N / 64;
    for (int k = hist[0]; k <= skip && lo < 127; k += hist[lo + 128]) lo++;
    for (int k = hist[255]; k <= skip && hi > -128; k += hist[hi + 128]) hi--;
    double mean = (double)sm / sw;
    /* (the mean's share in the two sums: nearly none, the tables end with whole periods) */
    double re = 2 * ((double)sr - mean * (double)cs) / sw, im = 2 * ((double)si - mean * (double)ss) / sw;
    double p = (double)s2 / sw - mean * mean - (re * re + im * im) / 2;
    o->a = re + im * I;
    o->mean = mean;
    o->resid = p > 0 ? sqrt(p) : 0;
    o->lo = lo; o->hi = hi; o->n = N;
    return 0;
}

void mc_volt(const int16_t *x, int n, mc_volt_t *o)
{
    static int32_t tw[MAXN];
    static int of_n;
    static double sw;
    memset(o, 0, sizeof *o);
    if (n > MAXN) n = MAXN;
    if (n < 16) return;
    if (n != of_n) {
        of_n = n; sw = 0;
        for (int i = 0; i < n; i++) { tw[i] = (int32_t)lrint((0.5 - 0.5 * cos(2 * M_PI * (i + 0.5) / n)) * 16384); sw += tw[i]; }
    }
    int64_t s1 = 0, s2 = 0;
    int lo = 32767, hi = -32768;
    for (int i = 0; i < n; i++) {
        int32_t v = x[i];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        s1 += (int64_t)v * tw[i];
        s2 += (int64_t)(v * v) * tw[i];
    }
    o->mean = (double)s1 / sw;
    double p = (double)s2 / sw - o->mean * o->mean;
    o->ac = p > 0 ? sqrt(p) : 0;
    o->lo = lo; o->hi = hi;
}

/* ======================================================== calibration */
const int MC_PROBE[MC_NP] = { 1, 10, 100, 1000 };

int mc_probe_n(int probe)
{
    int n = 0;
    while (n < MC_NP - 1 && MC_PROBE[n] < probe) n++;
    return n;
}

static void one_init(mc_cal_t *c)
{
    memset(c, 0, sizeof *c);
    for (int h = 0; h < 2; h++) for (int s = 0; s < MC_NS; s++) {
        for (int f = 0; f <= MC_NF; f++) c->m[h][s][f] = 1;
        c->gain[h][s] = 1;
    }
    for (int i = 0; i < MC_NR; i++) c->r[i] = MC_R0[i];
}

void mc_cal_init(mc_cal_t c[MC_NP]) { for (int p = 0; p < MC_NP; p++) one_init(&c[p]); }

void mc_cal_share(mc_cal_t c[MC_NP], int from)
{
    const mc_cal_t *o = &c[from];
    for (int p = 0; p < MC_NP; p++) {
        if (p == from) continue;
        memcpy(c[p].r, o->r, sizeof o->r); memcpy(c[p].rok, o->rok, sizeof o->rok);
        memcpy(c[p].zok, o->zok, sizeof o->zok);
        memcpy(c[p].zero, o->zero, sizeof o->zero); memcpy(c[p].noise, o->noise, sizeof o->noise);
    }
}

static int sane(double v, double lo, double hi) { return isfinite(v) && v >= lo && v <= hi; }

static int any(const mc_cal_t *c)
{
    int n = c->match || c->gok[0] || c->gok[1];
    for (int p = 0; p < 2; p++) for (int i = 0; i < MC_NR; i++) n |= c->ok_o[p][i] | c->ok_s[p][i];
    return n;
}

int mc_cal_save(const mc_cal_t cs[MC_NP], const char *path)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    const mc_cal_t *c = cs;
    fprintf(f, "# dsomod meter: what its calibration measured (docs/METER.md). Delete the file to start again.\n"
               "# R n ohms: the resistors; Z channel step mean rms: codes at 0 V\n");
    for (int i = 0; i < MC_NR; i++) if (c->rok[i]) fprintf(f, "R %d %.8g\n", i, c->r[i]);
    for (int h = 0; h < 2; h++) for (int s = 0; s < MC_NS; s++) if (c->zok[h]) fprintf(f, "Z %d %d %.6g %.6g\n", h, s, c->zero[h][s], c->noise[h][s]);
    fprintf(f, "# for one Probe setting: M channel step frequency re im: the channels against each other;\n"
               "# O, S place resistor frequency re im: open (siemens), short (ohms); G channel step factor\n");
    for (int n = 0; n < MC_NP; n++) {
        if (!any(c = &cs[n])) continue;
        fprintf(f, "probe %d\nmatch %d\n", MC_PROBE[n], c->match);
        if (c->match)
            for (int h = 0; h < 2; h++) for (int s = 0; s < MC_NS; s++) if (c->mok[h][s]) for (int k = 0; k < MC_NF; k++)
                fprintf(f, "M %d %d %d %.8g %.8g\n", h, s, k, creal(c->m[h][s][k]), cimag(c->m[h][s][k]));
        for (int p = 0; p < 2; p++) for (int i = 0; i < MC_NR; i++) for (int k = 0; k < MC_NF; k++) {
            if (c->ok_o[p][i]) fprintf(f, "O %d %d %d %.8g %.8g\n", p, i, k, creal(c->yo[p][i][k]), cimag(c->yo[p][i][k]));
            if (c->ok_s[p][i]) fprintf(f, "S %d %d %d %.8g %.8g\n", p, i, k, creal(c->zs[p][i][k]), cimag(c->zs[p][i][k]));
        }
        for (int h = 0; h < 2; h++) for (int s = 0; s < MC_NS; s++) if (c->gok[h]) fprintf(f, "G %d %d %.8g\n", h, s, c->gain[h][s]);
    }
    fprintf(f, "end\n");
    int bad = fflush(f) || fsync(fileno(f));
    if (fclose(f) || bad || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

/* Every number is looked at: a damaged file must not bend the readings. A
 * group counts only when all of it is there, the file only with its end */
int mc_cal_load(mc_cal_t c[MC_NP], const char *path)
{
    static mc_cal_t ts[MC_NP];
    static struct { int m[2][MC_NS], o[2][MC_NR], s[2][MC_NR], g[2], match; } n[MC_NP];
    int nz[2] = { 0 }, set = 0, whole = 0;
    char l[160];
    memset(n, 0, sizeof n);
    mc_cal_init(c);
    mc_cal_init(ts);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    while (fgets(l, sizeof l, f)) {
        int a, b, k;
        double x, y;
        mc_cal_t *t = &ts[set];
        if (!strncmp(l, "end", 3)) { whole = 1; break; }
        if (sscanf(l, "probe %d", &a) == 1) {
            set = mc_probe_n(a);
            if (MC_PROBE[set] != a) goto bad;
        } else if (sscanf(l, "match %d", &a) == 1) n[set].match = a == 1 || a == 2 ? a : 0;
        else if (sscanf(l, "M %d %d %d %lf %lf", &a, &b, &k, &x, &y) == 5) {
            if (a < 0 || a > 1 || b < 0 || b >= MC_NS || k < 0 || k >= MC_NF || !sane(x, 0.5, 2) || !sane(y, -1, 1)) goto bad;
            t->m[a][b][k] = x + y * I; n[set].m[a][b]++;
        } else if (sscanf(l, "R %d %lf", &a, &x) == 2) {
            if (a < 0 || a >= MC_NR || !sane(x, 0.1, 1e7)) goto bad;
            ts[0].r[a] = x; ts[0].rok[a] = 1;
        } else if (sscanf(l, "O %d %d %d %lf %lf", &a, &b, &k, &x, &y) == 5) {
            if (a < 0 || a > 1 || b < 0 || b >= MC_NR || k < 0 || k >= MC_NF || !sane(x, -10, 10) || !sane(y, -10, 10)) goto bad;
            t->yo[a][b][k] = x + y * I; n[set].o[a][b]++;
        } else if (sscanf(l, "S %d %d %d %lf %lf", &a, &b, &k, &x, &y) == 5) {
            if (a < 0 || a > 1 || b < 0 || b >= MC_NR || k < 0 || k >= MC_NF || !sane(x, -1e7, 1e7) || !sane(y, -1e7, 1e7)) goto bad;
            t->zs[a][b][k] = x + y * I; n[set].s[a][b]++;
        } else if (sscanf(l, "Z %d %d %lf %lf", &a, &b, &x, &y) == 4) {
            if (a < 0 || a > 1 || b < 0 || b >= MC_NS || !sane(x, -127, 127) || !sane(y, 0, 60)) goto bad;
            ts[0].zero[a][b] = x; ts[0].noise[a][b] = y; nz[a]++;
        } else if (sscanf(l, "G %d %d %lf", &a, &b, &x) == 3) {
            if (a < 0 || a > 1 || b < 0 || b >= MC_NS || !sane(x, 0.5, 2)) goto bad;
            t->gain[a][b] = x; n[set].g[a]++;
        }
    }
    fclose(f);
    if (!whole) return -1;
    for (int p = 0; p < MC_NP; p++) {
        mc_cal_t *t = &ts[p];
        t->match = n[p].match;
        for (int h = 0; h < 2; h++) {
            for (int s = 0; s < MC_NS; s++) { t->mok[h][s] = n[p].m[h][s] == MC_NF; if (s < MC_MS && !t->mok[h][s]) t->match = 0; }
            t->gok[h] = n[p].g[h] == MC_NS;
            for (int i = 0; i < MC_NR; i++) { t->ok_o[h][i] = n[p].o[h][i] == MC_NF; t->ok_s[h][i] = n[p].s[h][i] == MC_NF; }
        }
    }
    for (int h = 0; h < 2; h++) ts[0].zok[h] = nz[h] == MC_NS;
    mc_cal_share(ts, 0);
    memcpy(c, ts, sizeof ts);
    return 0;
bad:
    fclose(f);
    return -1;
}

double mc_freq(const mc_cal_t *c, int f) { return f < MC_NF ? MC_F[f] : c->fx; }

/* the two calibrated frequencies around f (120 Hz is too close to 100 Hz to
 * say how anything goes on), and how far it is between them, in log f */
static double around(double f, int *a, int *b)
{
    static const int AT[] = { 0, 2, 3, 4, 5 };
    int k = 0;
    while (k < 3 && f > MC_F[AT[k + 1]]) k++;
    *a = AT[k]; *b = AT[k + 1];
    double t = log(f / MC_F[*a]) / log(MC_F[*b] / MC_F[*a]);
    return t < 0 ? 0 : t > 1 ? 1 : t;
}

void mc_cal_at(mc_cal_t *c, double f)
{
    int a, b;
    double t = around(f, &a, &b), fa = MC_F[a], fb = MC_F[b], w = 2 * M_PI * f;
    c->fx = f;
    for (int h = 0; h < 2; h++) for (int s = 0; s < MC_NS; s++) {
        cpx x = c->m[h][s][a], y = c->m[h][s][b];
        /* phase = p / f + q f through both */
        double px = carg(x), py = carg(y), q = (py * fb - px * fa) / (fb * fb - fa * fa), p = (px - q * fa) * fa;
        double g = exp(log(cabs(x)) * (1 - t) + log(cabs(y)) * t);
        c->m[h][s][MC_FX] = g * cexp((p / f + q * f) * I);
    }
    for (int p = 0; p < 2; p++) for (int i = 0; i < MC_NR; i++) {
        cpx x = c->yo[p][i][a], y = c->yo[p][i][b];
        c->yo[p][i][MC_FX] = creal(x) * (1 - t) + creal(y) * t + w * (cimag(x) / fa * (1 - t) + cimag(y) / fb * t) / (2 * M_PI) * I;
        x = c->zs[p][i][a]; y = c->zs[p][i][b];
        c->zs[p][i][MC_FX] = creal(x) * (1 - t) + creal(y) * t + w * (cimag(x) / fa * (1 - t) + cimag(y) / fb * t) / (2 * M_PI) * I;
    }
}

cpx mc_ratio(const mc_cal_t *c, cpx a1, cpx a2, int s1, int s2, int f)
{
    if (cabs(a1) < 1e-9) return 0;
    cpx r = a2 * MC_VD[s2] / (a1 * MC_VD[s1]);
    if (c->match && c->mok[0][s1] && c->mok[1][s2]) r *= c->m[0][s1][f] / c->m[1][s2][f];
    return r;
}

void mc_pair(int k, int *s1, int *s2)
{
    *s2 = k < MC_MS ? k : MC_MS - 2 - (k - MC_MS);
    *s1 = k < MC_MS ? k : *s2 + 1;
}

double mc_gen_vpp(double vpp, double a, int *n)
{
    double k = 2048 * a / 7;                             /* counts a volt peak to peak */
    int c = (int)floor((vpp > 7 ? 7 : vpp) * k);
    if (c < 1) c = 1;
    while (c > 1 && (c + 0.5) / k > 7) c--;
    if (n) *n = c;
    return (c + 0.5) / k;                                /* (phoenix cuts the half off again) */
}

#define S_LINK  0.006                    /* what the converter can do to one link (share) */
#define S_STEP  0.010                    /* what phoenix's own calibration leaves between steps */

/* CH2 against CH1 at each step is measured directly. CH1's steps among each
 * other: how high from the ruler; how late from the links. Without a ruler
 * the links give the height too, and phoenix's own calibration counts, the
 * more so the less a link can tell */
void mc_match(mc_cal_t *c, cpx q[MC_PAIRS][MC_NF], double amp[MC_MS][MC_NF])
{
    double keep = 1 / (S_LINK * S_LINK) / (1 / (S_LINK * S_LINK) + 1 / (S_STEP * S_STEP));
    for (int f = 0; f < MC_NF; f++) {
        c->m[0][MC_MS - 1][f] = 1;
        for (int s = MC_MS - 2; s >= 0; s--) {
            int k = MC_MS + (MC_MS - 2 - s);
            cpx up = c->m[0][s + 1][f];
            if (k < MC_PAIRS) {
                cpx j = q[k][f] / q[s][f];               /* M1(s) / M1(s + 1) */
                up *= cexp(keep * log(cabs(j)) + carg(j) * I);
            }
            if (amp && amp[s][f] > 0 && amp[MC_MS - 1][f] > 0) up *= amp[s][f] / amp[MC_MS - 1][f] / cabs(up);
            c->m[0][s][f] = up;
        }
        for (int s = 0; s < MC_MS; s++) c->m[1][s][f] = c->m[0][s][f] * q[s][f];
    }
    for (int h = 0; h < 2; h++) for (int s = 0; s < MC_NS; s++) c->mok[h][s] = s < MC_MS;
    c->match = amp && amp[0][2] > 0 && amp[MC_MS - 1][2] > 0 ? 2 : 1;
}

void mc_diff(const mc_cal_t *c, int s, double *gain, double *delay)
{
    *gain = 1; *delay = 0;
    if (s < 0 || s >= MC_NS || !c->mok[0][s] || !c->mok[1][s]) return;
    cpx lf = c->m[1][s][2] / c->m[0][s][2], hf = c->m[1][s][MC_NF - 1] / c->m[0][s][MC_NF - 1];
    *gain = cabs(lf);
    *delay = -carg(hf) / (2 * M_PI * MC_F[MC_NF - 1]);
}

/* ====================================================== the impedance */
/* a channel's input without a measured "open": the manual's 1 MOhm and
 * 13 pF, with a 10X probe 10 MOhm */
static cpx y_input(double probe, double w) { return 1 / (probe >= 9.9 ? 1e7 : 1e6) + w * 13e-12 * I; }

static int other_r(const uint8_t ok[MC_NR], int ri)      /* this resistor's, or the nearest one's */
{
    for (int d = 0; d < MC_NR; d++) {
        if (ri - d >= 0 && ok[ri - d]) return ri - d;
        if (ri + d < MC_NR && ok[ri + d]) return ri + d;
    }
    return -1;
}

int mc_open_gnd(const mc_cal_t *c, int ri) { return other_r(c->ok_o[MC_GND], ri); }

/* the admittance between the leads, *beside: what of it is not the part */
static cpx y_seen(const mc_cal_t *c, cpx r, int place, int ri, int f, double probe, cpx *beside)
{
    double w = 2 * M_PI * mc_freq(c, f), R = c->r[ri];
    int ko = other_r(c->ok_o[place], ri);
    if (place == MC_GND) {
        /* the resistor's current goes through the part and CH2's input */
        if (cabs(r) < 1e-12) r = 1e-12;
        *beside = ko >= 0 ? c->yo[place][ko][f] : y_input(probe, w);
        return (1 - r) / (r * R);
    }
    /* the part's current goes through the resistor and CH2's input */
    int kg = other_r(c->ok_o[MC_GND], ri);
    cpx yin = kg >= 0 ? c->yo[MC_GND][kg][f] : y_input(probe, w);
    if (cabs(1 - r) < 1e-12) r = 1 - 1e-12;
    *beside = ko >= 0 ? c->yo[place][ko][f] : 0;
    /* the part's leads were in that Open as well; now they go to CH1 */
    if (kg >= 0 && cimag(*beside) > 0 && cimag(*beside) < cimag(yin) / 2) yin -= cimag(*beside) * I;
    return r / (1 - r) * (1 / R + yin);
}

cpx mc_z(const mc_cal_t *c, cpx r, int place, int ri, int f, double probe, int raw)
{
    int ks = other_r(c->ok_s[place], ri);
    cpx beside, y = y_seen(c, r, place, ri, f, probe, &beside);
    if (raw) return cabs(y) < 1e-15 ? 1e15 : 1 / y;
    y -= beside;
    if (cabs(y) < 1e-12) y = 1e-12;
    return 1 / y - (ks >= 0 ? c->zs[place][ks][f] : 0);
}

/* r wrong by the share e moves Z by e / |1 - r|, whichever way round the
 * part is: near 0 and near 1 of r the known resistor does not fit. That is
 * the error of all that is between the leads: a small capacitor beside 100 pF
 * of cable, or a small resistor in its leads, gets more of it than its share.
 * Both channels at one step were compared directly; at different ones the
 * steps count as well */
double mc_unc(const mc_cal_t *c, cpx r, double rnoise, int place, int ri, int f, int s1, int s2, double probe, double *loss)
{
    double hz = mc_freq(c, f), far = hz > MC_F[MC_NF - 1] ? (hz - MC_F[MC_NF - 1]) * 3e-9 : 0;        /* beyond what was calibrated */
    double e = !c->match ? 0.04 + hz * 3e-9 : far + hz * 1e-9 + (s1 == s2 ? 0.005 : c->match == 2 ? 0.009 : abs(s1 - s2) <= 2 ? 0.013 : 0.022);
    double ar = cabs(r), b = cabs(1 - r), w = 2 * M_PI * hz, az = cabs(mc_z(c, r, place, ri, f, probe, 0));
    if (loss) *loss = 9.99;
    if (ar < 1e-9 || b < 1e-9) return 9.99;
    double u = e / b, n = rnoise / (ar * b), t = c->rok[ri] ? 0.003 : 0.01;
    /* beside the part and in its leads; a cable on CH2 is beside a part to ground */
    double side = other_r(c->ok_o[place], ri) >= 0 ? 0.5e-12 : place == MC_GND ? 60e-12 : 3e-12;
    int s = other_r(c->ok_s[place], ri) >= 0;
    double leads = w * side * az + ((s ? 0.003 : 0.1) + w * (s ? 1e-8 : 3e-7)) / fmax(az, 1e-6), in = 0;
    /* the part at CH1: CH2's input is beside the known resistor */
    if (place == MC_TOP) {
        int kg = other_r(c->ok_o[MC_GND], ri);
        in = w * (kg < 0 ? 60e-12 : other_r(c->ok_o[place], ri) < 0 ? 4e-12 : 1.5e-12) / cabs(1 / c->r[ri] + (kg >= 0 ? c->yo[MC_GND][kg][f] : y_input(probe, w)));
    }
    cpx beside, y = y_seen(c, r, place, ri, f, probe, &beside), z1 = 1 / (cabs(y - beside) < 1e-12 ? 1e-12 : y - beside);
    u = sqrt(u * u + n * n + in * in) * fmax(1, cabs(z1) * cabs(z1) * cabs(y) / fmax(az, 1e-9));
    if (loss) *loss = fmin(u, 9.99);
    u = sqrt(u * u + t * t + leads * leads);
    return u > 9.99 ? 9.99 : u;
}

void mc_leads(cpx v[MC_NF], const double err[MC_NF])
{
    double x = 0;                        /* im / f of the last good one */
    for (int f = MC_NF - 1; f >= 0; f--) {
        double re = creal(v[f]), im = cimag(v[f]);
        if (fabs(im) >= 3 * err[f]) x = im / MC_F[f]; else im = x * MC_F[f];
        if (fabs(re) < 3 * err[f]) re = 0;
        v[f] = re + im * I;
    }
}

/* A resonance: the phase goes from one side to the other, by 20 degrees and
 * more on both (a resistor's goes through 0 as well, by its noise). In series
 * the reactance is smooth there and the resistance steady, in parallel the
 * susceptance and the conductance: a line between the two points beside the
 * zero gives the frequency, however sharp the resonance is, and the slope of
 * it the Q */
int mc_resonances(const mc_pt_t *p, int n, mc_res_t *o, int max)
{
    int found = 0, last = -1;
    for (int i = 0; i < n && found < max; i++) {
        if (p[i].unc < 0 || p[i].own > 0.5 || p[i].im == 0) continue;
        int a = last;
        last = i;
        if (a < 0 || (p[a].im > 0) == (p[i].im > 0)) continue;
        int far[2] = { 0, 0 };
        for (int d = 0; d < 2; d++) {
            int sg = (d ? p[i].im : p[a].im) > 0;
            for (int k = d ? i : a; k >= 0 && k < n; k += d ? 1 : -1) {
                if (p[k].unc < 0) continue;
                if ((p[k].im > 0) != sg) break;
                if (fabs(p[k].im) > 0.36 * fabs(p[k].re)) { far[d] = 1; break; }
            }
        }
        if (!far[0] || !far[1]) continue;
        mc_res_t *r = &o[found];
        cpx x = p[a].re + p[a].im * I, y = p[i].re + p[i].im * I;
        r->par = p[a].im > 0;                                /* a coil below, a capacitor above */
        if (r->par) { x = 1 / x; y = 1 / y; }
        /* between the two a coil and a capacitor, u f - v / f: exact for a
         * circuit of the two, however far apart the points are */
        double fa = p[a].f, fb = p[i].f, u = (cimag(y) * fb - cimag(x) * fa) / (fb * fb - fa * fa);
        r->f = sqrt(fa * fa - cimag(x) * fa / u);
        double g = creal(x) + (r->f - fa) / (fb - fa) * (creal(y) - creal(x));
        r->q = fabs(g) > 1e-12 ? r->f * u / g : 1e9;
        r->z = r->par ? (fabs(g) > 1e-12 ? 1 / g : 1e12) : g;
        if (!(r->q > 0)) r->q = 1e9;
        found++;
    }
    return found;
}

void mc_part(cpx z, double f, int fn, int mode, int was, mc_part_t *o)
{
    double w = 2 * M_PI * f, re = creal(z), im = cimag(z);
    memset(o, 0, sizeof *o);
    cpx y = cabs(z) > 1e-12 ? 1 / z : 1e12;
    o->rs = re; o->xs = im;
    o->az = cabs(z);
    o->deg = carg(z) * 180 / M_PI;
    o->d = fabs(im) > 1e-12 ? re / fabs(im) : 9999;
    o->q = fabs(re) > 1e-12 ? fabs(im) / fabs(re) : 9999;
    if (o->q > 9999) o->q = 9999;
    if (o->d > 9999) o->d = 9999;
    if (o->d < -9999) o->d = -9999;
    if (fn == MF_AUTO) {                 /* (a part at the limit stays what it was) */
        double lim = was == MF_R ? 0.3 : 0.2;
        fn = fabs(im) < lim * fabs(re) ? MF_R : im < 0 ? MF_C : MF_L;
    }
    o->fn = fn;
    /* the loss of a large capacitor is in series with it (leads, electrolyte),
     * that of a small one across it. A coil's is its wire, in series */
    o->par = mode == MM_AUTO ? fn != MF_L && o->az >= 1000 : mode == MM_PAR;
    if (o->par) {
        double g = creal(y), b = cimag(y);
        o->c = b / w;
        o->l = fabs(b) > 1e-18 ? -1 / (w * b) : 1e9;
        o->r = fabs(g) > 1e-12 ? 1 / g : 1e12;
    } else {
        o->c = fabs(im) > 1e-12 ? -1 / (w * im) : 1e9;
        o->l = im / w;
        o->r = re;
    }
}

/* An error of Z is in both of its parts. Where what is shown is the small
 * one, a coil whose wire has ten times the ohms of its inductance, it counts
 * that much more there (in parallel the share is the same) */
double mc_shown_unc(const mc_part_t *p, double unc)
{
    double x = p->fn == MF_Z ? p->az : fabs(p->fn == MF_R ? p->rs : p->xs);
    return x * 9.99 > unc * p->az ? unc * p->az / x : 9.99;
}

/* the ratio that a part gives (mc_z the other way round) */
cpx mc_r_of(const mc_cal_t *c, cpx z, int place, int ri, int f, double probe)
{
    int ks = other_r(c->ok_s[place], ri);
    cpx beside, w = y_seen(c, 0.5, place, ri, f, probe, &beside);
    if (ks >= 0) z += c->zs[place][ks][f];
    cpx y = 1 / (cabs(z) > 1e-9 ? z : 1e-9) + beside;
    if (place == MC_GND) return 1 / (1 + y * c->r[ri]);
    return y / (y + w);                                      /* w at r = 0.5: 1 / R and CH2's input */
}

/* the error that the part just read (at frequency f) would be shown with, at
 * frequency i and with resistor ri. v1: peak volts on CH1 */
static double expected(const mc_cal_t *c, const mc_part_t *p, int place, int ri, int f, int i, double v1, double probe)
{
    double q = MC_F[i] / MC_F[f], v[2] = { v1 / probe };
    int s[2] = { 0, 0 };
    mc_part_t o = *p;
    o.xs = p->xs * (p->xs > 0 ? q : 1 / q);
    o.az = hypot(o.rs, o.xs);
    cpx r = mc_r_of(c, o.rs + o.xs * I, place, ri, i, probe);
    v[1] = v[0] * cabs(r);
    for (int k = 0; k < 2; k++) while (s[k] < MC_MS - 1 && v[k] * MC_CODES > 96 * MC_VD[s[k]]) s[k]++;
    /* 5 uV: what stays of 0.4 mV of noise at the input in a few records */
    return mc_shown_unc(&o, mc_unc(c, r, 5e-6 / fmax(v[0], 1e-6), place, ri, i, s[0], s[1], probe, NULL));
}

/* what makes the reading clearly better: another frequency (coils and
 * capacitors), or another resistor. The present ones if nothing does */
int mc_best_f(const mc_cal_t *c, const mc_part_t *p, int place, int ri, int f, double v1, double probe)
{
    int best = f;
    double least = expected(c, p, place, ri, f, f, v1, probe) / 1.5;
    if (p->fn != MF_L && p->fn != MF_C) return f;
    for (int i = 0; i < MC_NF; i++) {
        double e = expected(c, p, place, ri, f, i, v1, probe);
        if (e < least) { least = e; best = i; }
    }
    return best;
}

int mc_best_r(const mc_cal_t *c, const mc_part_t *p, int place, int ri, int f, double v1, double probe)
{
    int best = ri;
    double least = expected(c, p, place, ri, f, f, v1, probe) / 1.5;
    for (int i = 0; i < MC_NR; i++) {
        double e = expected(c, p, place, i, f, f, v1, probe);
        if (e < least) { least = e; best = i; }
    }
    return best;
}

/* A part takes power, it never gives any: its resistance is not below 0 by
 * more than the error. It is where the signals do not come from this circuit:
 * CH1 and CH2 swapped (r is then 1 / r, and Z reads -(Z + R) to ground and
 * -Z R / (Z + R) at CH1), or something else feeds a channel. With an error
 * of half the reading or more nothing can be said (0). */
int mc_impossible(cpx z, double unc)
{
    return creal(z) < -(0.02 + 2 * unc) * cabs(z);
}

/* ============================================================== texts */
void mc_fmt(double v, int dig, int lo, int hi, char num[16], char pre[4])
{
    static const char *const P[] = { "p", "n", "\xc2\xb5", "m", "", "k", "M" };
    double a = fabs(v);
    if (!isfinite(v)) { strcpy(num, "\xe2\x80\x94"); pre[0] = 0; return; }
    int e = lo;
    /* (rounded first: 999.96 with 4 digits is 1.000 of the next prefix) */
    while (e < hi && a * pow(10, -e) >= 1000 - 0.5 * pow(10, 3 - dig)) e += 3;
    double m = v * pow(10, -e), am = fabs(m);
    int d = dig - (am >= 999.95 ? 4 : am >= 99.995 ? 3 : am >= 9.9995 ? 2 : 1);
    if (d < 0) d = 0;
    snprintf(num, 16, "%.*f", d, m);
    if (!strpbrk(num, "123456789") && num[0] == '-') memmove(num, num + 1, strlen(num));
    snprintf(pre, 4, "%s", P[(e + 12) / 3]);
}

void mc_fmt_volts(double v, double vdiv, char num[16], char unit[4])
{
    double lsb = vdiv / MC_CODES / 60;                   /* volts of the last digit, at least */
    int mv = vdiv < 0.1;
    if (mv) { v *= 1000; lsb *= 1000; }
    int d = 0;
    while (d < 4 && pow(10, -d) > lsb * 3) d++;
    snprintf(num, 16, "%.*f", d, v);
    if (!strpbrk(num, "123456789") && num[0] == '-') memmove(num, num + 1, strlen(num));
    strcpy(unit, mv ? "mV" : "V");
}
