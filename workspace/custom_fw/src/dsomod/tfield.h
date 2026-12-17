/* tfield.h - changing values that stay in their place, for pui.c and
 * tests/text/tfield_test.c.
 *
 * phoenix writes a value with two decimals and then drops the zeros at its end,
 * and writes zero without a prefix: 119.2mV, 120mV, 120.8mV, 4mV, 0.00V. Each of them has another
 * width, so the unit (and, in a centred text, all of it) jumps to and fro. Here the
 * dropped zeros come back while the value needed them a moment ago, zero keeps the
 * unit the value had, 999.93Hz stays 1.00KHz when it was that a moment ago, and the
 * number ends at a fixed place with the unit after it. */
#ifndef DSOMOD_TFIELD_H
#define DSOMOD_TFIELD_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TF_HOLD 10                     /* seconds the decimals and the unit are kept */

/* the length of the number that s (n bytes) begins with, 0 = it is none, or
 * another number follows */
static inline int tf_num(const char *s, int n)
{
    int i = 0, d = 0, dot = 0;
    if (i < n && (s[i] == '-' || s[i] == '+')) i++;
    for (; i < n; i++) {
        if (s[i] >= '0' && s[i] <= '9') d++;
        else if (s[i] == '.' && !dot && d) dot = 1;
        else break;
    }
    if (!d) return 0;
    for (int k = i; k < n; k++) if (s[k] >= '0' && s[k] <= '9') return 0;
    return i;
}

typedef struct { unsigned key; int dec; char unit[8]; long at; } tf_mem_t;

static inline int tf_dec(const char *s, int num)
{
    for (int i = 0; i < num; i++) if (s[i] == '.') return num - i - 1;
    return 0;
}

/* the power of a thousand of a unit's prefix; *base: the unit without it */
static inline int tf_rank(const char *unit, const char **base)
{
    static const char P[] = "pnum?KMG";
    const char *q = unit[0] && unit[1] && unit[0] != '?' ? strchr(P, unit[0] == 'k' ? 'K' : unit[0]) : 0;
    *base = q ? unit + 1 : unit;
    return q ? (int)(q - P) - 4 : 0;
}

/* val (its number has num characters) as it is to be shown -> out; returns the
 * length of its number. now: seconds */
static inline int tf_steady(tf_mem_t *m, const char *val, int num, char *out, int cap, long now)
{
    int n = (int)strlen(val), un = n - num, zero = 1, dec = tf_dec(val, num);
    const char *unit = val + num;
    if (n + 5 > cap || un >= (int)sizeof m->unit) { strncpy(out, val, (size_t)cap - 1); out[cap - 1] = 0; return num; }
    for (int i = 0; i < num; i++) if (val[i] >= '1' && val[i] <= '9') zero = 0;
    int fresh = m->unit[0] && now - m->at <= TF_HOLD && now >= m->at;
    int mu = (int)strlen(m->unit);
    if (zero && fresh && un > 0 && mu > un && !strcmp(m->unit + mu - un, unit)) {
        unit = m->unit; un = mu; dec = 0;               /* 0.00V among millivolts: 0mV */
        out[0] = '0'; num = 1;
    } else if (fresh && num < 12 && strcmp(m->unit, unit)) {
        /* the next prefix a moment ago, and nearly there again */
        const char *b0, *b1;
        char t[16];
        int up = tf_rank(m->unit, &b1) - tf_rank(unit, &b0) == 1 && !strcmp(b0, b1);
        memcpy(t, val, (size_t)num);
        t[num] = 0;
        double v = up ? strtod(t, 0) / 1000 : 0;
        if (v >= 0.9 || v <= -0.9) {
            if (m->dec < 2) m->dec = 2;
            num = snprintf(out, (size_t)(cap - mu), "%.*f", m->dec, v);
            unit = m->unit; un = mu; dec = m->dec;
            memcpy(out + num, unit, (size_t)un + 1);
            return num;
        }
        memcpy(out, val, (size_t)num);
    } else {
        memcpy(out, val, (size_t)num);
    }
    if (!fresh || strcmp(m->unit, unit)) {
        if (unit != m->unit) { memcpy(m->unit, unit, (size_t)un); m->unit[un] = 0; }
        m->dec = dec;
        m->at = now;
    } else if (dec >= m->dec) {
        m->dec = dec;
        m->at = now;
    }
    if (dec < m->dec && m->dec <= 3) {
        if (!dec) out[num++] = '.';
        for (; dec < m->dec; dec++) out[num++] = '0';
    }
    memcpy(out + num, unit, (size_t)un);
    out[num + un] = 0;
    return num;
}
#endif
