/* palign.h - where the trace crosses the trigger level, to a fraction of a
 * sample: the arithmetic (docs/TRIGGER.md#between-the-samples).
 *
 * Used by nograb.so (palign.c) and by the host test (tests/align). Plain C,
 * no allocation.
 *
 * The FPGA starts a record at a whole sample and keeps the 8 samples around
 * the trigger (R 0x00): the crossing is between the 4th and the 5th. The
 * place is given from the 4th, in 1/400 of a sample: the steps of
 * libanolis's table of weights, which draws the points between the samples.
 * That table is used here too (l, r: 8 weights for each step, 65536 = 1; the
 * first 4 count), so the trace that is drawn crosses the level exactly
 * there.
 *
 * The table in libanolis is wrong by up to 3.3 % of a 50 MHz sine's height and
 * 4 % at 150 MHz, differently for each step. al_weights() makes a better one
 * of the same size: 0.2 % and 0.4 %. But 8 samples are not enough above 0.3 of the
 * sample rate: 10 % at 180 MHz and 500 MSa/s. So the records are drawn and moved with
 * 16 (al_wide_weights, al_draw, al_shift): 0.2 % up to 190 MHz. For the trigger there are
 * only the 8 samples; there it makes 0.03 ns at 180 MHz.
 */
#ifndef PALIGN_H
#define PALIGN_H
#include <stdint.h>
#include <string.h>

#define AL_ONE  400                    /* one sample */
#define AL_NONE (-100000)
#define AL_MAX  4096                   /* points in a record on its way to the screen */
typedef int32_t al_w_t[8];
#define AL_SIDE 8                      /* samples to each side for the records */
typedef int32_t al_wide_t[2 * AL_SIDE];        /* x[-7] to x[8] */

/* sinc under a Kaiser window, h samples to each side. Between two samples all
 * the sincs have the same sine, up to the sign; it goes when the sum is made 1.
 * So only 1 / x and the window are left, a series in (beta / 2)^2 (1 - (x/h)^2).
 * half: beta / 2 */
static float al_w(float x, float h, float half)
{
    float q = half * half * (1 - x * x / (h * h)), t = 1, s = 1;
    for (int n = 1; n < 14; n++) { t *= q / (float)(n * n); s += t; }
    return s / x;
}

/* 8 samples, beta 5 */
static void al_weights(al_w_t *l, al_w_t *r)
{
    memset(l, 0, AL_ONE * sizeof *l);
    memset(r, 0, AL_ONE * sizeof *r);
    l[0][0] = 65536;
    for (int f = 1; f < AL_ONE; f++) {
        float d = (float)f / AL_ONE, w[8], sum = 0;
        for (int k = 0; k < 4; k++) {
            float sg = k & 1 ? -1 : 1;
            sum += w[k] = sg * al_w(d + (float)k, 4, 2.5f);
            sum += w[4 + k] = sg * al_w((float)(k + 1) - d, 4, 2.5f);
        }
        int left = 65536;
        for (int k = 0; k < 8; k++) {
            float v = w[k] * 65536 / sum;
            int32_t i = (int32_t)(v < 0 ? v - 0.5f : v + 0.5f);
            (k < 4 ? l[f] : r[f])[k & 3] = i;
            left -= i;
        }
        (2 * f < AL_ONE ? l[f] : r[f])[0] += left;     /* the sum is 1, to the last bit */
    }
}

/* 16 samples, beta 6 */
static void al_wide_weights(al_wide_t *t)
{
    memset(t, 0, AL_ONE * sizeof *t);
    t[0][AL_SIDE - 1] = 65536;
    for (int f = 1; f < AL_ONE; f++) {
        float d = (float)f / AL_ONE, w[2 * AL_SIDE], sum = 0;
        for (int k = 0; k < AL_SIDE; k++) {
            float sg = k & 1 ? -1 : 1;
            sum += w[AL_SIDE - 1 - k] = sg * al_w(d + (float)k, AL_SIDE, 3);
            sum += w[AL_SIDE + k] = sg * al_w((float)(k + 1) - d, AL_SIDE, 3);
        }
        int left = 65536;
        for (int k = 0; k < 2 * AL_SIDE; k++) {
            float v = w[k] * 65536 / sum;
            t[f][k] = (int32_t)(v < 0 ? v - 0.5f : v + 0.5f);
            left -= t[f][k];
        }
        t[f][2 * f < AL_ONE ? AL_SIDE - 1 : AL_SIDE] += left;
    }
}

/* the curve at x[0] and a part of a sample: w = its weights */
static inline int16_t al_sum(const int16_t *x, const int32_t *w)
{
    int32_t v = 32768;
    x -= AL_SIDE - 1;
    for (int k = 0; k < 2 * AL_SIDE; k += 4) v += w[k] * x[k] + w[k + 1] * x[k + 1] + w[k + 2] * x[k + 2] + w[k + 3] * x[k + 3];
    return (int16_t)(v >> 16);
}

/* n points of the record x (len samples), the first at `at`, one every `step` (1/400
 * sample). Beyond the ends of the record its last sample goes on */
static void al_draw(int16_t *d, int n, const int16_t *x, int len, int at, int step, const al_wide_t *t)
{
    int i = at / AL_ONE, f = at % AL_ONE, whole = step / AL_ONE, part = step % AL_ONE;
    for (; n > 0; n--) {
        if (i >= AL_SIDE - 1 && i + AL_SIDE < len) *d++ = f ? al_sum(x + i, t[f]) : x[i];
        else {
            int16_t e[2 * AL_SIDE];
            for (int k = 0; k < 2 * AL_SIDE; k++) {
                int j = i + k - (AL_SIDE - 1);
                e[k] = x[j < 0 ? 0 : j >= len ? len - 1 : j];
            }
            *d++ = al_sum(e + AL_SIDE - 1, t[f]);
        }
        i += whole;
        if ((f += part) >= AL_ONE) { f -= AL_ONE; i++; }
    }
}

/* the curve f (0 to 399) after x[0], codes * 256 */
static int al_at(const int16_t *x, int f, const al_w_t *l, const al_w_t *r)
{
    const int32_t *a = l[f], *b = r[f];
    int64_t s = 0;
    for (int k = 0; k < 4; k++) s += (int64_t)a[k] * x[-k] + (int64_t)b[k] * x[1 + k];
    return (int)((s + 128) >> 8);
}

/* s: the 8 samples; level: the trigger level, the same codes. A slow edge is
 * nearly a straight line over all of them: the line takes the noise of the
 * single samples out. Otherwise the curve between the two in the middle.
 * AL_NONE: it does not cross the level there */
static int al_place(const int16_t *s, int level, const al_w_t *l, const al_w_t *r)
{
    int sy = 0, sxy = 0, ss = 0, lv = level * 256;
    for (int i = 0; i < 8; i++) {
        int x = 2 * i - 7;                      /* in half samples from the middle */
        sy += s[i];
        sxy += x * s[i];
    }
    for (int i = 0; i < 8; i++) {               /* 168 = the sum of x * x */
        int d = 1344 * s[i] - 168 * sy - 8 * (2 * i - 7) * sxy;        /* the distance from the line, * 1344 */
        d /= 84;                                /* * 16 */
        ss += d * d;
    }
    if (ss <= 8 * 207 && (sxy > 42 || sxy < -42)) {                    /* 0.9 codes rms; 1/2 code a sample */
        int f = (int)(((int64_t)(8 * level - sy) * 21 * AL_ONE) / (2 * sxy)) + AL_ONE / 2;
        if (f >= -AL_ONE && f <= 2 * AL_ONE) return f;
    }
    int a = s[3] * 256 - lv;
    if (!a) return 0;
    for (int f = 25; f <= AL_ONE; f += 25) {
        int b = (f == AL_ONE ? s[4] * 256 : al_at(s + 3, f, l, r)) - lv;
        if ((a < 0) != (b < 0) || !b) return f - 25 + 25 * a / (a - b);
        a = b;
    }
    return AL_NONE;
}

/* the record f/400 samples later, in its own place: x[i] = x(i + f/400) */
static void al_shift(int16_t *x, int n, int f, const al_wide_t *t)
{
    static int16_t b[AL_MAX + 4 * AL_SIDE];
    const int pad = 2 * AL_SIDE;
    int w = 0;
    while (f < 0) { f += AL_ONE; w--; }
    while (f >= AL_ONE) { f -= AL_ONE; w++; }
    if (n < 8 || n > AL_MAX || w < -2 || w > 2 || (!w && !f)) return;
    for (int i = 0; i < pad; i++) { b[i] = x[0]; b[pad + n + i] = x[n - 1]; }
    memcpy(b + pad, x, (size_t)n * 2);
    const int16_t *q = b + pad + w;
    for (int i = 0; i < n; i++) x[i] = al_sum(q + i, t[f]);
}

/* the record moved by any part of it: x[i] = x(i + at/400), the first and the
 * last sample going on beyond its ends (al_shift: up to 2 samples, without a
 * copy of that size). For the independent trigger's Average (docs/TRIGGER_ENGINE.md) */
static void al_move(int16_t *x, int n, int at, const al_wide_t *t)
{
    static int16_t b[AL_MAX];
    if (n < 8 || n > AL_MAX || !at) return;
    memcpy(b, x, (size_t)n * 2);
    int i = 0;
    for (; i < n && at + i * AL_ONE < 0; i++) x[i] = b[0];
    if (i < n) al_draw(x + i, n - i, b, n, at + i * AL_ONE, AL_ONE, t);
}
#endif
