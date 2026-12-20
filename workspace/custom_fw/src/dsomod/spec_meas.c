/* spec_meas.c - measurements on a spectrum (spec_meas.h). Pure C; checked
 * against NumPy by tests/spectrum. */
#include "spec_meas.h"
#include "sfft.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

double spm_bin(const spm_t *s, double f) { return (f - s->f0) / s->df; }

static double db(double v) { return v > 1e-300 ? 10 * log10(v) : -3000; }

/* the bins of [fa, fb] inside the valid range; 0 if none */
static int krange(const spm_t *s, double fa, double fb, int *ka, int *kb)
{
    if (fa < s->fmin) fa = s->fmin;
    if (fb > s->fmax) fb = s->fmax;
    int a = (int)ceil(spm_bin(s, fa) - 1e-9), b = (int)floor(spm_bin(s, fb) + 1e-9);
    if (a < 0) a = 0;
    if (b > s->nbins - 1) b = s->nbins - 1;
    *ka = a; *kb = b;
    return a <= b;
}

void spm_peak_at(const spm_t *s, int k, spm_peak_t *pk)
{
    pk->k = k;
    pk->f = spm_freq(s, k);
    pk->p = s->p[k];
    int h = s->ip && s->ip->step ? s->ip->step : 1;
    double l, m, r, top, d;
    /* with zero padding the highest bin may be off the middle of a flat top:
     * the noise picks it. Go towards the middle until it is within reach. */
    for (int it = 0; ; it++) {
        if (k < h || k >= s->nbins - h || s->p[k] <= 0) return;
        l = db(s->p[k - h]); m = db(s->p[k]); r = db(s->p[k + h]);
        if (l > m || r > m) return;
        d = sfft_parabolic(l, m, r, &top);
        if (h < 2 || fabs(d) < 0.4 || it > 3) break;
        k += d > 0 ? (h + 1) / 3 : -((h + 1) / 3);
    }
    d = sw_interp(s->ip, d, &top);
    pk->f = spm_freq(s, k + d);
    pk->p = pow(10, top / 10);
}

int spm_extreme(const spm_t *s, double fa, double fb, int dir, spm_peak_t *pk)
{
    int a, b;
    if (!krange(s, fa, fb, &a, &b)) return -1;
    int best = a;
    for (int k = a + 1; k <= b; k++)
        if (dir >= 0 ? s->p[k] > s->p[best] : s->p[k] < s->p[best]) best = k;
    if (dir >= 0) spm_peak_at(s, best, pk);
    else { pk->k = best; pk->f = spm_freq(s, best); pk->p = s->p[best]; }
    return 0;
}

/* a local maximum at least thresh that falls by the excursion on both
 * sides before anything higher. The sides are looked at beyond the range
 * asked for too: the slope of a signal outside it is no peak, and a signal
 * next to the range's end is one */
static int is_peak(const spm_t *s, int k, double thresh, double fall)
{
    const float *p = s->p;
    int j, last = s->nbins - 1;
    double v = p[k], need = v * fall, mn = v;
    if (v < thresh || v <= 0) return 0;
    if (k > 0 && p[k - 1] > v) return 0;
    if (k < last && p[k + 1] >= v) return 0;
    for (j = k - 1; j >= 0 && p[j] <= v && mn > need; j--) if (p[j] < mn) mn = p[j];
    if (mn > need && k > 0) return 0;
    mn = v;
    for (j = k + 1; j <= last && p[j] <= v && mn > need; j++) if (p[j] < mn) mn = p[j];
    if (mn > need && k < last) return 0;
    return 1;
}

int spm_peaks(const spm_t *s, double fa, double fb, double thresh, double exc_db, spm_peak_t *out, int max)
{
    int a, b, n = 0;
    if (max <= 0 || !krange(s, fa, fb, &a, &b)) return 0;
    double fall = pow(10, -exc_db / 10);
    for (int k = a; k <= b; k++) {
        if (!is_peak(s, k, thresh, fall)) continue;
        if (n == max && s->p[k] <= out[n - 1].p) continue;
        spm_peak_t pk;
        spm_peak_at(s, k, &pk);
        int i = n < max ? n++ : n - 1;
        while (i > 0 && out[i - 1].p < pk.p) { out[i] = out[i - 1]; i--; }
        out[i] = pk;
    }
    return n;
}

int spm_next_peak(const spm_t *s, double f, int dir, double thresh, double exc_db, spm_peak_t *pk)
{
    int a, b;
    if (!krange(s, s->fmin, s->fmax, &a, &b)) return -1;
    double fall = pow(10, -exc_db / 10);
    int k = (int)floor(spm_bin(s, f) + 0.5) + (dir < 0 ? -1 : 1);
    for (; k >= a && k <= b; k += dir < 0 ? -1 : 1)
        if (is_peak(s, k, thresh, fall)) { spm_peak_at(s, k, pk); return 0; }
    return -1;
}

double spm_band_power(const spm_t *s, double fa, double fb)
{
    if (fa < s->fmin) fa = s->fmin;
    if (fb > s->fmax) fb = s->fmax;
    if (fb <= fa) return 0;
    double ba = spm_bin(s, fa), bb = spm_bin(s, fb), sum = 0;
    if (ba < -0.5) ba = -0.5;
    if (bb > s->nbins - 0.5) bb = s->nbins - 0.5;
    int ka = (int)floor(ba + 0.5), kb = (int)floor(bb + 0.5);
    if (kb > s->nbins - 1) kb = s->nbins - 1;
    for (int k = ka; k <= kb; k++) {
        double lo = k - 0.5 > ba ? k - 0.5 : ba, hi = k + 0.5 < bb ? k + 0.5 : bb;
        if (hi > lo) sum += s->p[k] * (hi - lo);
    }
    return sum / s->enbw;
}

/* t[k] as if t were sorted; what is before it is not higher. Powers as the
 * integers their bits make: for numbers >= 0 that is the same order, and to
 * compare two floats is a call without an FPU. Sorting 8000 bins for their
 * median took longer than their FFT */
static int32_t select_k(int32_t *t, int n, int k)
{
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        int32_t a = t[lo], b = t[lo + (hi - lo) / 2], c = t[hi];
        int32_t piv = a < b ? b < c ? b : a < c ? c : a : a < c ? a : b < c ? c : b;
        int i = lo, j = hi;
        while (i <= j) {
            while (t[i] < piv) i++;
            while (t[j] > piv) j--;
            if (i > j) break;
            int32_t x = t[i];
            t[i++] = t[j];
            t[j--] = x;
        }
        if (k <= j) hi = j;
        else if (k >= i) lo = i;
        else break;
    }
    return t[k];
}

static float bits_f(int32_t i) { float f; memcpy(&f, &i, sizeof f); return f; }

/* where the part q (0 .. 1) of n powers is not higher; q = 0.5 and n even:
 * the mean of the two in the middle; < 0: no memory */
double spm_quantile(const float *p, int n, double q)
{
    int32_t *t = n > 0 ? malloc((size_t)n * sizeof *t) : NULL;
    if (!t) return -1;
    memcpy(t, p, (size_t)n * sizeof *t);
    int k = (int)(q * n), half = q == 0.5 && !(n & 1);
    if (k > n - 1) k = n - 1;
    double v = bits_f(select_k(t, n, k));
    if (half) {
        int32_t below = t[0];
        for (int i = 1; i < k; i++) if (t[i] > below) below = t[i];
        v = 0.5 * (v + bits_f(below));
    }
    free(t);
    return v;
}

double spm_floor(const spm_t *s, double fa, double fb)
{
    int a, b;
    if (!krange(s, fa, fb, &a, &b)) return 0;
    double med = spm_quantile(s->p + a, b - a + 1, 0.5);
    if (med < 0) return 0;
    /* a bin of Gaussian noise: power ~ mean * chi^2(2K) / 2K for K averaged
     * spectra; its median over its mean: ln 2 for K = 1, else about
     * (1 - 1 / 9K)^3 (Wilson-Hilferty) */
    int K = s->avg < 1 ? 1 : s->avg;
    double r = K == 1 ? log(2.0) : pow(1 - 1.0 / (9.0 * K), 3);
    return med / r;
}

int spm_chp(const spm_t *s, double fc, double bw, spm_chp_t *r)
{
    if (!(bw > 0)) return -1;
    r->lo = fc - bw / 2; r->hi = fc + bw / 2;
    if (r->lo < s->fmin - 1e-9 || r->hi > s->fmax + 1e-9) return -1;
    r->power = spm_band_power(s, r->lo, r->hi);
    r->psd = r->power / bw;
    return 0;
}

int spm_obw(const spm_t *s, double fa, double fb, double pct, spm_obw_t *r)
{
    int a, b;
    if (!(pct > 0 && pct < 100) || !krange(s, fa, fb, &a, &b)) return -1;
    double tot = 0;
    for (int k = a; k <= b; k++) tot += s->p[k];
    if (!(tot > 0)) return -1;
    double t_lo = tot * (1 - pct / 100) / 2, t_hi = tot * (1 + pct / 100) / 2, c = 0, lo = a, hi = b;
    int got_lo = 0;
    for (int k = a; k <= b; k++) {
        double v = s->p[k];
        if (!got_lo && c + v >= t_lo) { lo = k - 0.5 + (v > 0 ? (t_lo - c) / v : 0); got_lo = 1; }
        if (c + v >= t_hi) { hi = k - 0.5 + (v > 0 ? (t_hi - c) / v : 0); break; }
        c += v;
    }
    r->lo = spm_freq(s, lo);
    r->hi = spm_freq(s, hi);
    r->bw = r->hi - r->lo;
    r->centre = (r->lo + r->hi) / 2;
    r->total = tot / s->enbw;
    return 0;
}

/* the largest bin within +-w bins of bin c (inside the valid range); -1 none */
static int local_max(const spm_t *s, double c, int w)
{
    int a, b;
    if (!krange(s, spm_freq(s, c - w), spm_freq(s, c + w), &a, &b)) return -1;
    int best = a;
    for (int k = a + 1; k <= b; k++) if (s->p[k] > s->p[best]) best = k;
    return best;
}

int spm_xdb(const spm_t *s, double f, double xdb, double *lo, double *hi)
{
    int k0 = local_max(s, spm_bin(s, f), s->lobe > 1 ? s->lobe : 1), a, b;
    if (k0 < 0 || !krange(s, s->fmin, s->fmax, &a, &b)) return -1;
    spm_peak_t pk;
    spm_peak_at(s, k0, &pk);
    double t = db(pk.p) - xdb;
    int j = k0;
    while (j >= a && db(s->p[j]) > t) j--;
    if (j < a) return -1;
    double dl = db(s->p[j]), dr = db(s->p[j + 1]);
    *lo = spm_freq(s, j + (dr > dl ? (t - dl) / (dr - dl) : 0));
    j = k0;
    while (j <= b && db(s->p[j]) > t) j++;
    if (j > b) return -1;
    dl = db(s->p[j - 1]); dr = db(s->p[j]);
    *hi = spm_freq(s, j - 1 + (dl > dr ? (dl - t) / (dl - dr) : 0));
    return 0;
}

static double chan(const spm_t *s, double fc, double bw)
{
    double a = fc - bw / 2, b = fc + bw / 2;
    if (a < s->fmin - 1e-9 || b > s->fmax + 1e-9) return -1;
    return spm_band_power(s, a, b);
}

int spm_acpr(const spm_t *s, double fc, double bw_main, double spacing, double bw_adj, spm_acpr_t *r)
{
    if (!(bw_main > 0 && bw_adj > 0 && spacing > 0)) return -1;
    r->main = chan(s, fc, bw_main);
    if (r->main < 0) return -1;
    for (int i = 0; i < 3; i++) {
        r->lo[i] = chan(s, fc - (i + 1) * spacing, bw_adj);
        r->hi[i] = chan(s, fc + (i + 1) * spacing, bw_adj);
    }
    return 0;
}

/* a tone's power: the lobe around the largest bin near bin c */
static double tone(const spm_t *s, double c, int search, int *kpk)
{
    int k = local_max(s, c, search);
    if (k < 0) return -1;
    if (kpk) *kpk = k;
    return spm_band_power(s, spm_freq(s, k - s->lobe - 0.5), spm_freq(s, k + s->lobe + 0.5));
}

/* the first bin above the DC lobe */
static double dc_edge(const spm_t *s)
{
    double e = s->f0 <= 0 ? (s->lobe + 0.5) * s->df : s->fmin;   /* (below 0: a band around 0 Hz) */
    return e > s->fmin ? e : s->fmin;
}

/* ---------------------------------------------------------------- the fundamental */
#define FUN_MAX 32

/* how far from h times the fundamental a peak may be and still be its
 * harmonic: what reading a peak's place can be off, and h times what the
 * fundamental can be (known to unc bins) */
static double near_h(double df, double h, double unc) { return df * (0.7 + 3.5 * h * unc); }

/* as far as harmonics are counted that the sampling has folded: the 100th of
 * a square wave is 40 dB down */
#define FOLD_H 100

/* is there a multiple of f above fs / 2 that the sampling puts at p? */
static int folded(const spm_t *s, double f, double p, double unc)
{
    double hmax = fmin(s->f_top / f, FOLD_H);
    for (int m = 1; m * s->fs - p <= hmax * f; m++)
        for (int d = -1; d <= 1; d += 2) {
            double at = m * s->fs + d * p, h = floor(at / f + 0.5), tol = near_h(s->df, h, unc);
            if (h >= 2 && h <= hmax && fabs(at - h * f) <= (tol > 0.15 * f ? 0.15 * f : tol)) return 1;
        }
    return 0;
}

/* which part of [lo, hi] the multiples of f above fs / 2 can be seen in
 * (0..1; 1 from the half on): how far a peak at one of them is chance. Where
 * f and the rate have a common measure they all share a few places, however
 * many they are (10 MHz at 25 MSa/s: 5 and 10 MHz) */
static double fold_cover(double df, double fs, double f_top, double f, double unc, double lo, double hi)
{
    enum { CELLS = 2048 };
    uint8_t on[CELLS] = { 0 };
    double k0 = floor(fs / 2 / f) + 1, k1 = fmin(floor(f_top / f), FOLD_H), per = CELLS / (hi - lo);
    int used = 0;
    if (k1 < k0 || hi <= lo) return 0;
    for (double k = k0; k <= k1; k++) {
        double at = fmod(k * f, fs), tol = near_h(df, k, unc);
        if (at > fs / 2) at = fs - at;
        if (at + tol < lo || at - tol > hi) continue;
        int a = (int)floor((at - tol - lo) * per), b = (int)floor((at + tol - lo) * per);
        if (a < 0) a = 0;
        if (b > CELLS - 1) b = CELLS - 1;
        for (; a <= b; a++) used += !on[a], on[a] = 1;
        if (used > CELLS / 2) return 1;
    }
    return used / (double)CELLS;
}

/* how well f (peak i) explains the peaks pk[0..n), sorted by frequency: each
 * counts with its dB over the threshold, for f when it sits on a multiple,
 * against it when not. A multiple above fs / 2 is seen where the sampling
 * folds it to: with 10 MHz at 125 MSa/s that is every 5 MHz, and without this
 * 5 MHz would explain all that 10 MHz does not. Multiples that should be
 * there and are not count against it as well: a spur at f / 2 explains
 * everything f does, and misses every odd one. cnt: the counter's. The frequency is followed up from peak to peak (least
 * squares over the multiples), so the tenth is looked for within a bin too.
 * need: less than this is of no interest (the folded ones take long) */
static double explain(const spm_t *s, const spm_peak_t *pk, const double *w, int n, int i, double cnt, double need, double *f1, int *hits)
{
    double f = pk[i].f, shh = 1, shf = f, sum = w[i], high = pk[i].p, rest = 0;
    int got = 1, top = 1, off[FUN_MAX], noff = 0;
    unsigned char has[65] = { 0 };
    for (int j = 0; j < n; j++) {
        if (j == i) continue;
        double r = pk[j].f / f, h = floor(r + 0.5), tol = near_h(s->df, h, 0.1 / sqrt(shh));
        if (tol > 0.15 * f) tol = 0.15 * f;              /* a few bins apart only: less than that tells nothing */
        int on = h >= 2 && fabs(pk[j].f - h * f) <= tol;
        if (!on) { off[noff++] = j; rest += w[j]; continue; }
        sum += w[j];
        got++;
        if (pk[j].p > high) high = pk[j].p;
        if (h <= 64) has[(int)h] = 1;
        if (h > top) top = h > 64 ? 64 : (int)h;
        shh += h * h; shf += h * pk[j].f;
        f = shf / shh;
    }
    *f1 = fabs(f - pk[i].f) < 0.5 * s->df ? f : pk[i].f;
    *hits = got;
    int miss = 0;
    for (int h = 2; h < top; h++) miss += !has[h];
    sum -= 6.0 * (miss > 12 ? 12 : miss);
    if (sum + rest <= need) return need;
    /* folded ones are weaker than what they are harmonics of, unless several
     * meet at one place. Where they could be in a good part of the range, one
     * of them says nothing. The counter knows the frequency better than the
     * peaks do when few of them are below fs / 2 */
    double unc = 0.1 / sqrt(shh), cu = (2 + 5e-6 * cnt) / s->df;
    if (cnt > 0 && fabs(f - cnt) < (unc + cu) * 3 * s->df) { high *= 4; if (cu < unc) { f = cnt; unc = cu; } }
    double c = noff && s->fs > 0 ? fold_cover(s->df, s->fs, s->f_top, f, unc, s->fmin, s->fmax) : 1;
    double worth = c < 0.25 ? 1 : c < 0.5 ? 3 - 8 * c : -1;
    for (int k = 0; k < noff; k++) {
        const spm_peak_t *q = &pk[off[k]];
        sum += worth > -1 && q->p < high && folded(s, f, q->f, unc) ? worth * w[off[k]] : -w[off[k]];
    }
    return sum;
}

static int cmp_pkf(const void *a, const void *b)
{
    double x = ((const spm_peak_t *)a)->f, y = ((const spm_peak_t *)b)->f;
    return x < y ? -1 : x > y;
}

int spm_fundamental(const spm_t *s, double last, double cnt, spm_peak_t *f1)
{
    double lo = dc_edge(s);
    spm_peak_t top, pk[FUN_MAX];
    double w[FUN_MAX];
    if (spm_extreme(s, lo, s->fmax, 1, &top)) return 0;
    double fl = spm_floor(s, lo, s->fmax);
    if (!(top.p > 20 * fl)) return 0;
    /* peaks 13 dB over the noise, and not more than 60 dB below the highest */
    double th = 20 * fl > top.p * 1e-6 ? 20 * fl : top.p * 1e-6;
    int n = spm_peaks(s, lo, s->fmax, th, 6, pk, FUN_MAX);
    if (!n) return 0;
    qsort(pk, (size_t)n, sizeof *pk, cmp_pkf);
    for (int i = 0; i < n; i++) w[i] = db(pk[i].p / th) + 1;
    double best = -1e30, fb = 0, f;
    int ib = -1, nb = 0, c;
    unsigned char done[FUN_MAX] = { 0 };
    for (int j = 0; j < n; j++) {                        /* the strongest first: most others are soon out */
        int i = -1;
        for (int m = 0; m < n; m++) if (!done[m] && (i < 0 || pk[m].p > pk[i].p)) i = m;
        done[i] = 1;
        /* 25 dB below the highest: what leaks from inside a generator (25 MHz
         * beside its 100), not what the highest is a harmonic of */
        if (pk[i].p < top.p * 3.2e-3) break;
        /* between two that explain the same, the stronger */
        double less = 0.3 * db(top.p / pk[i].p), v = explain(s, pk, w, n, i, cnt, best + less - 30, &f, &c) - less;
        /* the same frequency from elsewhere. Both count, the counter more: an
         * answer that was wrong does not hold itself against it. (A signal
         * that crosses its level twice a period gives the counter two; its
         * odd harmonics weigh more than both.) */
        if (last > 0 && fabs(f - last) < 0.01 * last + s->df) v += 12;
        if (cnt > 0 && fabs(f - cnt) < 0.01 * cnt + s->df) v += 18;
        if (v > best) { best = v; ib = i; fb = f; nb = c; }
    }
    if (ib < 0) return 0;
    *f1 = pk[ib];
    f1->f = fb;
    return nb;
}

static int find_f1(const spm_t *s, double f1, double *out)
{
    if (f1 > 0) { *out = f1; return 0; }
    spm_peak_t pk;
    if (!spm_fundamental(s, 0, 0, &pk) && spm_extreme(s, dc_edge(s), s->fmax, 1, &pk)) return -1;
    *out = pk.f;
    return 0;
}

int spm_harmonics(const spm_t *s, double f1, int nh, spm_harm_t *r)
{
    memset(r, 0, sizeof *r);
    if (nh < 1) nh = 1;
    if (nh > SPM_MAXH) nh = SPM_MAXH;
    if (find_f1(s, f1, &f1)) return -1;
    int k1;
    double p1 = tone(s, spm_bin(s, f1), s->lobe, &k1);
    if (!(p1 > 0)) return -1;
    spm_peak_t pk;
    spm_peak_at(s, k1, &pk);
    f1 = pk.f;
    r->n = nh;
    double hsum = 0, fl = spm_floor(s, dc_edge(s), s->fmax), shh = 1, shf = f1;
    /* a harmonic has a peak of its own: 10 dB over the noise, where the ones
     * below it say (the frequency gets better with each) */
    for (int h = 1; h <= nh; h++) {
        double fh = h * (shf / shh);
        r->f[h] = fh;
        if (fh + (s->lobe + 0.5) * s->df > s->fmax) { r->valid[h] = 0; r->p[h] = -1; continue; }
        int kh = k1;
        r->p[h] = h == 1 ? p1 : tone(s, spm_bin(s, fh), s->lobe, &kh);
        r->valid[h] = r->p[h] >= 0;
        if (h > 1 && r->valid[h]) { hsum += r->p[h]; r->nvalid++; }
        r->found[h] = h == 1;
        if (h > 1 && r->valid[h] && s->p[kh] > 10 * fl && kh > 0 && kh < s->nbins - 1 && s->p[kh] >= s->p[kh - 1] && s->p[kh] >= s->p[kh + 1]) {
            spm_peak_at(s, kh, &pk);
            if (fabs(pk.f - fh) <= near_h(s->df, h, 0.1 / sqrt(shh))) {
                r->found[h] = 1;
                r->f[h] = pk.f;
                shh += (double)h * h; shf += h * pk.f;
            }
        }
        r->nfound += r->found[h];
    }
    r->p[1] = p1; r->valid[1] = 1;
    r->thd = hsum / p1;
    double tot = spm_band_power(s, dc_edge(s), s->fmax);
    r->thdn = (tot - p1) / p1;
    return 0;
}

int spm_multiples(const spm_t *s, double f1, double u, double fa, double fb, int hmax, spm_peak_t *pk, int *h, int max)
{
    double lo = dc_edge(s);
    if (!(f1 > 0)) return 0;
    if (fa > lo) lo = fa;
    if (fb > s->fmax) fb = s->fmax;
    double fl = spm_floor(s, lo, fb);
    /* each one found says the frequency better: least squares over them, the
     * first with the weight its uncertainty gives it */
    double sh = u > 0 ? pow(0.1 * s->df / u, 2) : 1e6, sf = sh * f1;
    int n = 0;
    for (int k = (int)ceil(lo / f1 - 1e-9); k <= hmax && k * f1 <= fb && n < max; k++) {
        if (k < 1) continue;
        double tol = near_h(s->df, k, 0.1 / sqrt(sh));
        f1 = sf / sh;
        if (tol > 0.3 * f1) break;                       /* no longer told apart */
        int b = local_max(s, spm_bin(s, k * f1), (int)ceil(tol / s->df));
        if (b < 1 || b >= s->nbins - 1 || !(s->p[b] > 10 * fl) || s->p[b] < s->p[b - 1] || s->p[b] < s->p[b + 1]) continue;
        spm_peak_at(s, b, &pk[n]);
        if (fabs(pk[n].f - k * f1) > tol) continue;
        sh += (double)k * k; sf += k * pk[n].f;
        h[n++] = k;
    }
    return n;
}

int spm_aliases(const spm_t *s, double f1, double u, double fs, double f_top, double fa, double fb, spm_peak_t *pk, int *h, int max)
{
    double lo = dc_edge(s);
    if (!(f1 > 0 && fs > 0)) return 0;
    if (fa > lo) lo = fa;
    if (fb > s->fmax) fb = s->fmax;
    if (fold_cover(s->df, fs, f_top, f1, u / s->df, lo, fb) > 0.25) return 0;
    double fl = spm_floor(s, lo, fb);
    int n = 0;
    for (int k = (int)floor(fs / 2 / f1) + 1; k <= FOLD_H && k * f1 <= f_top && n < max; k++) {
        double f = fmod(k * f1, fs), tol = near_h(s->df, k, u / s->df);
        if (f > fs / 2) f = fs - f;
        if (f < lo || f > fb) continue;
        int b = local_max(s, spm_bin(s, f), (int)ceil(tol / s->df));
        /* not where a harmonic of its own is */
        double near = fabs(f - f1 * floor(f / f1 + 0.5));
        if (near < 2 * tol && f > 0.5 * f1) continue;
        if (b < 1 || b >= s->nbins - 1 || !(s->p[b] > 10 * fl) || s->p[b] < s->p[b - 1] || s->p[b] < s->p[b + 1]) continue;
        spm_peak_at(s, b, &pk[n]);
        if (fabs(pk[n].f - f) > tol) continue;
        h[n++] = k;
    }
    return n;
}

int spm_noise(const spm_t *s, double f_sig, spm_noise_t *r)
{
    memset(r, 0, sizeof *r);
    if (find_f1(s, f_sig, &f_sig)) return -1;
    int ksig;
    double sig = tone(s, spm_bin(s, f_sig), s->lobe, &ksig);
    if (!(sig > 0)) return -1;
    spm_peak_t pk;
    spm_peak_at(s, ksig, &pk);
    r->f_sig = pk.f;
    r->sig = sig;
    int a, b;
    if (!krange(s, dc_edge(s), s->fmax, &a, &b)) return -1;
    /* mark the signal's and the harmonics' bins */
    unsigned char *ex = calloc((size_t)s->nbins, 1);
    if (!ex) return -1;
    int L = s->lobe;
    for (int k = ksig - L; k <= ksig + L; k++) if (k >= 0 && k < s->nbins) ex[k] = 1;
    double dist = 0;
    for (int h = 2; h <= 6; h++) {
        double fh = h * pk.f;
        if (fh + (L + 0.5) * s->df > s->fmax) break;
        int kh;
        double ph = tone(s, spm_bin(s, fh), L, &kh);
        if (ph < 0) break;
        dist += ph;
        for (int k = kh - L; k <= kh + L; k++) if (k >= 0 && k < s->nbins) ex[k] = 1;
    }
    double nsum = 0;
    int used = 0, all = b - a + 1, kspur = -1;
    for (int k = a; k <= b; k++) {
        if (k >= ksig - L && k <= ksig + L) continue;
        if (kspur < 0 || s->p[k] > s->p[kspur]) kspur = k;
        if (ex[k]) continue;
        nsum += s->p[k]; used++;
    }
    free(ex);
    if (!used) return -1;
    r->noise = nsum / s->enbw * all / used;
    r->dist = dist;
    r->snr = db(sig / r->noise);
    r->sinad = db(sig / (r->noise + dist));
    r->thd = dist > 0 ? db(dist / sig) : -300;
    if (kspur >= 0) {
        spm_peak_t sp;
        spm_peak_at(s, kspur, &sp);
        r->sfdr = db(pk.p / sp.p);
        r->f_spur = sp.f;
    }
    r->enob = (r->sinad - 1.76) / 6.02;
    r->floor_psd = spm_floor(s, dc_edge(s), s->fmax) / (s->enbw * s->df);
    return 0;
}

static double product(const spm_t *s, double f)
{
    double L = s->lobe + 0.5;
    if (f - L * s->df < dc_edge(s) || f + L * s->df > s->fmax) return -1;
    return tone(s, spm_bin(s, f), s->lobe, NULL);
}

int spm_imd(const spm_t *s, double f1, double f2, spm_imd_t *r)
{
    memset(r, 0, sizeof *r);
    if (f1 <= 0 || f2 <= 0) {
        spm_peak_t pk[2];
        if (spm_peaks(s, dc_edge(s), s->fmax, 0, 6, pk, 2) < 2) return -1;
        f1 = pk[0].f; f2 = pk[1].f;
    }
    if (f1 > f2) { double t = f1; f1 = f2; f2 = t; }
    int k1, k2;
    r->p1 = tone(s, spm_bin(s, f1), s->lobe, &k1);
    r->p2 = tone(s, spm_bin(s, f2), s->lobe, &k2);
    if (!(r->p1 > 0 && r->p2 > 0) || k1 == k2) return -1;
    spm_peak_t a, b;
    spm_peak_at(s, k1, &a); spm_peak_at(s, k2, &b);
    r->f1 = a.f; r->f2 = b.f;
    r->f3l = 2 * r->f1 - r->f2; r->f3h = 2 * r->f2 - r->f1;
    r->f2d = r->f2 - r->f1; r->f2s = r->f1 + r->f2;
    r->p3l = product(s, r->f3l); r->p3h = product(s, r->f3h);
    r->p2d = product(s, r->f2d); r->p2s = product(s, r->f2s);
    double pt = sqrt(r->p1 * r->p2);
    double p3 = r->p3l > r->p3h ? r->p3l : r->p3h, p2 = r->p2d > r->p2s ? r->p2d : r->p2s;
    r->imd3_dbc = p3 > 0 ? db(p3 / pt) : -300;
    r->imd2_dbc = p2 > 0 ? db(p2 / pt) : -300;
    r->oip3_v2 = p3 > 0 ? pt * sqrt(pt / p3) : 0;
    return 0;
}

int spm_phase_noise(const spm_t *s, double fc, const double *offs, int n, double *out)
{
    int kc;
    double pc = tone(s, spm_bin(s, fc), s->lobe, &kc);
    if (!(pc > 0)) return -1;
    spm_peak_t pk;
    spm_peak_at(s, kc, &pk);
    int K = s->avg < 1 ? 1 : s->avg, cnt = 0;
    double r = K == 1 ? log(2.0) : pow(1 - 1.0 / (9.0 * K), 3);
    for (int i = 0; i < n; i++) {
        out[i] = NAN;
        double o = offs[i];
        if (o < (s->lobe + 1) * s->df) continue;          /* inside the carrier's lobe */
        double f = pk.f + o;
        if (f > s->fmax) continue;
        int w = (int)(0.1 * o / s->df);
        if (w < 2) w = 2;
        double c = spm_bin(s, f);
        int a, b;
        if (!krange(s, spm_freq(s, c - w), spm_freq(s, c + w), &a, &b)) continue;
        double med = spm_quantile(s->p + a, b - a + 1, 0.5);
        if (med < 0) return -1;
        out[i] = db(med / r / (s->enbw * s->df) / pc);
        cnt++;
    }
    return cnt;
}

/* ---------------------------------------------------------------- units */
const char *const SU_NAMES[SU_N] = { "dBm", "dBV", "dBmV", "dBuV", "dBFS", "Vrms", "W" };

double spu_from_v2(int unit, double v2, double r, double fs2)
{
    double l = v2 > 1e-30 ? 10 * log10(v2) : -300;
    switch (unit) {
    case SU_DBM: return v2 > 1e-30 ? l - 10 * log10(r > 0 ? r : 50) + 30 : -300;
    case SU_DBV: return l;
    case SU_DBMV: return v2 > 1e-30 ? l + 60 : -300;
    case SU_DBUV: return v2 > 1e-30 ? l + 120 : -300;
    case SU_DBFS: return v2 > 1e-30 && fs2 > 0 ? l - 10 * log10(fs2) : -300;
    case SU_VRMS: return v2 > 0 ? sqrt(v2) : 0;
    case SU_WATT: return v2 / (r > 0 ? r : 50);
    }
    return l;
}

double spu_to_v2(int unit, double v, double r, double fs2)
{
    switch (unit) {
    case SU_DBM: return pow(10, (v - 30) / 10) * (r > 0 ? r : 50);
    case SU_DBV: return pow(10, v / 10);
    case SU_DBMV: return pow(10, (v - 60) / 10);
    case SU_DBUV: return pow(10, (v - 120) / 10);
    case SU_DBFS: return pow(10, v / 10) * fs2;
    case SU_VRMS: return v * v;
    case SU_WATT: return v * (r > 0 ? r : 50);
    }
    return 0;
}

const char *spu_text(char *b, size_t n, int unit, double L, int dec, int per_hz)
{
    const char *u = per_hz && unit == SU_VRMS ? "V/rtHz" : SU_NAMES[unit], *hz = per_hz && unit != SU_VRMS ? "/Hz" : "";
    if (spu_is_log(unit)) { snprintf(b, n, "%.*f %s%s", dec, L, u, hz); return b; }
    static const char *const P[] = { "f", "p", "n", "u", "m", "" };
    int k = 5;
    double a = fabs(L);
    while (k > 0 && a > 0 && a < 0.9995) { a *= 1000; k--; }
    snprintf(b, n, "%.4g %s%s%s", copysign(a, L), P[k], u, hz);
    return b;
}

/* ---------------------------------------------------------------- classes */
const char *const SPC_NAMES[SPC_N] = {
    "signal", "probable", "alias", "alias?", "harmonic", "interleave", "internal",
};

double spm_fold(double f, double fs)
{
    if (!(fs > 0)) return f;
    double r = fmod(fabs(f), fs);
    return r > fs / 2 ? fs - r : r;
}

/* the peak of b within tol of f whose level is closest to p */
static const spm_peak_t *near(const spm_peak_t *b, int nb, double f, double tol, double p)
{
    const spm_peak_t *best = NULL;
    for (int j = 0; j < nb; j++)
        if (fabs(b[j].f - f) <= tol && (!best || fabs(db(b[j].p / p)) < fabs(db(best->p / p)))) best = &b[j];
    return best;
}

void spm_classify(const spm_ccfg_t *c, const spm_peak_t *a, int na, const spm_peak_t *b, int nb, spm_class_t *out)
{
    double ltol = c->level_tol_db > 0 ? c->level_tol_db : 3;
    for (int i = 0; i < na; i++) {
        spm_class_t *o = &out[i];
        memset(o, 0, sizeof *o);
        o->f = a[i].f; o->p = a[i].p;
        if (c->clipped) o->flags |= SPF_CLIPPED;
        if (c->f_nominal > 0 && o->f > c->f_nominal) o->flags |= SPF_EXTENDED;
        if (c->f_cal > 0 && o->f > c->f_cal) o->flags |= SPF_UNCAL;
        int internal = 0;
        for (int j = 0; j < c->n_spur; j++) if (fabs(c->spur_map[j] - o->f) <= c->tol) internal = 1;
        if (internal) { o->cls = SPC_INTERNAL; continue; }
        o->cls = SPC_PROBABLE;
        if (c->fs_b > 0 && b) {
            const spm_peak_t *m = near(b, nb, o->f, c->tol, o->p);
            if (m && fabs(db(m->p / o->p)) <= ltol) o->cls = SPC_SIGNAL;
            else {
                o->cls = SPC_ALIAS_POSSIBLE;
                /* inputs that land on f at fs_a: k fs_a +- f */
                for (int k = 1; k * c->fs_a - o->f <= c->f_limit && o->cls != SPC_ALIAS; k++) {
                    for (int sgn = -1; sgn <= 1; sgn += 2) {
                        double F = k * c->fs_a + sgn * o->f;
                        if (F <= c->fs_a / 2 || F > c->f_limit) continue;
                        const spm_peak_t *mb = near(b, nb, spm_fold(F, c->fs_b), c->tol * (k + 1), o->p);
                        if (mb && fabs(db(mb->p / o->p)) <= ltol) { o->cls = SPC_ALIAS; o->f_true = F; break; }
                    }
                }
            }
        }
        if (o->cls == SPC_ALIAS) continue;
        /* interleaving products of a much stronger peak (20 dB) */
        for (int j = 0; j < na && o->cls != SPC_INTERLEAVE; j++) {
            if (j == i || !(a[j].p > o->p * 100)) continue;
            double cand[3] = { c->fs_a / 2 - a[j].f, c->fs_a / 4 - a[j].f, c->fs_a / 4 + a[j].f };
            for (int q = 0; q < 3; q++)
                if (fabs(spm_fold(cand[q], c->fs_a) - o->f) <= c->tol) { o->cls = SPC_INTERLEAVE; break; }
        }
        if (o->cls == SPC_INTERLEAVE) continue;
        /* harmonics of a stronger peak (3 dB), folded at fs_a */
        for (int j = 0; j < na && o->cls != SPC_HARMONIC; j++) {
            if (j == i || !(a[j].p > o->p * 2) || a[j].f <= c->tol) continue;
            for (int k = 2; k <= 10; k++)
                if (fabs(spm_fold(k * a[j].f, c->fs_a) - o->f) <= c->tol * k) { o->cls = SPC_HARMONIC; o->harm = k; break; }
        }
    }
}
