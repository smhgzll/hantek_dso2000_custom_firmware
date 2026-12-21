/* mjpeg.c - a baseline JPEG decoder for the pictures of a USB camera (cam.c,
 * docs/CAMERA.md), made for the scope's processor: 408 MHz, no floating
 * point, 16 KB of data cache. The scan's stuffed bytes are taken out first,
 * so the bit reader has nothing to look for; codes of up to 9 bits come out
 * of one table; the transform (Arai, Agui, Nakajima; the scale factors are
 * in the quantisation tables) leaves out what is zero; colours are added up
 * in tables that hold the framebuffer's pixels already. A block of the
 * picture that the window does not show is only read past.
 * Written for dsomod after ITU-T T.81; tests/cam/mjpeg_test.c. */
#include "mjpeg.h"
#include <stdlib.h>
#include <string.h>

#define LOOK 9

typedef struct {
    uint16_t fast[1 << LOOK];            /* symbol << 8 | length; 0: longer */
    int32_t maxc[18];                    /* the largest code of each length, left-justified to 16 bits, + 1 */
    int delta[17];
    uint8_t sym[256];
    int set;
} huff_t;

typedef struct { int h, v, tq, td, ta, pred; } comp_t;

typedef struct {
    huff_t dc[2], ac[2];
    int32_t q[4][64];                    /* in zigzag order, with the transform's scale, 5 bits after the point */
    int qset;
    comp_t c[3];
    int nc, w, h, hm, vm, restart;
    const uint8_t *scan;                 /* the entropy-coded part */
    size_t scan_n;
    /* the bit reader */
    const uint8_t *p, *e;
    uint32_t buf;
    int bits;
    int over;                            /* bytes read past the end */
} mj_t;

static const uint8_t ZZ[64 + 16] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
    63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63 };       /* (a broken run may point behind) */

/* the standard's tables (T.81, K.3): cameras that write "AVI1" pictures leave them out */
static const uint8_t STD_DHT[420] = {
    0xff, 0xc4, 0x01, 0xa2,
    0x00, 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
    0x01, 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
    0x10, 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d,
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32,
    0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16,
    0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45,
    0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94,
    0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
    0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8,
    0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa,
    0x11, 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77,
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81,
    0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34,
    0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44,
    0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92,
    0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
    0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6,
    0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa };

/* ------------------------------------------------------------ the header */
static int dht(mj_t *m, const uint8_t *s, int l)
{
    while (l >= 17) {
        int id = s[0] & 15, k = 0, code = 0, n = 0;
        for (int i = 1; i <= 16; i++) n += s[i];
        if (id > 1 || s[0] >> 4 > 1 || n > 256 || l < 17 + n) return -1;
        huff_t *t = s[0] >> 4 ? &m->ac[id] : &m->dc[id];
        memset(t, 0, sizeof *t);
        memcpy(t->sym, s + 17, (size_t)n);
        for (int len = 1; len <= 16; len++) {
            t->delta[len] = k - code;
            for (int i = 0; i < s[len]; i++, k++, code++) {
                if (code >> len) return -1;
                if (len <= LOOK)
                    for (int j = 0; j < 1 << (LOOK - len); j++) t->fast[code << (LOOK - len) | j] = (uint16_t)(t->sym[k] << 8 | len);
            }
            t->maxc[len] = code << (16 - len);
            code <<= 1;
        }
        t->maxc[17] = 0x7fffffff;
        t->set = 1;
        s += 17 + n;
        l -= 17 + n;
    }
    return l ? -1 : 0;
}

static int dqt(mj_t *m, const uint8_t *s, int l)
{
    /* cos(k pi / 16) sqrt 2, 1 for k = 0; 14 bits after the point */
    static const uint16_t A[8] = { 16384, 22725, 21407, 19266, 16384, 12873, 8867, 4520 };
    while (l >= 65) {
        int id = s[0] & 15, wide = s[0] >> 4;
        if (id > 3 || wide > 1 || l < 1 + (64 << wide)) return -1;
        for (int i = 0; i < 64; i++) {
            uint32_t q = wide ? (uint32_t)(s[1 + 2 * i] << 8 | s[2 + 2 * i]) : s[1 + i];
            uint32_t a = (uint32_t)A[ZZ[i] >> 3] * A[ZZ[i] & 7] >> 14;       /* 14 bits */
            if (q > 255) q = 255;                                             /* (baseline has no more) */
            m->q[id][i] = (int32_t)((q * a + (1 << 8)) >> 9);                 /* 5 bits */
        }
        m->qset |= 1 << id;
        s += 1 + (64 << wide);
        l -= 1 + (64 << wide);
    }
    return l ? -1 : 0;
}

/* 0 ok: everything up to the scan. sizes: only the frame header is wanted */
static int header(mj_t *m, const uint8_t *d, size_t n, int sizes)
{
    size_t i = 2;
    if (n < 4 || d[0] != 0xff || d[1] != 0xd8) return -1;
    m->w = 0;
    while (i + 4 <= n) {
        if (d[i] != 0xff) return -1;
        int k = d[i + 1];
        if (k == 0xff) { i++; continue; }
        int l = d[i + 2] << 8 | d[i + 3];
        const uint8_t *s = d + i + 4;
        if (l < 2 || i + 2 + (size_t)l > n) return -1;
        l -= 2;
        switch (k) {
        case 0xc4: if (!sizes && dht(m, s, l)) return -1; break;
        case 0xdb: if (!sizes && dqt(m, s, l)) return -1; break;
        case 0xdd: if (l < 2) return -1; m->restart = s[0] << 8 | s[1]; break;
        case 0xc0: case 0xc1:
            if (l < 9 || s[0] != 8) return -1;
            m->h = s[1] << 8 | s[2];
            m->w = s[3] << 8 | s[4];
            m->nc = s[5];
            if ((m->nc != 1 && m->nc != 3) || l < 6 + 3 * m->nc || !m->w || !m->h) return -1;
            m->hm = m->vm = 1;
            for (int c = 0; c < m->nc; c++) {
                comp_t *q = &m->c[c];
                q->h = s[7 + 3 * c] >> 4; q->v = s[7 + 3 * c] & 15; q->tq = s[8 + 3 * c] & 3;
                if (m->nc == 1) q->h = q->v = 1;
                if (q->h < 1 || q->h > 2 || q->v < 1 || q->v > 2 || (c && (q->h != 1 || q->v != 1))) return -1;
                if (q->h > m->hm) m->hm = q->h;
                if (q->v > m->vm) m->vm = q->v;
            }
            if (sizes) return 0;
            break;
        case 0xc2: case 0xc3: case 0xc5: case 0xc6: case 0xc7: case 0xc9: case 0xca: case 0xcb: case 0xcd: case 0xce: case 0xcf:
            return -1;                                       /* not baseline */
        case 0xda:
            if (!m->w || l < 1 || s[0] != m->nc || l < 1 + 2 * m->nc) return -1;
            for (int c = 0; c < m->nc; c++) {
                m->c[c].td = s[2 + 2 * c] >> 4 & 1;
                m->c[c].ta = s[2 + 2 * c] & 1;
            }
            m->scan = s + l;
            m->scan_n = n - (size_t)(s + l - d);
            return 0;
        }
        i += 4 + (size_t)l;
    }
    return -1;
}

int mj_size(const uint8_t *d, size_t n, int *w, int *h)
{
    static mj_t m;
    if (header(&m, d, n, 1)) return -1;
    *w = m.w; *h = m.h;
    return 0;
}

const uint8_t *mj_tables(const uint8_t *d, size_t n, size_t *len, size_t *at)
{
    size_t i = 2;
    *len = sizeof STD_DHT;
    *at = 0;
    while (i + 4 <= n && d[i] == 0xff) {
        if (d[i + 1] == 0xc4) return STD_DHT;
        if (d[i + 1] == 0xda) { *at = i; return STD_DHT; }
        i += 2 + (size_t)(d[i + 2] << 8 | d[i + 3]);
    }
    return STD_DHT;
}

/* ------------------------------------------------------------- the blocks */
static inline void fill(mj_t *m)
{
    while (m->bits <= 24) {
        uint32_t b = 0;
        if (m->p < m->e) b = *m->p++; else m->over++;
        m->buf |= b << (24 - m->bits);
        m->bits += 8;
    }
}

static inline int symbol(mj_t *m, const huff_t *t)           /* -1: no such code. At least 16 bits are there */
{
    unsigned f = t->fast[m->buf >> (32 - LOOK)];
    if (f) {
        int l = f & 255;
        m->buf <<= l;
        m->bits -= l;
        return (int)(f >> 8);
    }
    int32_t c = (int32_t)(m->buf >> 16);
    int l = LOOK + 1;
    while (c >= t->maxc[l]) l++;
    if (l > 16) return -1;
    int k = (int)(m->buf >> (32 - l)) + t->delta[l];
    m->buf <<= l;
    m->bits -= l;
    return k < 0 || k > 255 ? -1 : t->sym[k];
}

static inline int extend(mj_t *m, int s)                     /* s bits, 1 to 16, as a signed number */
{
    int v = (int)(m->buf >> (32 - s));
    if (!(m->buf >> 31)) v -= (1 << s) - 1;
    m->buf <<= s;
    m->bits -= s;
    return v;
}

/* one block's coefficients; returns the highest index in zigzag order that is
 * not zero, -1: the data are broken */
static int block(mj_t *m, comp_t *c, int32_t *b)
{
    const huff_t *t = &m->dc[c->td];
    const int32_t *q = m->q[c->tq];
    fill(m);
    int s = symbol(m, t), last = 0;
    if (s < 0 || s > 11) return -1;
    if (s) { fill(m); c->pred += extend(m, s); }
    if (c->pred > 4095 || c->pred < -4096) return -1;
    if (b) { memset(b, 0, 64 * sizeof *b); b[0] = c->pred * q[0]; }
    t = &m->ac[c->ta];
    for (int k = 1; k < 64; k++) {
        if (m->bits < 27) fill(m);                           /* a code and its bits: up to 26 */
        int rs = symbol(m, t);
        if (rs < 0) return -1;
        s = rs & 15;
        if (!s) {
            if (rs != 0xf0) break;
            k += 15;
            continue;
        }
        k += rs >> 4;
        if (k > 63 || s > 10) return -1;
        int v = extend(m, s);
        if (b) b[ZZ[k]] = v * q[k];
        last = k;
    }
    return last;
}

#define MUL(x, c) (((x) * (c)) >> 8)
#define C1414 362
#define C1847 473
#define C1082 277
#define C2613 669

static inline uint8_t clamp(int v) { return (unsigned)v <= 255 ? (uint8_t)v : v < 0 ? 0 : 255; }

/* the inverse transform; b: 5 bits after the point; last: from block() */
static void idct(int32_t *b, int last, uint8_t *o, int os)
{
    if (!last) {                                             /* one shade */
        uint32_t v = clamp(((b[0] + 128) >> 8) + 128);
        v |= v << 8; v |= v << 16;
        for (int y = 0; y < 8; y++, o += os) { ((uint32_t *)(void *)o)[0] = v; ((uint32_t *)(void *)o)[1] = v; }
        return;
    }
    int cols = last < 2 ? 2 : last < 6 ? 3 : last < 15 ? 5 : 8;        /* the rest is zero */
    for (int i = 0; i < cols; i++) {
        int32_t *p = b + i;
        if (!(p[8] | p[16] | p[24] | p[32] | p[40] | p[48] | p[56])) {
            int32_t v = p[0];
            p[8] = p[16] = p[24] = p[32] = p[40] = p[48] = p[56] = v;
            continue;
        }
        int32_t t0 = p[0] + p[32], t1 = p[0] - p[32], t3 = p[16] + p[48], t2 = MUL(p[16] - p[48], C1414) - t3;
        int32_t a0 = t0 + t3, a3 = t0 - t3, a1 = t1 + t2, a2 = t1 - t2;
        int32_t z13 = p[40] + p[24], z10 = p[40] - p[24], z11 = p[8] + p[56], z12 = p[8] - p[56];
        int32_t t7 = z11 + z13, t11 = MUL(z11 - z13, C1414), z5 = MUL(z10 + z12, C1847);
        int32_t t10 = MUL(z12, C1082) - z5, t12 = z5 - MUL(z10, C2613);
        int32_t t6 = t12 - t7, t5 = t11 - t6, t4 = t10 + t5;
        p[0] = a0 + t7; p[56] = a0 - t7; p[8] = a1 + t6; p[48] = a1 - t6;
        p[16] = a2 + t5; p[40] = a2 - t5; p[32] = a3 + t4; p[24] = a3 - t4;
    }
    for (int y = 0; y < 8; y++, b += 8, o += os) {
        int32_t dc = b[0] + 128 + (128 << 8);
        if (!(b[1] | b[2] | b[3] | b[4] | b[5] | b[6] | b[7])) {
            uint32_t v = clamp(dc >> 8);
            v |= v << 8; v |= v << 16;
            ((uint32_t *)(void *)o)[0] = v; ((uint32_t *)(void *)o)[1] = v;
            continue;
        }
        int32_t t0 = dc + b[4], t1 = dc - b[4], t3 = b[2] + b[6], t2 = MUL(b[2] - b[6], C1414) - t3;
        int32_t a0 = t0 + t3, a3 = t0 - t3, a1 = t1 + t2, a2 = t1 - t2;
        int32_t z13 = b[5] + b[3], z10 = b[5] - b[3], z11 = b[1] + b[7], z12 = b[1] - b[7];
        int32_t t7 = z11 + z13, t11 = MUL(z11 - z13, C1414), z5 = MUL(z10 + z12, C1847);
        int32_t t10 = MUL(z12, C1082) - z5, t12 = z5 - MUL(z10, C2613);
        int32_t t6 = t12 - t7, t5 = t11 - t6, t4 = t10 + t5;
        o[0] = clamp((a0 + t7) >> 8); o[7] = clamp((a0 - t7) >> 8);
        o[1] = clamp((a1 + t6) >> 8); o[6] = clamp((a1 - t6) >> 8);
        o[2] = clamp((a2 + t5) >> 8); o[5] = clamp((a2 - t5) >> 8);
        o[4] = clamp((a3 + t4) >> 8); o[3] = clamp((a3 - t4) >> 8);
    }
}

/* ------------------------------------------------------------ the colours */
#define OFF 256
static struct {
    int bpp, swap, bright, contrast, color;                  /* made for these; bpp 0: not yet */
    int16_t rv[256], gu[256], gv[256], bu[256];
    uint16_t r16[3 * OFF], g16[3 * OFF], b16[3 * OFF];
    uint32_t r32[3 * OFF], g32[3 * OFF], b32[3 * OFF];
} T;

static int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The picture's settings are in here too, for every camera alike (some take
 * them and do nothing): color stretches the colour differences, 0 .. 2 times;
 * contrast stretches around the middle grey, a third to three times;
 * brightness moves by up to half the range. */
static void tables(int bpp, int swap, const mj_view_t *w)
{
    int bright = within(w->bright, -50, 50), contrast = within(w->contrast, -50, 50), color = within(w->color, -50, 50);
    if (T.bpp == bpp && T.swap == swap && T.bright == bright && T.contrast == contrast && T.color == color) return;
    int gain = contrast >= 0 ? 256 + 512 * contrast / 50 : 256 * 50 / (50 - 2 * contrast);        /* of 256 */
    for (int i = 0; i < 256; i++) {
        int c = (i - 128) * (50 + color) / 50;
        T.rv[i] = (int16_t)(OFF + ((91881 * c + 32768) >> 16));
        T.bu[i] = (int16_t)(OFF + ((116130 * c + 32768) >> 16));
        T.gu[i] = (int16_t)(OFF - ((22554 * c) >> 16));
        T.gv[i] = (int16_t)(-((46802 * c) >> 16));
        /* twice the colour would leave the tables below, and is long past white or black there */
        T.rv[i] = (int16_t)within(T.rv[i], OFF - 240, OFF + 240);
        T.bu[i] = (int16_t)within(T.bu[i], OFF - 240, OFF + 240);
        T.gu[i] = (int16_t)within(T.gu[i], OFF - 80, OFF + 80);
        T.gv[i] = (int16_t)within(T.gv[i], -160, 160);
    }
    for (int i = 0; i < 3 * OFF; i++) {
        int v = i - OFF;
        if (gain != 256 || bright) v = 128 + bright * 128 / 50 + ((v - 128) * gain >> 8);
        int g = bpp == 16 ? 2 * v - 3 : 2 * v;               /* the dither (0 .. 7) suits 5 bits: 1.5 too much for 6 */
        v = v < 0 ? 0 : v > 255 ? 255 : v;
        g = g < 0 ? 0 : g > 510 ? 255 : g / 2;
        int v5 = v * 31 / 255;
        T.r16[i] = (uint16_t)(swap ? v5 : v5 << 11);
        T.b16[i] = (uint16_t)(swap ? v5 << 11 : v5);
        T.g16[i] = (uint16_t)(g * 63 / 255 << 5);
        T.r32[i] = (uint32_t)v << (swap ? 0 : 16);
        T.b32[i] = (uint32_t)v << (swap ? 16 : 0);
        T.g32[i] = (uint32_t)g << 8;
    }
    T.bpp = bpp; T.swap = swap; T.bright = bright; T.contrast = contrast; T.color = color;
}

static const uint8_t DITHER[4][4] = { { 0, 4, 1, 5 }, { 6, 2, 7, 3 }, { 1, 5, 0, 4 }, { 7, 3, 6, 2 } };

/* one MCU's w x h pixels (h16, v16: the colours are half as fine that way);
 * the pixels go dx, dy (in pixels, bytes) apart, so the picture can stand on
 * its head */
#define CONV(NAME, PIX, R, G, B, D) \
static void NAME(const uint8_t *y, const uint8_t *u, const uint8_t *v, int hs, int vs, uint8_t *out, int dx, int dy, int w, int h) \
{ \
    for (int j = 0; j < h; j++, y += 16, out += dy) { \
        const uint8_t *cu = u + (j >> vs) * 8, *cv = v + (j >> vs) * 8, *yy = y, *d = DITHER[j & 3]; \
        PIX *o = (PIX *)(void *)out; \
        if (hs) \
            for (int i = 0; i < w; i += 2, yy += 2) { \
                int a = *cu++, b = *cv++; \
                const PIX *r = R + T.rv[b], *g = G + T.gu[a] + T.gv[b], *bl = B + T.bu[a]; \
                int p = yy[0] + (D ? d[i & 2] : 0), q = yy[1] + (D ? d[(i & 2) + 1] : 0); \
                *o = (PIX)(r[p] | g[p] | bl[p]); o += dx; \
                *o = (PIX)(r[q] | g[q] | bl[q]); o += dx; \
            } \
        else \
            for (int i = 0; i < w; i++) { \
                int a = *cu++, b = *cv++, p = *yy++ + (D ? d[i & 3] : 0); \
                *o = (PIX)(R[T.rv[b] + p] | G[T.gu[a] + T.gv[b] + p] | B[T.bu[a] + p]); o += dx; \
            } \
    } \
}
CONV(conv16, uint16_t, T.r16, T.g16, T.b16, 1)
CONV(conv32, uint32_t, T.r32, T.g32, T.b32, 0)

/* an MCU that is not wholly inside, or not 1 : 1; x, y: its place in the picture */
static void place(const mj_view_t *v, const uint32_t *px, int x, int y, int w, int h)
{
    int s = v->step, z = v->zoom;
    for (int j = y % s ? s - y % s : 0; j < h; j += s) {
        int wy = ((y + j) / s - v->y0) * z;
        for (int zy = 0; zy < z; zy++, wy++) {
            if (wy < 0 || wy >= v->h) continue;
            int oy = v->turn ? v->h - 1 - wy : wy;
            uint8_t *line = (uint8_t *)v->px + (long)oy * v->stride;
            for (int i = x % s ? s - x % s : 0; i < w; i += s) {
                int wx = ((x + i) / s - v->x0) * z;
                uint32_t c = v->bpp == 16 ? ((const uint16_t *)px)[j * 16 + i] : px[j * 16 + i];
                for (int zx = 0; zx < z; zx++, wx++) {
                    if (wx < 0 || wx >= v->w) continue;
                    int ox = v->turn ? v->w - 1 - wx : wx;
                    if (v->bpp == 16) ((uint16_t *)(void *)line)[ox] = (uint16_t)c;
                    else ((uint32_t *)(void *)line)[ox] = c;
                }
            }
        }
    }
}

/* the scan without its stuffed zeros, up to a marker (*mark, 0: the end) */
static size_t unstuff(const uint8_t *s, const uint8_t *e, uint8_t *o, const uint8_t **next, int *mark)
{
    uint8_t *o0 = o;
    *mark = 0;
    while (s < e) {
        const uint8_t *f = memchr(s, 0xff, (size_t)(e - s));
        size_t n = (size_t)((f ? f : e) - s);
        memcpy(o, s, n);
        o += n;
        s += n;
        if (!f) break;
        while (s + 1 < e && s[1] == 0xff) s++;
        if (s + 1 >= e) { s = e; break; }
        if (!s[1]) { *o++ = 0xff; s += 2; continue; }
        *mark = s[1];
        s += 2;
        break;
    }
    *next = s;
    return (size_t)(o - o0);
}

int mj_decode(const uint8_t *d, size_t n, const mj_view_t *v, mj_info_t *info)
{
    static mj_t m;
    static uint8_t *raw;
    static size_t raw_n;
    static uint32_t bl[64], yb[64], ub[16], vb[16], px[256];     /* (words: aligned) */
    mj_info_t nowhere;
    if (!info) info = &nowhere;
    memset(info, 0, sizeof *info);
    m.restart = 0;
    m.qset = 0;
    m.dc[0].set = m.dc[1].set = m.ac[0].set = m.ac[1].set = 0;
    if (header(&m, d, n, 0)) return -1;
    if (!m.dc[0].set && !m.ac[0].set) dht(&m, STD_DHT + 4, sizeof STD_DHT - 4);
    for (int c = 0; c < m.nc; c++)
        if (!(m.qset >> m.c[c].tq & 1) || !m.dc[m.c[c].td].set || !m.ac[m.c[c].ta].set) return -1;
    if (raw_n < m.scan_n) {
        uint8_t *q = realloc(raw, m.scan_n + 4096);
        if (!q) return -1;
        raw = q;
        raw_n = m.scan_n + 4096;
    }
    int bpp = v->bpp == 16 ? 16 : 32, bytes = bpp / 8;
    tables(bpp, !!v->swap, v);
    int mw = 8 * m.hm, mh = 8 * m.vm, nx = (m.w + mw - 1) / mw, ny = (m.h + mh - 1) / mh;
    info->w = m.w; info->h = m.h;
    info->mcus = nx * ny;
    /* the picture's part in the window */
    int xa = v->x0 * v->step, ya = v->y0 * v->step;
    int xe = (v->x0 + (v->w + v->zoom - 1) / v->zoom) * v->step, ye = (v->y0 + (v->h + v->zoom - 1) / v->zoom) * v->step;
    int plain = v->step == 1 && v->zoom == 1;
    const uint8_t *next = m.scan, *end = m.scan + m.scan_n;
    int mark = 0;
    if (m.nc == 1) { memset(ub, 128, sizeof ub); memset(vb, 128, sizeof vb); }
    for (int k = 0; k < info->mcus; k++) {
        if (!k || (m.restart && k % m.restart == 0)) {
            if (k && (mark < 0xd0 || mark > 0xd7)) return 1;
            m.p = raw;
            m.e = raw + unstuff(next, end, raw, &next, &mark);
            m.buf = 0; m.bits = 0; m.over = 0;
            for (int c = 0; c < m.nc; c++) m.c[c].pred = 0;
        }
        int x = k % nx * mw, y = k / nx * mh;
        int w = m.w - x < mw ? m.w - x : mw, h = m.h - y < mh ? m.h - y : mh;
        int seen = x < xe && x + w > xa && y < ye && y + h > ya;
        for (int c = 0; c < m.nc; c++) {
            comp_t *q = &m.c[c];
            for (int j = 0; j < q->v; j++)
                for (int i = 0; i < q->h; i++) {
                    int last = block(&m, q, seen ? (int32_t *)bl : NULL);
                    if (last < 0) return 1;
                    if (!seen) continue;
                    if (!c) idct((int32_t *)bl, last, (uint8_t *)yb + j * 128 + i * 8, 16);
                    else idct((int32_t *)bl, last, (uint8_t *)(c == 1 ? ub : vb), 8);
                }
        }
        if (m.over * 8 > m.bits) return 1;                   /* read past the end */
        info->good = k + 1;
        if (!seen) continue;
        int in = plain && x >= xa && x + w <= xe && y >= ya && y + h <= ye && !(w & (m.hm - 1));
        uint8_t *o = (uint8_t *)px;
        int dx = 1, dy = 16 * bytes;
        if (in) {
            int ox = x - xa, oy = y - ya;
            dy = v->stride;
            if (v->turn) { ox = v->w - 1 - ox; oy = v->h - 1 - oy; dx = -1; dy = -dy; }
            o = (uint8_t *)v->px + (long)oy * v->stride + ox * bytes;
        }
        (bpp == 16 ? conv16 : conv32)((uint8_t *)yb, (uint8_t *)ub, (uint8_t *)vb, m.hm == 2, m.vm == 2, o, dx, dy, in ? w : mw, h);
        if (!in) place(v, px, x, y, w, h);
    }
    info->left = (int)(m.e - m.p) + m.bits / 8;
    return 0;
}
