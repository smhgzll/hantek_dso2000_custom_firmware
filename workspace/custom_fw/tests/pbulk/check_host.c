/* check_host.c: how the fast reader (src/dsomod/pbulk.c) decides which way it reads the FPGA's memory. The functions
 * themselves are cut out of pbulk.c by run.sh; the port under them is made up here: a memory, a writer that goes on with
 * every read, and ways that give wrong bytes. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define HIDDEN
#define HEAD 16
#define PBULK_PIECE 4000
#define NWAYS 4
#define CCR 0
#define GCR 1
#define CCR_DRS 0x1000
static const struct { int dma; const char *say; } WAYS[NWAYS] = { { 1, "100" }, { 0, "50" }, { 0, "33" }, { 0, "25" } };
static uint32_t g_regs[2] = { CCR_DRS | 1, 3 }, *g_r = g_regs, g_ccr;
static uint8_t g_rx[PBULK_PIECE];
static int g_slow, g_ready, g_off;
static void phook_report(const char *n, const char *s, const char *d) { (void)n; (void)s; (void)d; }
static void off(const char *w) { (void)w; g_off = 1; }
static void power_down(void) {}

static uint8_t mem[65536];
static unsigned wat, wstep;                     /* the writer: where, and bytes a read */
static uint8_t seed;
static int bad_ways;                            /* bits: these ways give a wrong byte */
static void goes_on(void) { for (unsigned i = 0; i < wstep; i++) mem[wat++ & 65535] = (uint8_t)(seed += 37); }
static void get(uint32_t at, uint8_t *to, unsigned n) { for (unsigned i = 0; i < n; i++) to[i] = mem[(at + i) & 65535]; goes_on(); }
static int fast(uint32_t at, uint8_t *to, unsigned n, int deep) { (void)deep; get(at, to, n); if (bad_ways >> g_slow & 1) to[n / 2] ^= 4; return 0; }
static void stock(uint32_t at, uint8_t *buf, unsigned n, int deep) { (void)deep; get(at, buf + HEAD, n); }

#include "check_cut.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static uint8_t buf[PBULK_PIECE + HEAD];
static void begin(void) { g_ready = 1; g_ccr = 0; }
static void reset(int bad, unsigned step) { g_slow = 0; g_off = 0; bad_ways = bad; wstep = step; wat = 0; for (int i = 0; i < 65536; i++) mem[i] = (uint8_t)(i * 7 + (i >> 8)); begin(); }

int main(void)
{
    reset(0, 0);
    CHECK(!pbulk_check(4096, buf, 4000, 0) && !g_slow && g_ccr && !pbulk_unsure(), "nothing is wrong: way %d", g_slow);
    reset(1, 0);
    CHECK(!pbulk_check(4096, buf, 4000, 0) && g_slow == 1 && g_ccr, "100 MHz is wrong: way %d", g_slow);
    reset(3, 0);
    CHECK(!pbulk_check(4096, buf, 4000, 0) && g_slow == 2 && g_ccr, "100 and 50 MHz are wrong: way %d", g_slow);
    reset(15, 0);
    CHECK(!pbulk_check(4096, buf, 4000, 0) && g_off && !g_ready, "all are wrong: not off");

    /* the writer in the piece while it is compared: no way is blamed, and the next place decides */
    reset(0, 500); wat = 4096;
    CHECK(!pbulk_check(4096, buf, 4000, 0) && !g_slow && pbulk_unsure() && !g_off, "written meanwhile: way %d, unsure %d", g_slow, pbulk_unsure());
    CHECK(!pbulk_check(40000, buf, 4000, 0) && !g_slow && !pbulk_unsure(), "the next place: way %d", g_slow);
    reset(1, 500); wat = 4096;
    CHECK(!pbulk_check(4096, buf, 4000, 0) && pbulk_unsure(), "written meanwhile, and 100 MHz wrong: decided too early");
    CHECK(!pbulk_check(40000, buf, 4000, 0) && g_slow == 1 && !pbulk_unsure(), "then: way %d", g_slow);
    int once = 0;                               /* wherever the writer is and however fast: never slower because of it */
    for (unsigned step = 10; step < 4000; step = step * 3 / 2) for (unsigned w = 0; w < 9000; w += 97) {
        reset(0, step); wat = w;
        pbulk_check(4096, buf, 4000, 0);
        once += pbulk_unsure();
        CHECK(!g_slow && !g_off, "writer at %u, %u a read: way %d", w, step, g_slow);
        if (g_slow || g_off) break;
    }
    CHECK(once > 100, "the writer was hardly ever in the way (%d)", once);

    /* later in a record: a wrong way costs the record and the way, a memory that changes only the record; not for ever */
    reset(0, 0); pbulk_check(0, buf, 4000, 1); bad_ways = 1;
    CHECK(pbulk_check(8192, buf, 4000, 1) == -1 && g_slow == 1 && !g_ready, "wrong within a record: way %d", g_slow);
    reset(0, 0);
    int r = -1, n = 0;
    for (; n < 10 && r; n++) { begin(); wstep = 0; pbulk_check(0, buf, 4000, 1); wstep = 500; wat = 8192; r = pbulk_check(8192, buf, 4000, 1); }
    CHECK(!g_slow && !g_off && !r, "a record that changes: way %d, answer %d after %d", g_slow, r, n);
    printf(fails ? "%d FAILED\n" : "check_host: all checks passed\n", fails);
    return fails != 0;
}
