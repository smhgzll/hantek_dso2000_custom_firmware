/* la_view.c - dsomod: looking through a long logic capture (la_view.h).
 *
 * 20 million samples are read in about half a second on the scope's CPU. The
 * screen is drawn at every step of a knob, so it goes by a summary: for each
 * 256 samples, which channels were high and which low. Only the edges of the
 * part that is asked for are looked at sample by sample.
 */
#include "la_view.h"
#include <stdlib.h>
#include <string.h>

uint32_t lav_sum_bytes(uint32_t n) { return 2 * (n / LAV_BLOCK + 1); }

int lav_sum_make(lav_sum_t *s, const uint8_t *b, uint32_t n)
{
    lav_sum_free(s);
    uint32_t nb = (n + LAV_BLOCK - 1) / LAV_BLOCK;
    s->hi = malloc(2 * (size_t)nb + 1);
    if (!s->hi) return -1;
    s->lo = s->hi + nb;
    s->nb = nb;
    for (uint32_t k = 0; k < nb; k++) {
        uint32_t a = k * LAV_BLOCK, e = a + LAV_BLOCK, o, z;
        if (e > n) e = n;
        o = b[k ? a - 1 : 0];
        z = (uint8_t)~o;
        /* four samples at a time (the buffer is malloc's: aligned) */
        for (; a + 4 <= e; a += 4) {
            uint32_t w;
            memcpy(&w, b + a, 4);
            o |= w; z |= ~w;
        }
        for (; a < e; a++) { o |= b[a]; z |= (uint8_t)~b[a]; }
        o |= o >> 16; z |= z >> 16;
        s->hi[k] = (uint8_t)(o | o >> 8);
        s->lo[k] = (uint8_t)(z | z >> 8);
    }
    return 0;
}

void lav_sum_free(lav_sum_t *s)
{
    free(s->hi);
    memset(s, 0, sizeof *s);
}

static void plain(const uint8_t *b, uint32_t a, uint32_t e, uint8_t *hi, uint8_t *lo)
{
    uint8_t o = 0, z = 0;
    for (; a < e; a++) { o |= b[a]; z |= (uint8_t)~b[a]; }
    *hi |= o; *lo |= z;
}

void lav_levels(const lav_sum_t *s, const uint8_t *b, uint32_t a, uint32_t e, uint8_t *hi, uint8_t *lo)
{
    *hi = *lo = 0;
    /* (a block also has the sample before it: only blocks past the first
     * sample that is asked for) */
    uint32_t ka = a / LAV_BLOCK + 1, ke = e / LAV_BLOCK;
    if (!s->hi || ke <= ka) { plain(b, a, e, hi, lo); return; }
    plain(b, a, ka * LAV_BLOCK, hi, lo);
    for (uint32_t k = ka; k < ke; k++) { *hi |= s->hi[k]; *lo |= s->lo[k]; }
    plain(b, ke * LAV_BLOCK, e, hi, lo);
}

long lav_next(const lav_sum_t *s, const uint8_t *b, uint32_t n, uint32_t from, uint8_t mask)
{
    for (uint32_t i = from ? from : 1; i < n; i++) {
        if (s->hi && !(i % LAV_BLOCK)) {
            uint32_t k = i / LAV_BLOCK;
            while (k < s->nb && !(s->hi[k] & s->lo[k] & mask)) k++;
            i = k * LAV_BLOCK;
            if (i >= n) return -1;
        }
        if ((b[i] ^ b[i - 1]) & mask) return (long)i;
    }
    return -1;
}

long lav_prev(const lav_sum_t *s, const uint8_t *b, uint32_t n, uint32_t before, uint8_t mask)
{
    for (uint32_t i = before > n ? n : before; i > 1; i--) {
        if (s->hi && !(i % LAV_BLOCK)) {                 /* (the samples below i are block k - 1) */
            uint32_t k = i / LAV_BLOCK;
            while (k && !(s->hi[k - 1] & s->lo[k - 1] & mask)) k--;
            i = k * LAV_BLOCK;
            if (!i) return -1;
        }
        if ((b[i - 1] ^ b[i - 2]) & mask) return (long)i - 1;
    }
    return -1;
}

/* ------------------------------------------------------------- decoded items */

uint8_t lav_dec_mask(const la_dec_cfg_t *c)
{
    switch (c->proto) {
    case LA_DEC_UART: return (uint8_t)(1u << c->uart_ch);
    case LA_DEC_I2C:  return (uint8_t)(1u << c->scl | 1u << c->sda);
    case LA_DEC_SPI:  return (uint8_t)(1u << c->clk | 1u << c->mosi | (c->cs >= 0 ? 1u << c->cs : 0));
    }
    return 0;
}

void lav_dec_free(lav_dec_t *d)
{
    free(d->cp);
    memset(d, 0, sizeof *d);
}

int lav_decode(lav_dec_t *d, const la_dec_cfg_t *c, const uint8_t *b, uint32_t n, uint32_t rate, const lav_sum_t *s,
               int (*tell)(void *ctx, uint32_t at), void *ctx, char *err, size_t el)
{
    static la_ann_t a[LAV_STEP];
    la_dst_t st = { 0 };
    err[0] = 0;
    d->n = d->total = 0;
    while (st.i < n) {
        lav_cp_t cp = { .st = st };
        int k = la_decode_from(c, b, n, rate, &st, s, a, LAV_STEP, err, el);
        if (k < 0) return -1;
        if (!k) break;
        if (d->n == d->room) {
            uint32_t room = d->room ? 2 * d->room : 64;
            lav_cp_t *p = realloc(d->cp, room * sizeof *p);
            if (!p) return 1;                            /* the rest is not shown */
            d->cp = p; d->room = room;
        }
        cp.s = a[0].s; cp.e = a[k - 1].e;
        d->cp[d->n++] = cp;
        d->total += (uint32_t)k;
        if (tell && tell(ctx, st.i)) return 1;
    }
    return 0;
}

int lav_items(const lav_dec_t *d, const la_dec_cfg_t *c, const uint8_t *b, uint32_t n, uint32_t rate, const lav_sum_t *s,
              uint32_t a, uint32_t e, la_ann_t *out, int max, int *more)
{
    static la_ann_t t[LAV_STEP];
    char err[160];
    uint32_t lo = 0, hi = d->n;
    int got = 0;
    *more = 0;
    while (lo < hi) {                                    /* the first one that ends at a or later */
        uint32_t m = (lo + hi) / 2;
        if (d->cp[m].e < a) lo = m + 1; else hi = m;
    }
    for (; lo < d->n && d->cp[lo].s <= e; lo++) {
        la_dst_t st = d->cp[lo].st;
        int k = la_decode_from(c, b, n, rate, &st, s, t, LAV_STEP, err, sizeof err);
        for (int i = 0; i < k; i++) {
            if (t[i].e < a) continue;
            if (t[i].s > e) return got;
            if (got == max) { *more = 1; return got; }
            out[got++] = t[i];
        }
    }
    return got;
}
