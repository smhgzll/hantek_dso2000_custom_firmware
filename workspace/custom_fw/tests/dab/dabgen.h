/* dabgen.h - a made-up DAB block (EN 300 401, transmission mode I) for the
 * tests and for the emulator's antenna (hantek-dso-fpga.c, air kind dab): its
 * list of stations is real, its sound is noise, or what a test makes of it
 * (dg_frames(), msc: the 55296 bits of a part of 24 ms). Written from the standard's
 * side of the sender, apart from dab.c, so that the two check each other;
 * only the reference symbol's table is the same one. Floating point: PC only.
 */
#pragma once
#include <complex.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DG_T 2048
#define DG_G 504
#define DG_NULL 2656
#define DG_FRAME 196608
#define DG_K 1536
#define DG_FRAMES 4                         /* they repeat after so many: sixteen of the list's groups */

typedef struct { uint32_t sid; const char *name; int sub, start, size, kbps, plus, pty, lang; } dg_srv_t;
typedef struct { int eid; const char *name; int nsrv; const dg_srv_t *srv; } dg_ens_t;

static inline int dg_crc(const uint8_t *b, int n)
{
    int c = 0xffff;
    for (int i = 0; i < n; i++) for (int j = 7; j >= 0; j--) { int f = (c >> 15 ^ b[i] >> j) & 1; c = (c << 1 & 0xffff) ^ (f ? 0x1021 : 0); }
    return c ^ 0xffff;
}

/* one block of the list being filled: room for 30 bytes */
typedef struct { uint8_t b[32]; int n; } dg_fib_t;
static inline int dg_put(dg_fib_t *f, int type, const uint8_t *b, int n)
{
    if (f->n + 1 + n > 30) return 0;
    f->b[f->n++] = (uint8_t)(type << 5 | n);
    memcpy(f->b + f->n, b, (size_t)n);
    f->n += n;
    return 1;
}
static inline void dg_end(dg_fib_t *f)
{
    if (f->n < 30) { f->b[f->n] = 0xff; memset(f->b + f->n + 1, 0, (size_t)(29 - f->n)); }
    int c = dg_crc(f->b, 30);
    f->b[30] = (uint8_t)(c >> 8); f->b[31] = (uint8_t)c;
}
static inline void dg_label(dg_fib_t *f, int ext, uint32_t id, const char *t)
{
    uint8_t b[24]; int n = 0;
    b[n++] = (uint8_t)ext;
    if (ext == 5) { b[n++] = (uint8_t)(id >> 24); b[n++] = (uint8_t)(id >> 16); }
    b[n++] = (uint8_t)(id >> 8); b[n++] = (uint8_t)id;
    size_t l = strlen(t);
    for (size_t i = 0; i < 16; i++) b[n++] = i < l ? (uint8_t)t[i] : ' ';
    b[n++] = 0xff; b[n++] = 0;              /* the first eight letters are the short name */
    dg_put(f, 1, b, n);
}

/* the twelve blocks of frame no: the multiplex in every group's first ones, the names take turns */
static inline void dg_list(const dg_ens_t *e, int no, uint8_t out[4][96])
{
    for (int g = 0; g < 4; g++) {
        int cif = no * 4 + g;
        dg_fib_t f[3] = { { { 0 }, 0 }, { { 0 }, 0 }, { { 0 }, 0 } };
        uint8_t b[30]; int n = 0;
        b[n++] = 0; b[n++] = (uint8_t)(e->eid >> 8); b[n++] = (uint8_t)e->eid; b[n++] = (uint8_t)(cif / 250 & 31); b[n++] = (uint8_t)(cif % 250);
        dg_put(&f[0], 0, b, n);
        int a = g * 3 % (e->nsrv ? e->nsrv : 1);
        n = 0; b[n++] = 1;                  /* where the sound lies: EEP 3-A or, for the old kind, 128 kbit/s at level 3 */
        for (int i = 0; i < 4 && i < e->nsrv; i++) {
            const dg_srv_t *s = &e->srv[(a + i) % e->nsrv];
            b[n++] = (uint8_t)(s->sub << 2 | s->start >> 8); b[n++] = (uint8_t)s->start;
            if (s->plus) { b[n++] = (uint8_t)(0x80 | 2 << 2 | s->size >> 8); b[n++] = (uint8_t)s->size; }
            else b[n++] = 35;
        }
        dg_put(&f[0], 0, b, n);
        n = 0; b[n++] = 2;                  /* which station has which */
        for (int i = 0; i < 4 && i < e->nsrv; i++) {
            const dg_srv_t *s = &e->srv[(a + i) % e->nsrv];
            b[n++] = (uint8_t)(s->sid >> 8); b[n++] = (uint8_t)s->sid; b[n++] = 1;
            b[n++] = s->plus ? 63 : 0; b[n++] = (uint8_t)(s->sub << 2 | 2);
        }
        dg_put(&f[1], 0, b, n);
        if (g == 1) { uint8_t t[4] = { 9, 6, 0xe3, 1 }; dg_put(&f[1], 0, t, 4); }     /* three hours from UTC */
        if (g == 2) {                       /* 2026-12-23, 11:42:07 UTC */
            uint32_t v = 61397u << 14 | 1u << 11 | 11u << 6 | 42;
            uint8_t t[7] = { 10, (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v, 7 << 2, 0 };
            dg_put(&f[1], 0, t, 7);
        }
        if (g == 3 || g == 0) {
            const dg_srv_t *s = &e->srv[(no * 2 + (g == 3)) % e->nsrv];
            uint8_t t[6] = { 17, (uint8_t)(s->sid >> 8), (uint8_t)s->sid, 0x20, (uint8_t)s->lang, (uint8_t)s->pty };
            dg_put(&f[1], 0, t, 6);
        }
        int k = cif % (e->nsrv + 1);
        if (!k) dg_label(&f[2], 0, (uint32_t)e->eid, e->name);
        else dg_label(&f[2], 1, e->srv[k - 1].sid, e->srv[k - 1].name);
        for (int i = 0; i < 3; i++) { dg_end(&f[i]); memcpy(out[g] + 32 * i, f[i].b, 32); }
    }
}

/* a Fourier transform backwards, 2048 points */
static inline void dg_ifft(float complex *x)
{
    for (int i = 1, j = 0; i < DG_T; i++) { int b = DG_T >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b; if (i < j) { float complex t = x[i]; x[i] = x[j]; x[j] = t; } }
    for (int l = 2; l <= DG_T; l <<= 1)
        for (int k = 0; k < l / 2; k++) {
            float complex w = cexpf(2 * (float)M_PI * I * (float)k / (float)l);
            for (int i = k; i < DG_T; i += l) { float complex t = w * x[i + l / 2]; x[i + l / 2] = x[i] - t; x[i] += t; }
        }
}

/* the reference symbol in quarter turns, and the carriers' order: dab.c's dab_tables() */
typedef void (*dg_tables_t)(int16_t *car, uint8_t *ref);

/* frames at 2.048 MSa/s, rms 1 in the symbols; free() it */
static inline float complex *dg_frames(const dg_ens_t *e, dg_tables_t tables, unsigned seed, int frames, void (*msc)(void *who, int cif, uint8_t *bits), void *who)
{
    float complex *z = calloc((size_t)frames * DG_FRAME, sizeof *z), y[DG_T], x[DG_T];
    int16_t car[DG_K]; uint8_t ref[DG_T];
    static uint8_t bits[75 * 2 * DG_K];
    if (!z) return NULL;
    tables(car, ref);
    for (int no = 0; no < frames; no++) {
        uint8_t l[4][96];
        dg_list(e, no, l);
        int k = 0;
        for (int g = 0; g < 4; g++) {
            int r[9] = { 1, 1, 1, 1, 1, 1, 1, 1, 1 }, s[7] = { 0 }, t = 0;
            for (int i = 0; i < 774; i++) {
                int d = 0;
                if (i < 768) {
                    int p = r[8] ^ r[4];
                    for (int j = 8; j; j--) r[j] = r[j - 1];
                    r[0] = p;
                    d = (l[g][i >> 3] >> (7 - (i & 7)) & 1) ^ p;
                }
                for (int j = 6; j; j--) s[j] = s[j - 1];
                s[0] = d;
                int c[4] = { s[0] ^ s[2] ^ s[3] ^ s[5] ^ s[6], s[0] ^ s[1] ^ s[2] ^ s[3] ^ s[6], s[0] ^ s[1] ^ s[4] ^ s[6], 0 };
                /* 21 times 128 coded bits with 24 of 32 sent, 3 times 128 with 23, the last 24 with every second pair */
                int keep = t < 21 * 128 ? 3 : t < 24 * 128 ? (t % 32 == 28 ? 2 : 3) : 2;
                for (int j = 0; j < keep; j++) bits[k++] = (uint8_t)c[j];
                t += 4;
            }
        }
        for (; k < (int)sizeof bits; k++) { seed = seed * 1103515245u + 12345; bits[k] = seed >> 16 & 1; }
        if (msc) for (int i = 0; i < 4; i++) msc(who, 4 * no + i, bits + 9216 + 55296 * i);
        float complex *o = z + no * DG_FRAME + DG_NULL;
        for (int i = 0; i < DG_T; i++) y[i] = ref[i] < 4 ? (float complex[4]){ 1, I, -1, -I }[ref[i]] : 0;
        for (int s = 0; s < 76; s++) {
            if (s) {
                const uint8_t *b = bits + (s - 1) * 2 * DG_K;
                for (int i = 0; i < DG_K; i++) y[car[i] & (DG_T - 1)] *= ((b[i] ? -1.f : 1.f) + (b[i + DG_K] ? -1.f : 1.f) * I) * (float)M_SQRT1_2;
            }
            memcpy(x, y, sizeof x);
            dg_ifft(x);
            for (int i = 0; i < DG_T; i++) x[i] /= sqrtf(DG_K);
            memcpy(o, x + DG_T - DG_G, DG_G * sizeof *x);
            memcpy(o + DG_G, x, sizeof x);
            o += DG_T + DG_G;
        }
    }
    return z;
}

/* DG_FRAMES of them: they repeat after that */
static inline float complex *dg_make(const dg_ens_t *e, dg_tables_t tables, unsigned seed) { return dg_frames(e, tables, seed, DG_FRAMES, NULL, NULL); }

/* its value at t seconds, between the pairs */
static inline float complex dg_atn(const float complex *z, double t, int frames)
{
    static float h[257][16];
    if (h[0][7] == 0)
        for (int p = 0; p <= 256; p++)
            for (int i = 0; i < 16; i++) {
                double u = i - 7 - p / 256.0;
                h[p][i] = (float)((fabs(u) < 1e-9 ? 1 : sin(M_PI * u) / (M_PI * u)) * (0.5 + 0.5 * cos(M_PI * u / 8.5)));
            }
    double x = t * 2048000;
    long long n = (long long)floor(x);
    int p = (int)((x - (double)n) * 256 + 0.5);
    int all = frames * DG_FRAME, m = (int)(((n - 7) % all + all) % all);
    float re = 0, im = 0;
    for (int i = 0; i < 16; i++, m++) {
        if (m == all) m = 0;
        re += h[p][i] * crealf(z[m]); im += h[p][i] * cimagf(z[m]);
    }
    return re + im * I;
}
static inline float complex dg_at(const float complex *z, double t) { return dg_atn(z, t, DG_FRAMES); }
