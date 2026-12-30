// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * pinput.c - no wait for inputs that did not change (nograb.so; phoenix
 * 20250418 only; docs/PHOENIX_HOOKS.md, "The inputs' waits")
 *
 * With every change of a setting phoenix sends all of them again
 * (acq_apply_settings, 0x57038): a step of the time base also sets the
 * relays, the gain and the offset DAC of both channels, to what they are.
 * After the relays and after each DAC it waits 5 ms for them to settle, so
 * 20 ms of every step are waits for nothing.
 *
 * All frames are still sent, as phoenix has them. Only the waits look at
 * what was sent: a wait lasts until 5 ms after the last CHANGE of the word
 * for the relays and gains (W 0x7a), or of that channel's DAC. A step of
 * V/div, coupling, position or a calibration waits as before.
 */
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;       /* pla.c */

#define WORD_FN   0xc3580u      /* void (int n, const uint16_t *word): sends only for n = 3 */
#define WORD_SEND 0xc0134u      /* void (int word): W 0x7a */
#define DAC_FN    0xc0174u      /* void (int ch, int value): W 0x73, 0x72, 0x74, 0x75, then the wait */
#define SPI_WRITE 0xc3560u      /* int (const uint8_t *, int n) */
#define GAIN_FN   0xbb990u      /* verti_hw_set_gain: relays, gain, wait */
#define GAIN_WAIT 0xbba10u      /* its bl usleep */
#define PAGE      0x8000u       /* pla_call_hook's page, shared with ppace.c and pkeep.c */
#define SETTLE    5000          /* us, phoenix's own */

typedef struct { int value; int64_t at; } sent_t;               /* what was sent last, and when it changed */
static sent_t g_word = { -1, 0 }, g_dac[4] = { { -1, 0 }, { -1, 0 }, { -1, 0 }, { -1, 0 } };

static int64_t us(void)
{
    struct timespec t;
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* until n us after s changed */
static void settle(const sent_t *s, int n)
{
    int64_t left = s->at + n - us();
    if (left <= 0) return;
    if (left > n) left = n;
    struct timespec t = { 0, (long)left * 1000 };
    syscall(SYS_nanosleep, &t, NULL);
}

static void word_fn(int n, const uint16_t *w) __attribute__((used, noinline));
static void word_fn(int n, const uint16_t *w)
{
    if (n != 3) return;
    int v = *w, new = v != g_word.value;
    ((void (*)(int))WORD_SEND)(v);
    if (new) { g_word.at = us(); g_word.value = v; }
}

static int gain_wait(unsigned n) __attribute__((used, noinline));
static int gain_wait(unsigned n)
{
    settle(&g_word, (int)n);
    return 0;
}

static void dac_fn(int ch, int v) __attribute__((used, noinline));
static void dac_fn(int ch, int v)
{
    static const uint8_t REG[4] = { 0x73, 0x72, 0x74, 0x75 };
    if ((unsigned)ch > 3) return;
    uint8_t b[4] = { 0xa8, REG[ch], (uint8_t)(v >> 8), (uint8_t)v };
    sent_t *d = &g_dac[ch];
    v &= 0xffff;
    int new = v != d->value;
    ((int (*)(const uint8_t *, int))SPI_WRITE)(b, 4);
    if (new) { d->at = us(); d->value = v; }
    settle(d, SETTLE);
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* the first two words of a function: ldr pc, [pc, #-4]; the address */
static int jump(uint32_t at, void *to)
{
    uint32_t pg = at & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)at;
    p[1] = (uint32_t)(uintptr_t)to;
    p[0] = 0xe51ff004;
    syscall(SYS_mprotect, pg, 0x2000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, at, at + 8, 0);
    return 0;
}

void pinput_start(void) HIDDEN;
void pinput_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; } FN[] = {
        { WORD_FN, 16, 0x81d0ece1 }, { WORD_SEND, 60, 0xd4611a6e }, { DAC_FN, 148, 0x670a2233 },
        { SPI_WRITE, 28, 0x318e3a83 }, { GAIN_FN, 148, 0xbe73e4a7 },
    };
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("input", "stock", "the code at ", FN[i].at, " differs: 20 ms of waits in every step of the time base");
            return;
        }
    /* the word's function first: without it the wait would not know of a change */
    if (jump(WORD_FN, (void *)word_fn) || jump(DAC_FN, (void *)dac_fn)) {
        phook_report("input", "stock", "phoenix's code cannot be changed: 20 ms of waits in every step of the time base");
        return;
    }
    if (pla_call_hook(GAIN_WAIT, PAGE, (void *)gain_wait)) {
        phook_report("input", "on", "no waits for a position that did not change; no room for the jump of the gain's wait");
        return;
    }
    phook_report("input", "on", "no waits for a gain, coupling or position that did not change");
}
