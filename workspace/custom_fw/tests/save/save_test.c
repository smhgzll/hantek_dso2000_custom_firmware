// SPDX-License-Identifier: GPL-2.0-or-later
/* save_test.c - make test-save: src/dsomod/savefmt.h on the PC. The times and
 * volts of a CSV file against sprintf; pictures are written to DIR for
 * run.sh, which reads them back with another program. */
#include "savefmt.h"
#include <zlib.h>
#include <math.h>

static int put(void *f, const void *p, uint32_t n) { return fwrite(p, 1, n, f) == n ? 0 : -1; }
static int bad;

static void times(double rate, uint64_t from, int n)
{
    sf_time_t t;
    sf_time_start(&t, rate);
    if (from) sf_time_at(&t, from);
    for (int i = 0; i < n; i++) {
        char a[40] = "", b[40];
        uint64_t k = t.i;
        a[sf_time_next(&t, a)] = 0;
        snprintf(b, sizeof b, "%0.6e", (double)k / rate);
        if (!strcmp(a, b)) continue;
        /* exactly between two last digits the double decides: either is right */
        double x = (double)k / rate, d = fabs(strtod(a, NULL) - x) - fabs(strtod(b, NULL) - x);
        if (fabs(d) > x * 1e-13 && bad++ < 10) printf("FAIL time %llu / %g: %s, sprintf %s\n", (unsigned long long)k, rate, a, b);
    }
}

static void volts(int off, int64_t scale, int ch2)
{
    static sf_volts_t a, b;
    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    a.off = off; a.scale = scale; a.div = 25; b.off = -off; b.scale = scale * 3; b.div = 25;
    sf_volts_t *c[2] = { &a, &b };
    sf_time_t t; sf_time_start(&t, 125e6);
    int16_t r1[1], r2[1]; const int16_t *raw[2] = { r1, r2 };
    for (int i = 0; i < 20000; i++) {
        r1[0] = (int16_t)(rand() % 70 ? rand() % 512 - 256 : rand()); r2[0] = (int16_t)(rand() % 300);
        char x[128], y[160];
        double tm = (double)t.i / 125e6;
        x[sf_line(x, &t, c, raw, 1 + ch2, 0)] = 0;
        int n = snprintf(y, sizeof y, "%0.6e,%0.12lf, ", tm, (double)(r1[0] - off) * (double)scale / 25. / 1e6);
        if (ch2) n += snprintf(y + n, sizeof y - (size_t)n, "%0.12lf, ", (double)(r2[0] + off) * (double)(scale * 3) / 25. / 1e6);
        strcpy(y + n - 2, "\n");
        if (strcmp(x, y) && bad++ < 10) printf("FAIL line %s     sprintf %s", x, y);
    }
}

int main(int argc, char **argv)
{
    static const double R[] = { 1e9, 5e8, 2.5e8, 1.25e8, 1e8, 6.25e7, 5e7, 2e7, 12.5e6, 1e6, 156250, 40000, 4000, 800, 40, 8, 1, 3, 7e8, 0.4, 312.5 };
    for (unsigned i = 0; i < sizeof R / sizeof R[0]; i++) {
        times(R[i], 0, 1200000);
        times(R[i], 7990000, 20000);
    }
    printf("times: %u rates x 1.22 million samples%s\n", (unsigned)(sizeof R / sizeof R[0]), bad ? "" : " ok");
    int b0 = bad;
    volts(0, 500, 0); volts(-37, 2000000, 1); volts(100, 10000000000ll, 1); volts(12, 20000, 1);
    printf("lines: 4 x 20000%s\n", bad == b0 ? " ok" : "");

    /* pictures: few colours, many colours, exactly 256 and 257 colours, a size that needs padding */
    static const sf_zlib_t z = { (void *)deflateInit2_, (void *)deflate, (void *)deflateEnd, (void *)crc32 };
    for (int k = 0; argc > 1 && k < 6; k++) {
        int w = k == 4 ? 333 : 800, h = k == 4 ? 77 : 480;
        uint32_t *p = malloc((size_t)w * (size_t)h * 4), x = k == 5 ? 0xffffff : 0;
        for (int i = 0; i < w * h; i++) {
            int X = i % w, Y = i / w, c = k == 2 ? 256 : 257;
            p[i] = 0xff000000u | (k == 0 || k == 5 ? (X % 50 == 0 || Y % 50 == 0 ? 0x404040u : fabs(240 + 200 * sin(X / 60.) - Y) < 2 ? 0x00ffffu : 0x101820u)
                 : k == 1 ? (uint32_t)(X * 255 / w) | (uint32_t)(Y * 255 / h) << 8 | (uint32_t)((X ^ Y) & 0xf8) << 16
                 : k == 4 ? (uint32_t)rand() & 0xffffff : (uint32_t)(i % c) * 0x10305u);
        }
        char fn[300];
        for (int png = 0; png < 2; png++) {
            snprintf(fn, sizeof fn, "%s/t%d.%s", argv[1], k, png ? "png" : "bmp");
            FILE *f = fopen(fn, "wb");
            if (!f || (png ? sf_png(p, w, h, x, &z, put, f) : sf_bmp(p, w, h, x, put, f))) { printf("FAIL %s\n", fn); bad++; }
            if (f) fclose(f);
        }
        snprintf(fn, sizeof fn, "%s/t%d.rgb", argv[1], k);
        FILE *f = fopen(fn, "wb");
        for (int i = 0; f && i < w * h; i++) { uint32_t c = p[i] ^ x; uint8_t b[3] = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16) }; fwrite(b, 3, 1, f); }
        if (f) fclose(f);
        free(p);
    }
    return bad != 0;
}
