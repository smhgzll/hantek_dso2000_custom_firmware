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
 * of the same size: 0.2 % and 0.4 %.
 */
#ifndef PALIGN_H
#define PALIGN_H
#include <stdint.h>
#include <string.h>

#define AL_ONE  400                    /* one sample */
#define AL_NONE (-100000)
#define AL_MAX  4096                   /* points in a record on its way to the screen */
typedef int32_t al_w_t[8];

/* sinc under a Kaiser window (beta 5) of 8 samples. Between two samples all
 * the sincs have the same sine, up to the sign; it goes when the sum is made 1.
 * So only 1 / x and the window are left, a series in (beta / 2)^2 (1 - (x/4)^2) */
static float al_w(float x)
{
    float q = 6.25f * (1 - x * x / 16), t = 1, s = 1;
    for (int n = 1; n < 14; n++) { t *= q / (float)(n * n); s += t; }
    return s / x;
}

static void al_weights(al_w_t *l, al_w_t *r)
{
    memset(l, 0, AL_ONE * sizeof *l);
    memset(r, 0, AL_ONE * sizeof *r);
    l[0][0] = 65536;
    for (int f = 1; f < AL_ONE; f++) {
        float d = (float)f / AL_ONE, w[8], sum = 0;
        for (int k = 0; k < 4; k++) {
            float sg = k & 1 ? -1 : 1;
            sum += w[k] = sg * al_w(d + (float)k);
            sum += w[4 + k] = sg * al_w((float)(k + 1) - d);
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
static void al_shift(int16_t *x, int n, int f, const al_w_t *l, const al_w_t *r)
{
    static int16_t t[AL_MAX + 16];
    int w = 0;
    while (f < 0) { f += AL_ONE; w--; }
    while (f >= AL_ONE) { f -= AL_ONE; w++; }
    if (n < 8 || n > AL_MAX || w < -2 || w > 2 || (!w && !f)) return;
    for (int i = 0; i < 8; i++) { t[i] = x[0]; t[8 + n + i] = x[n - 1]; }
    memcpy(t + 8, x, (size_t)n * 2);
    const int16_t *q = t + 8 + w;
    const int32_t *a = l[f], *b = r[f];
    for (int i = 0; i < n; i++, q++) {
        int32_t v = a[0] * q[0] + a[1] * q[-1] + a[2] * q[-2] + a[3] * q[-3] +
                    b[0] * q[1] + b[1] * q[2] + b[2] * q[3] + b[3] * q[4];
        x[i] = (int16_t)((v + 32768) >> 16);
    }
}
#endif
