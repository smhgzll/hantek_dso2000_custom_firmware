/* mjpeg_dec.c - mjpeg.c on a PC, for tests/cam/test_mjpeg.py:
 *   mjpeg_dec dec FILE BPP STEP ZOOM TURN X0 Y0 W H [BRIGHT CONTRAST COLOR]
 *                                                     the window's pixels to stdout, "rc w h mcus good left" to stderr
 *   mjpeg_dec fuzz FILE N                              N damaged copies: it must not crash
 *   mjpeg_dec time FILE N                              pictures a second on this PC
 *   mjpeg_dec tables FILE                              the picture with the standard tables put in, to stdout */
#include "../../src/dsomod/mjpeg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    FILE *f = fopen(argv[2], "rb");
    if (!f) return 2;
    static uint8_t d[4 << 20];
    size_t n = fread(d, 1, sizeof d, f);
    fclose(f);
    mj_info_t i;
    if (!strcmp(argv[1], "tables")) {
        size_t len, at;
        const uint8_t *t = mj_tables(d, n, &len, &at);
        if (at) { fwrite(d, 1, at, stdout); fwrite(t, 1, len, stdout); }
        fwrite(d + at, 1, n - at, stdout);
        return 0;
    }
    if (!strcmp(argv[1], "dec")) {
        int a[11] = { 0 };
        for (int k = 0; k < 11 && 3 + k < argc; k++) a[k] = atoi(argv[3 + k]);
        mj_view_t v = { .bpp = a[0], .step = a[1], .zoom = a[2], .turn = a[3], .x0 = a[4], .y0 = a[5], .w = a[6], .h = a[7],
                        .bright = a[8], .contrast = a[9], .color = a[10] };
        v.stride = v.w * v.bpp / 8;
        uint8_t *px = calloc((size_t)v.h + 2, (size_t)v.stride);         /* a line before and after: must stay 0 */
        v.px = px + v.stride;
        int r = mj_decode(d, n, &v, &i);
        fprintf(stderr, "%d %d %d %d %d %d\n", r, i.w, i.h, i.mcus, i.good, i.left);
        for (int k = 0; k < v.stride; k++) if (px[k] || px[(size_t)(v.h + 1) * (size_t)v.stride + (size_t)k]) { fprintf(stderr, "wrote outside\n"); return 1; }
        fwrite(v.px, (size_t)v.stride, (size_t)v.h, stdout);
        return 0;
    }
    int N = atoi(argv[3]), w = 0, h = 0;
    if (mj_size(d, n, &w, &h)) return 1;
    uint8_t *px = malloc(640 * 480 * 2);
    mj_view_t v = { .px = px, .stride = 1280, .bpp = 16, .w = 640, .h = 480, .step = 1, .zoom = 1 };
    if (!strcmp(argv[1], "time")) {
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        for (int k = 0; k < N; k++) mj_decode(d, n, &v, &i);
        clock_gettime(CLOCK_MONOTONIC, &b);
        printf("%.0f pictures/s\n", N / ((double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) * 1e-9));
        return 0;
    }
    int res[3] = { 0, 0, 0 };
    uint8_t *q = malloc(n);
    srand(1);
    for (int k = 0; k < N; k++) {
        size_t m = n;
        memcpy(q, d, n);
        for (int j = rand() % 20; j >= 0; j--) q[(size_t)rand() % (k & 1 ? n : 700 < n ? 700 : n)] = (uint8_t)rand();
        if (k % 3 == 0) m = (size_t)rand() % n;
        if (k % 5 == 0) { size_t at = (size_t)rand() % n, len = 1012; if (at + len < m) { memmove(q + at, q + at + len, m - at - len); m -= len; } }
        uint8_t *e = malloc(m ? m : 1);                                 /* its own piece of memory: reading past it is found */
        memcpy(e, q, m);
        mj_view_t u = v;
        u.step = 1 << rand() % 3; u.zoom = 1 << rand() % 3; u.turn = rand() & 1; u.x0 = rand() % 900 - 100; u.y0 = rand() % 700 - 100;
        u.bright = rand() % 121 - 60; u.contrast = rand() % 121 - 60; u.color = rand() % 121 - 60;
        res[mj_decode(e, m, &u, &i) + 1]++;
        free(e);
    }
    printf("%d whole, %d broken off, %d not a picture\n", res[1], res[2], res[0]);
    return 0;
}
