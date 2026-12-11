/* jitter.c - the horizontal jitter of triggered records, for
 * `dsomod segments jitter` (seg.c; docs/TRIGGER.md#horizontal-jitter).
 *
 * The FPGA places the trigger to the sample, and phoenix draws each record
 * from that sample. If nothing places it closer, the same edge lands up to
 * a sample left or right from one record to the next. Measured here: in
 * each record, where the trace crosses a level near the trigger point, to a
 * fraction of a sample (a straight line between the two samples around the
 * crossing). The spread of that place over many records is the jitter as
 * the screen shows it: the scope's, plus the signal's own, plus a little
 * from the 8-bit samples and the noise.
 *
 * No I/O here, so tests/seg/jitter_test.c can check it on the host. */
#include "jitter.h"
#include <math.h>

int jit_level(const int8_t *x, size_t n, double *level, int *span)
{
    if (!n) return -1;
    int lo = 127, hi = -128;
    for (size_t i = 0; i < n; i++) {
        if (x[i] < lo) lo = x[i];
        if (x[i] > hi) hi = x[i];
    }
    *level = (lo + hi) / 2.0;
    *span = hi - lo;
    return 0;
}

int jit_cross(const int8_t *x, size_t n, double level, double at, int fall, double win, double *t)
{
    double best = 0, bd = -1;
    for (size_t i = 0; i + 1 < n; i++) {
        double a = x[i], b = x[i + 1];
        if (fall ? !(a > level && b <= level) : !(a < level && b >= level)) continue;
        double c = (double)i + (level - a) / (b - a);
        double d = fabs(c - at);
        if (bd < 0 || d < bd) { bd = d; best = c; }
    }
    if (bd < 0 || bd > win) return -1;
    *t = best;
    return 0;
}

void jit_stats(const double *v, int n, double *mean, double *sd, double *pp)
{
    double s = 0, lo = 0, hi = 0;
    for (int i = 0; i < n; i++) {
        s += v[i];
        if (!i || v[i] < lo) lo = v[i];
        if (!i || v[i] > hi) hi = v[i];
    }
    double m = n ? s / n : 0, q = 0;
    for (int i = 0; i < n; i++) q += (v[i] - m) * (v[i] - m);
    *mean = m;
    *sd = n > 1 ? sqrt(q / (n - 1)) : 0;
    *pp = hi - lo;
}
