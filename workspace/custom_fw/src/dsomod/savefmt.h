// SPDX-License-Identifier: GPL-2.0-or-later
/* savefmt.h - the files a scope saves: a picture as BMP or PNG, and the lines
 * of a CSV file. No calls into phoenix here: psave.c (nograb.so) and
 * tests/save/save_test.c (on the PC) use the same code.
 */
#ifndef DSOMOD_SAVEFMT_H
#define DSOMOD_SAVEFMT_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* takes n bytes; 0: went well */
typedef int (*sf_sink_t)(void *arg, const void *p, uint32_t n);

/* ---------------------------------------------------------------- pictures
 * pix: w x h words, red in the lowest byte, then green and blue (libanolis's
 * pictures); x: 0, or 0xffffff for "Screen Invert" */

static void sf_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void sf_be32(uint8_t *p, uint32_t v) { p[3] = (uint8_t)v; p[2] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v >> 16); p[0] = (uint8_t)(v >> 24); }

/* 24 bits a pixel, byte for byte what libanolis's anolis_picture_save_as_bmp writes */
static int sf_bmp(const uint32_t *pix, int w, int h, uint32_t x, sf_sink_t put, void *arg)
{
    uint32_t row = ((uint32_t)w * 3 + 3) & ~3u;
    uint8_t hd[54] = { 'B', 'M' };
    sf_le32(hd + 2, 54 + row * (uint32_t)h);
    hd[10] = 54; hd[14] = 40; hd[26] = 1; hd[28] = 24;
    sf_le32(hd + 18, (uint32_t)w); sf_le32(hd + 22, (uint32_t)h); sf_le32(hd + 34, row * (uint32_t)h);
    int rows = (int)(32768 / row); if (rows < 1) rows = 1;
    uint8_t *b = calloc((size_t)rows, row);
    int r = b ? put(arg, hd, 54) : -1, k = 0;
    for (int y = h - 1; y >= 0 && !r; y--) {
        const uint32_t *s = pix + (size_t)y * (size_t)w;
        uint8_t *d = b + (size_t)k * row;
        for (int i = 0; i < w; i++, d += 3) { uint32_t c = s[i] ^ x; d[0] = (uint8_t)(c >> 16); d[1] = (uint8_t)(c >> 8); d[2] = (uint8_t)c; }
        if (++k == rows || !y) { r = put(arg, b, (uint32_t)k * row); k = 0; }
    }
    free(b);
    return r;
}

/* zlib's interface, as in its zlib.h: the library itself is phoenix's (it reads its own pictures with it) */
typedef struct {
    const uint8_t *next_in; unsigned avail_in; unsigned long total_in;
    uint8_t *next_out; unsigned avail_out; unsigned long total_out;
    const char *msg; void *state; void *(*zalloc)(void *, unsigned, unsigned); void (*zfree)(void *, void *); void *opaque;
    int data_type; unsigned long adler, reserved;
} sf_z_t;
typedef struct {
    int (*init)(sf_z_t *, int level, int method, int bits, int mem, int strategy, const char *version, int size);    /* deflateInit2_ */
    int (*deflate)(sf_z_t *, int flush);
    int (*end)(sf_z_t *);                                                                                           /* deflateEnd */
    unsigned long (*crc)(unsigned long, const uint8_t *, unsigned);                                                 /* crc32 */
} sf_zlib_t;

static int sf_chunk(const sf_zlib_t *z, const char *type, const uint8_t *d, uint32_t n, sf_sink_t put, void *arg)
{
    uint8_t h[8], t[4];
    sf_be32(h, n); memcpy(h + 4, type, 4);
    unsigned long c = z->crc(0, h + 4, 4);
    if (n) c = z->crc(c, d, n);
    sf_be32(t, (uint32_t)c);
    return put(arg, h, 8) || (n && put(arg, d, n)) || put(arg, t, 4) ? -1 : 0;
}

#define SF_HASH 1024
/* the place of colour c in the table, or a free one (used[] 0) */
static unsigned sf_slot(const uint32_t *key, const uint16_t *used, uint32_t c)
{
    unsigned i = (c * 0x9e3779b1u) >> 22;
    while (used[i] && key[i] != c) i = (i + 1) & (SF_HASH - 1);
    return i;
}

/* up to 256 colours: one byte a pixel and a palette; more: three bytes, each
 * as the difference to the pixel above */
static int sf_png(const uint32_t *pix, int w, int h, uint32_t x, const sf_zlib_t *zl, sf_sink_t put, void *arg)
{
    enum { OUT = 32768 };
    struct { uint32_t key[SF_HASH]; uint16_t used[SF_HASH]; uint8_t pal[768], out[OUT]; } *t = calloc(1, sizeof *t);
    uint8_t *row = malloc((size_t)w * 3 + 1);
    sf_z_t z;
    memset(&z, 0, sizeof z);
    int r = -1, nc = 0, open = 0;
    if (!t || !row) goto end;
    uint32_t last = ~pix[0];
    for (size_t i = 0, n = (size_t)w * (size_t)h; i < n && nc <= 256; i++) {
        if (pix[i] == last) continue;
        last = pix[i];
        uint32_t c = (last ^ x) & 0xffffff;
        unsigned s = sf_slot(t->key, t->used, c);
        if (t->used[s]) continue;
        if (nc < 256) { t->pal[nc * 3] = (uint8_t)c; t->pal[nc * 3 + 1] = (uint8_t)(c >> 8); t->pal[nc * 3 + 2] = (uint8_t)(c >> 16); }
        t->key[s] = c; t->used[s] = (uint16_t)++nc;
    }
    int few = nc <= 256;
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    uint8_t hd[13] = { 0 };
    sf_be32(hd, (uint32_t)w); sf_be32(hd + 4, (uint32_t)h);
    hd[8] = 8; hd[9] = few ? 3 : 2;
    if (put(arg, sig, 8) || sf_chunk(zl, "IHDR", hd, 13, put, arg) || (few && sf_chunk(zl, "PLTE", t->pal, (uint32_t)nc * 3, put, arg))) goto end;
    if (zl->init(&z, 2, 8, 15, 8, 0, "1.2.8", (int)sizeof z)) goto end;
    open = 1;
    z.next_out = t->out; z.avail_out = OUT;
    for (int y = 0; y < h; y++) {
        const uint32_t *s = pix + (size_t)y * (size_t)w;
        uint8_t *d = row;
        if (few) {
            *d++ = 0;
            uint32_t c0 = ~s[0]; uint8_t v = 0;
            for (int i = 0; i < w; i++) {
                if (s[i] != c0) { c0 = s[i]; v = (uint8_t)(t->used[sf_slot(t->key, t->used, (c0 ^ x) & 0xffffff)] - 1); }
                *d++ = v;
            }
        } else {
            *d++ = 2;
            for (int i = 0; i < w; i++) {
                uint32_t c = s[i] ^ x, u = y ? s[i - w] ^ x : 0;
                *d++ = (uint8_t)(c - u); *d++ = (uint8_t)((c >> 8) - (u >> 8)); *d++ = (uint8_t)((c >> 16) - (u >> 16));
            }
        }
        z.next_in = row; z.avail_in = (unsigned)(d - row);
        int fl = y == h - 1 ? 4 : 0, e;                     /* Z_FINISH at the last row */
        do {
            e = zl->deflate(&z, fl);
            if (e < 0 && e != -5) goto end;                 /* (-5: nothing left to do) */
            if (!z.avail_out || (e == 1 && z.avail_out < OUT)) {
                if (sf_chunk(zl, "IDAT", t->out, OUT - z.avail_out, put, arg)) goto end;
                z.next_out = t->out; z.avail_out = OUT;
            }
        } while (z.avail_in || (fl && e != 1));
    }
    r = sf_chunk(zl, "IEND", NULL, 0, put, arg);
end:
    if (open) zl->end(&z);
    free(row); free(t);
    return r;
}

/* --------------------------------------------------------------------- CSV
 * One line a sample: the time from the record's first sample ("%0.6e"), then
 * the volts of each channel ("%0.12lf"), as phoenix writes them. The time is
 * counted on in whole numbers (i * 10^k / rate with its remainder); the text
 * of a voltage is made once for each code that occurs. */
typedef struct {
    double rate;
    uint64_t R, i, p;                   /* the rate as a whole number, 0: it is none; the sample; 10^(6 - e) */
    uint32_t m, q; uint64_t r, s;       /* i * p / R and its remainder, and what one sample adds */
    int e;
} sf_time_t;

static void sf_time_at(sf_time_t *t, uint64_t i)
{
    t->i = i;
    if (!t->R || !i) return;
    t->e = 6; t->p = 1;
    while (i * t->p / t->R < 1000000u) { t->p *= 10; t->e--; }
    t->m = (uint32_t)(i * t->p / t->R); t->r = i * t->p % t->R;
    t->q = (uint32_t)(t->p / t->R); t->s = t->p % t->R;
}

static void sf_time_start(sf_time_t *t, double rate)
{
    memset(t, 0, sizeof *t);
    t->rate = rate;
    if (rate >= 1 && rate <= 4e9 && rate == (double)(uint64_t)rate) t->R = (uint64_t)rate;
}

/* writes the time of this sample to b and goes on to the next; how many characters */
static int sf_time_next(sf_time_t *t, char *b)
{
    if (!t->R) return snprintf(b, 32, "%0.6e", (double)t->i++ / t->rate);
    if (!t->i) { sf_time_at(t, 1); memcpy(b, "0.000000e+00", 12); return 12; }
    uint32_t m = t->m + (2 * t->r >= t->R);
    int e = t->e;
    if (m == 10000000u) { m = 1000000u; e++; }
    for (int k = 7; k > 1; k--) { uint32_t q = m / 10; b[k] = (char)('0' + (m - q * 10)); m = q; }
    b[0] = (char)('0' + m); b[1] = '.'; b[8] = 'e'; b[9] = e < 0 ? '-' : '+';
    if (e < 0) e = -e;
    b[10] = (char)('0' + e / 10); b[11] = (char)('0' + e % 10);
    t->i++; t->m += t->q; t->r += t->s;
    if (t->r >= t->R) { t->r -= t->R; t->m++; }
    if (t->m >= 10000000u) sf_time_at(t, t->i);
    return 12;
}

#define SF_VOLTS 1024
typedef struct { int16_t raw; uint8_t n; char s[29]; } sf_volt_t;
typedef struct { int off, div; int64_t scale; sf_volt_t v[SF_VOLTS]; } sf_volts_t;     /* scale: uV a division, div: codes a division */

/* the text for a code, with ", " behind it */
static const sf_volt_t *sf_volts(sf_volts_t *c, int16_t raw)
{
    sf_volt_t *v = &c->v[(uint16_t)raw & (SF_VOLTS - 1)];
    if (v->n && v->raw == raw) return v;
    int n = snprintf(v->s, sizeof v->s, "%0.12lf, ", (double)(raw - c->off) * (double)c->scale / (double)c->div / 1e6);
    v->n = (uint8_t)(n < (int)sizeof v->s ? n : (int)sizeof v->s - 1);
    v->raw = raw;
    return v;
}

/* one line; at most 14 + 28 a channel characters. No comma at the end (phoenix leaves one, against its own header) */
static int sf_line(char *b, sf_time_t *t, sf_volts_t *const *c, const int16_t *const *raw, int ch, int k)
{
    int n = sf_time_next(t, b);
    b[n++] = ',';
    for (int i = 0; i < ch; i++) {
        const sf_volt_t *v = sf_volts(c[i], raw[i][k]);
        memcpy(b + n, v->s, 28);
        n += v->n;
    }
    n -= ch ? 2 : 1;
    b[n++] = '\n';
    return n;
}
#endif
