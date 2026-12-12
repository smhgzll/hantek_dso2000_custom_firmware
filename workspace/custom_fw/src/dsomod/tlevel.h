/* tlevel.h - the edge trigger's band and automatic level: the decisions of
 * ptrig.c, without phoenix, so "make test-trig" can check them on the PC.
 * Levels and signal extremes are codes of the screen, 25 to a division,
 * -128..127 (docs/TRIGGER.md#sensitivity, #auto-level). */
#ifndef TLEVEL_H
#define TLEVEL_H

enum { SENS_NORMAL, SENS_HIGH, SENS_LOW };

/* phoenix's band h for a V/div step, at the chosen sensitivity: half of it
 * (at least 2 codes), or twice it */
static inline int tl_band(int h, int sens)
{
    if (sens == SENS_HIGH) { h = (h + 1) / 2; return h < 2 ? 2 : h; }
    if (sens == SENS_LOW) return h * 2 > 60 ? 60 : h * 2;
    return h;
}

/* how the signal lies to the level and its band: 1 = the edge can fire on
 * either slope (the signal goes a band below the level and a band above it) */
static inline int tl_inside(int level, int h, int lo, int hi)
{
    return lo < level - h && hi > level + h;
}

/* the middle of the signal, if an edge there could fire; else NO_LEVEL */
#define NO_LEVEL 1000
#define LEVEL_LIMIT 100                 /* the marker's range, 4 divisions */
static inline int tl_middle(int h, int lo, int hi)
{
    if (hi - lo < 2 * h + 4) return NO_LEVEL;       /* too small for the band */
    int m = (hi + lo) / 2;
    if (m > LEVEL_LIMIT) m = LEVEL_LIMIT;
    if (m < -LEVEL_LIMIT) m = -LEVEL_LIMIT;
    return tl_inside(m, h, lo, hi) ? m : NO_LEVEL;
}

/* Auto Level, called every 200 ms. It acts after WAIT calls without a
 * trigger, on extremes that stayed within 4 codes for two calls, and not
 * again for the same signal, level and band when that did not help. A level
 * someone just moved is left alone for MOVED calls more. */
#define TL_WAIT  5
#define TL_MOVED 10
typedef struct {
    int wait;                            /* calls without a trigger; < 0: longer */
    int level, seen;                     /* the level at the last call */
    int lo, hi, have;                    /* the extremes at the last call */
    int tlo, thi, tlevel, th, tried;     /* what was tried last */
} tl_auto_t;

static inline int tl_near(int a, int b) { return a - b < 5 && b - a < 5; }

/* state: 0 no trigger, 1 triggered, 2 not known at this moment. Returns the
 * level to set, or NO_LEVEL. */
static inline int tl_step(tl_auto_t *a, int state, int level, int h, int lo, int hi)
{
    int same = a->have && tl_near(lo, a->lo) && tl_near(hi, a->hi);
    a->lo = lo; a->hi = hi; a->have = 1;
    if (!a->seen || level != a->level) {
        if (a->seen) a->wait = TL_WAIT - TL_MOVED;
        a->seen = 1; a->level = level;
    }
    if (state == 1) { a->wait = 0; a->tried = 0; return NO_LEVEL; }
    if (state == 0 && a->wait < TL_WAIT) a->wait++;
    if (a->wait < TL_WAIT || !same || tl_inside(level, h, lo, hi)) return NO_LEVEL;
    if (a->tried && a->tlevel == level && a->th == h && tl_near(lo, a->tlo) && tl_near(hi, a->thi)) return NO_LEVEL;
    int m = tl_middle(h, lo, hi);
    if (m == NO_LEVEL || m == level) return NO_LEVEL;
    a->tried = 1; a->tlevel = m; a->th = h; a->tlo = lo; a->thi = hi;
    a->level = m; a->wait = 0;
    return m;
}
#endif
