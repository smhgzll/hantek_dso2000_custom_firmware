/* pcol_arm.c - pcol.c against libanolis's own code, pixel by pixel.
 * An ARM program: pcol_arm LIBANOLIS [ROUNDS] on the scope or under qemu-arm.
 * The library's code is mapped, not loaded: the two functions call nothing
 * outside their own text. */
#define PCOL_TEST
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "pcol.c"

static uint32_t seed = 12345;
static uint32_t rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }
static int between(int a, int b) { return a + (int)(rnd() % (unsigned)(b - a + 1)); }

typedef struct { unsigned n, sum; } asked_t;
/* like phoenix's: refuses some dots, moves some, changes the colour */
static int asked(void *arg, int chn, int *x, int *y, uint32_t *colour)
{
    asked_t *a = arg;
    a->n++;
    a->sum = a->sum * 31 + (unsigned)(chn * 7 + *x * 1009 + *y * 13) + (*colour & 0xffff);
    unsigned r = a->sum >> 5;
    if (r % 7 == 0) return -1;
    if (r % 5 == 0) *y += (int)(r % 11) - 5;
    if (r % 13 == 0) *(uint16_t *)colour = (uint16_t)r;
    return 0;
}

#define W 768
#define H 400
#define PAD 40
static uint16_t A[(H + 2 * PAD) * W], B[(H + 2 * PAD) * W];
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

int main(int argc, char **argv)
{
    int fd = open(argc > 1 ? argv[1] : "libanolis.so.0", O_RDONLY), rounds = argc > 2 ? atoi(argv[2]) : 3000, bad = 0;
    uint8_t *lib = mmap(0, 0x92000, PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, 0);
    if (fd < 0 || lib == MAP_FAILED) { puts("no library"); return 2; }
    void (*col)(void *, int, int, int, uint32_t) = (void *)(lib + F_COLUMN);
    int (*dots)(void *, int, const int16_t *, int, uint32_t) = (void *)(lib + F_DOTS);
    char *plot = calloc(1, 0x6a000);
    space_t sp[2];
    static const double S[] = { 1, 1, 1, 0.5, 2, 1.28, 0.75, 3, 0.1, 1.0000001, 0.9999999, 0, 2.5 };
    unsigned pixels = 0, ndot = 0, asks = 0;
    double t_old = 0, t_new = 0;
    for (int r = 0; r < rounds && bad < 5; r++) {
        int w = between(0, 3) ? 760 : between(20, W), h = between(0, 3) ? 400 : between(10, H), chn = between(0, 8), own = between(0, 3) != 0;
        for (int i = 0; i < 2; i++) {
            space_t *s = &sp[i];
            s->xs = S[rnd() % 13]; s->ys = S[rnd() % 13];
            s->cx = w / 2; s->cy = between(0, 5) ? h / 2 : between(-50, h + 50);
            s->y0 = between(0, 2) ? 0 : between(-20, h); s->y1 = between(0, 2) ? h - 1 : between(0, h + 20);
            s->x0 = between(0, 2) ? 0 : between(-10, w); s->x1 = w - 1; s->dot0 = s->dot1 = 0;
        }
        AT(plot, P_W, int32_t) = w; AT(plot, P_H, int32_t) = h; AT(plot, P_CUR, int32_t) = chn;
        AT(plot, P_DS_DEF, space_t) = sp[1];
        for (int i = 0; i < 9; i++) ((space_t **)(void *)(plot + P_DS))[i] = i == chn && own ? &sp[0] : NULL;
        int cb = between(0, 2) == 0;
        AT(plot, P_DOT_CB, dot_cb_t) = cb ? asked : NULL;
        asked_t a = { 0, 1 }, b = { 0, 1 };
        int kind = between(0, 1), n = between(0, 300), x = between(-20, w + 20), wild = between(0, 9) == 0;
        static int16_t d[300];
        int amp = wild ? 32767 : between(1, 260);
        for (int i = 0; i < n; i++) d[i] = (int16_t)between(-amp, amp);
        int lo = between(-amp, amp), hi = between(-3, wild ? 3000 : 400) + lo;
        uint32_t c = rnd() & 0xffff;
        memset(A, 0x55, sizeof A); memcpy(B, A, sizeof A);
        AT(plot, P_PIX, uint16_t *) = A + PAD * W; AT(plot, P_DOT_ARG, void *) = &a;
        double t0 = ms();
        if (kind) dots(plot, x, d, n, c); else col(plot, x, hi, lo, c);
        double t1 = ms();
        AT(plot, P_PIX, uint16_t *) = B + PAD * W; AT(plot, P_DOT_ARG, void *) = &b;
        if (kind) pcol_dots(plot, x, d, n, c); else pcol_column(plot, x, hi, lo, c);
        double t2 = ms();
        t_old += t1 - t0; t_new += t2 - t1;
        for (unsigned i = 0; i < sizeof A / 2; i++) pixels += A[i] != 0x5555;
        ndot += kind; asks += a.n;
        if (memcmp(A, B, sizeof A) || a.n != b.n || a.sum != b.sum) {
            bad++;
            printf("FAIL round %d: kind %d cb %d w %d h %d x %d lo %d hi %d n %d xs %g ys %g asks %u/%u\n", r, kind, cb, w, h, x, lo, hi, n,
                   (own ? sp[0] : sp[1]).xs, (own ? sp[0] : sp[1]).ys, a.n, b.n);
        }
    }
    printf("%s %d rounds (%u of dots), %u pixels, %u questions; libanolis %.0f ms, here %.0f ms\n", bad ? "FAIL" : "ok  ", rounds, ndot, pixels, asks, t_old, t_new);
    /* a band over the whole picture, as phoenix draws noise: one scale */
    space_t *s = &sp[0];
    *s = (space_t){ 380, 200, 1.0, 1.0, 0, 399, 0, 0, 0, 759 };
    AT(plot, P_W, int32_t) = 760; AT(plot, P_H, int32_t) = 400; AT(plot, P_CUR, int32_t) = 0; AT(plot, P_DOT_CB, dot_cb_t) = NULL;
    ((space_t **)(void *)(plot + P_DS))[0] = s;
    double t0 = ms();
    for (int x = 0; x < 760; x++) col(plot, x, 150, -150, 0x1234);
    double t1 = ms();
    for (int x = 0; x < 760; x++) pcol_column(plot, x, 150, -150, 0x1234);
    double t2 = ms();
    printf("a band of 760 x 300 pixels: libanolis %.1f ms, here %.1f ms\n", t1 - t0, t2 - t1);
    return bad ? 1 : 0;
}
