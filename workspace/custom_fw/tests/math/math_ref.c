// SPDX-License-Identifier: GPL-2.0-or-later
/* math_ref.c - imath.h against phoenix's own Math function (0x5ef5c, phoenix
 * 20250418), point by point. An ARM program for qemu-arm: it maps phoenix's
 * file where it belongs, gives its settings functions fixed answers and calls
 * it. phoenix is not part of the repository: run.sh leaves this out without it.
 */
#include <elf.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "imath.h"

#define G8(a)  (*(volatile uint8_t *)(uintptr_t)(a))
#define G16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define G32(a) (*(volatile int32_t *)(uintptr_t)(a))

static int64_t s_u[2], s_U, s_Vs;
static int s_off[2];
static void s_probe_index(int *o, int ch, int now) { (void)ch; (void)now; *o = 0; }
static void s_probe_factor(uint32_t *o, int ch, int i) { (void)ch; (void)i; *o = 1; }
static void s_vdiv(int64_t *o, int ch, int now) { (void)now; *o = s_u[ch & 1]; }
static int s_offset(int ch, int now) { (void)now; return s_off[ch & 1]; }
static int64_t s_scale(int m, int op, int unit) { (void)m; (void)op; (void)unit; return s_U; }
static int64_t s_vscale(int i, int op, int unit, int ch) { (void)i; (void)op; (void)unit; (void)ch; return s_Vs; }
static void missing(void) { fprintf(stderr, "phoenix called something else\n"); _exit(3); }

static void jump(uint32_t at, void *to)
{
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)at;
    f[0] = 0xe51ff004; f[1] = (uint32_t)(uintptr_t)to;
}

static void load(const char *path)
{
    int fd = open(path, O_RDONLY);
    Elf32_Ehdr e;
    if (fd < 0 || read(fd, &e, sizeof e) != sizeof e) { perror(path); exit(2); }
    uint32_t dyn = 0;
    for (int i = 0; i < e.e_phnum; i++) {
        Elf32_Phdr p;
        if (pread(fd, &p, sizeof p, (off_t)(e.e_phoff + i * sizeof p)) != sizeof p) exit(2);
        if (p.p_type == PT_DYNAMIC) dyn = p.p_vaddr;
        if (p.p_type != PT_LOAD) continue;
        uint32_t a = p.p_vaddr & ~0xfffu, end = (p.p_vaddr + p.p_memsz + 0xfff) & ~0xfffu;
        if (mmap((void *)(uintptr_t)a, end - a, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED ||
            pread(fd, (void *)(uintptr_t)p.p_vaddr, p.p_filesz, p.p_offset) != (ssize_t)p.p_filesz) { perror("map"); exit(2); }
    }
    close(fd);
    uint32_t t[64] = { 0 };
    for (Elf32_Dyn *d = (Elf32_Dyn *)(uintptr_t)dyn; d->d_tag; d++) if (d->d_tag < 64) t[d->d_tag] = d->d_un.d_val;
    const Elf32_Sym *sym = (const Elf32_Sym *)(uintptr_t)t[DT_SYMTAB];
    const char *str = (const char *)(uintptr_t)t[DT_STRTAB];
    static const struct { const char *name; void *fn; } HAVE[] = {
        { "malloc", malloc }, { "calloc", calloc }, { "free", free }, { "memset", memset }, { "memcpy", memcpy },
        { "sqrt", sqrt }, { "log10", log10 }, { "cos", cos }, { "sin", sin }, { "printf", printf },
    };
    for (uint32_t i = 0; i < t[DT_PLTRELSZ] / 8; i++) {
        const Elf32_Rel *r = (const Elf32_Rel *)(uintptr_t)t[DT_JMPREL] + i;
        const char *n = str + sym[ELF32_R_SYM(r->r_info)].st_name;
        void *fn = (void *)missing;
        for (unsigned k = 0; k < sizeof HAVE / sizeof HAVE[0]; k++) if (!strcmp(n, HAVE[k].name)) fn = HAVE[k].fn;
        *(volatile uint32_t *)(uintptr_t)r->r_offset = (uint32_t)(uintptr_t)fn;
    }
    jump(0x4024c, (void *)s_probe_index); jump(0x4026c, (void *)s_probe_factor); jump(0x3fa3c, (void *)s_vdiv);
    jump(0x3f86c, (void *)s_offset); jump(0x5eb78, (void *)s_scale); jump(0x5e7cc, (void *)s_vscale);
}

static uint32_t g_rnd = 1;
static uint32_t rnd(uint32_t n) { g_rnd = g_rnd * 1664525u + 1013904223u; return (uint32_t)(((uint64_t)g_rnd * n) >> 32); }

/* phoenix's volts a division: 1, 2, 5 ... with a probe, in microvolts */
static int64_t scale(void)
{
    static const int M[3] = { 1, 2, 5 };
    int64_t v = 500;
    for (int i = (int)rnd(8); i > 0; i--) v *= 10;
    return v * M[rnd(3)];
}

static int g_bad;
static void judge(const char *what, long n, long off1, long worse, int round)
{
    int bad = worse || off1 * 25 > n;
    printf("%s  %-8s %ld points in %d frames, %ld one code beside, %ld worse\n", bad ? "FAIL" : "PASS", what, n, round, off1, worse);
    g_bad += bad;
}

int main(int argc, char **argv)
{
    int (*math)(int16_t *, uint32_t *, const int16_t *, const int16_t *, void *) = (void *)0x5ef5c;
    static int16_t a[4000], b[4000], want[4000], got[4000];
    static uint8_t frame[0x400];
    static im_lin_t ta, tb;
    static im_div_t td;
    static im_fft_t f;
    int rounds = argc > 2 ? atoi(argv[2]) : 60;
    load(argv[1]);
    G8(0x996d98) = 1;                       /* Math is on */
    static const char *const OP[4] = { "add", "subtract", "multiply", "divide" };
    for (int op = 0; op < 4; op++) {
        long n = 0, near = 0, worse = 0;
        for (int r = 0; r < rounds; r++) {
            int cnt = 4000 - (int)rnd(200), base = (int)rnd(301) - 150, wide = rnd(8) == 0;
            s_u[0] = scale(); s_u[1] = r & 1 ? s_u[0] : scale(); s_U = scale();
            s_off[0] = (int)rnd(201) - 100; s_off[1] = (int)rnd(201) - 100;
            for (int i = 0; i < cnt; i++) {
                a[i] = (int16_t)((int)rnd(wide ? 2000 : 256) - (wide ? 1000 : 128));
                b[i] = (int16_t)((int)rnd(wide ? 2000 : 256) - (wide ? 1000 : 128));
            }
            G32(0x996d9c) = op; G32(0x996da0) = base; G16(0x996daa) = 0; G16(0x996dac) = 1; G8(0x996d90) = 0;
            *(uint16_t *)(frame + 0x1ba) = (uint16_t)cnt;
            uint32_t m = 0;
            if (math(want, &m, a, b, frame) || m != (uint32_t)cnt) { printf("FAIL  phoenix's function: %u points\n", m); return 1; }
            int e = 0;
            if (op < 2) {
                im_lin(&ta, s_u[0], s_U, 1); im_lin(&tb, s_u[1], s_U, op ? -1 : 1);
                e = im_sum(got, a, b, cnt, s_off[0], s_off[1], base, &ta, &tb);
                if (e) { r -= rnd(2); continue; }
            } else if (op == 2) e = im_mul(got, a, b, cnt, s_off[0], s_off[1], base, (double)s_u[0], (double)s_u[1], (double)s_U);
            else e = im_div(got, a, b, cnt, s_off[0], s_off[1], base, (double)s_u[0], (double)s_u[1], (double)s_U, &td);
            if (e) { printf("FAIL  %s: refused\n", OP[op]); g_bad++; }
            for (int i = 0; i < cnt; i++) {
                int d = abs(got[i] - want[i]);
                /* one code beside only where the exact value is a whole number:
                 * phoenix's rounding falls on either side of it */
                if (d == 1 && op > 1) {
                    double d1 = a[i] - s_off[0], d2 = b[i] - s_off[1], u1 = (double)s_u[0], u2 = (double)s_u[1], U = (double)s_U;
                    double x = op == 2 ? d1 * d2 * u1 * u2 / (25e6 * U) + base : 25 * d1 * u1 / (d2 * u2 * U * 1e-6) + base;
                    if (fabs(x - nearbyint(x)) > 1e-4) d = 2;
                }
                n++; near += d == 1; worse += d > 1;
                if (d > 1 && worse < 4) printf("   %s u %lld %lld U %lld base %d: %d %d -> %d, phoenix %d\n", OP[op], (long long)s_u[0], (long long)s_u[1],
                                               (long long)s_U, base, a[i] - s_off[0], b[i] - s_off[1], got[i], want[i]);
            }
        }
        judge(OP[op], n, near, worse, rounds);
    }
    static const uint8_t DB[7] = { 1, 2, 5, 10, 20, 50, 100 };
    const double *gain = (const double *)0xd24d8, *win = (const double *)0x9ccf48;
    if (sfft_init(&f.plan, IM_FFT)) return 1;
    for (int unit = 0; unit < 2; unit++)
        for (int w = 0; w < 6; w++) {
            long n = 0, near = 0, worse = 0;
            int frames = rounds / 6 + 2;
            for (int r = 0; r < frames; r++) {
                int cnt = r == 1 ? 1500 : 4000, base = (int)rnd(301) - 200, db = (int)rnd(7), amp = 1 + (int)rnd(120);
                double fr = 0.001 + rnd(480) * 0.001, sq = rnd(2);
                s_u[0] = scale(); s_Vs = scale(); s_off[0] = (int)rnd(101) - 50;
                for (int i = 0; i < cnt; i++) {
                    double v = sin(2 * M_PI * fr * i);
                    a[i] = (int16_t)(s_off[0] + lrint((sq ? (v > 0) * 2 - 1 : v) * amp) + (int)rnd(3) - 1);
                }
                G32(0x996d9c) = 4; G32(0x996da0) = base; G16(0x996db8) = 0; G16(0x996dba) = (uint16_t)unit; G16(0x996dbc) = (uint16_t)w;
                G32(0x996dd4) = db; G8(0x996d90) = 0;
                *(uint16_t *)(frame + 0x1ba) = (uint16_t)cnt;
                uint32_t m = 0;
                math(want, &m, a, a, frame);
                if (m != IM_BINS) { printf("FAIL  phoenix's FFT: %u points\n", m); return 1; }
                im_window(&f, win);
                im_fft(&f, a, cnt, s_off[0]);
                double k = 2 / (IM_FFT * gain[w]);
                if (unit) im_db(got, &f, 20 * log10(k * (double)s_u[0] / 25e6), DB[db], base + 100);
                else im_volt(got, &f, k * (double)s_u[0] / (double)s_Vs, base - 25);
                for (int i = 0; i < IM_BINS; i++) {
                    int g = got[i], v = want[i];
                    if (v < -300 || v > 300 || g < -300 || g > 300) continue;
                    /* the window has 16 bits: an error 100 dB below the signal, seen
                     * only between the lines and with a large picture of nothing */
                    double m = sqrt((double)f.p[i]) * ldexp(k, f.exp), ea = 4e-5 * amp;
                    double may = unit ? 25.0 / DB[db] * 20 * log10(1 + ea / (m + 1e-12)) : ea * (double)s_u[0] / (double)s_Vs;
                    int d = abs(g - v);
                    if (d > 1 && d <= 1 + may) d = 1;
                    n++; near += d == 1; worse += d > 1;
                    if (d > 1 && worse < 4) printf("   unit %d window %d db %d base %d bin %d: %d, phoenix %d\n", unit, w, DB[db], base, i, g, v);
                }
            }
            char what[24];
            snprintf(what, sizeof what, "%s %d", unit ? "dB" : "Vrms", w);
            judge(what, n, near, worse, frames);
        }
    printf("%s\n", g_bad ? "some failed" : "all passed");
    return g_bad != 0;
}
