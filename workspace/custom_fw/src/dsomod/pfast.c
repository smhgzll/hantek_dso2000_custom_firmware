/* pfast.c - nograb.so: two small functions of libanolis that cost a fifth
 * of phoenix's time (docs/PERFORMANCE.md).
 *
 * anolis_picture_fill and anolis_picture_create give every pixel of a
 * picture one colour, each with a call of memcpy for its four bytes.
 * phoenix clears its reference panel (250 x 100 pixels) that way for every
 * frame, shown or not, and each text panel before it writes in it.
 *
 * Here the same is done eight pixels at a time. Before the first use the
 * originals work on a picture of 3 x 2, and if its memory does not look as
 * expected (reference count, width, height, pixels), they stay in use.
 */
#include <stdint.h>
#include <stdlib.h>

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
int phook_in_phoenix(void) HIDDEN;      /* phoenix 20250418, not in safe mode */

static uint32_t *(*g_create)(int, int, uint32_t);
static void (*g_fill)(uint32_t *, uint32_t);
static volatile int g_ours;            /* 0 not looked yet, 1 ours, -1 libanolis's */

/* p: 4-byte aligned; n words */
static void fill32(uint32_t *p, uint32_t c, uint32_t n)
{
    while (n && ((uintptr_t)p & 31)) { *p++ = c; n--; }
    uint32_t k = n / 8;
    n &= 7;
#ifdef __arm__
    if (k) {
        register uint32_t a __asm__("r2") = c, b __asm__("r3") = c, d __asm__("r4") = c, e __asm__("r5") = c;
        __asm__ volatile("1: stmia %0!, {r2-r5}\n   subs %1, %1, #1\n   stmia %0!, {r2-r5}\n   bne 1b\n"
                         : "+r"(p), "+r"(k) : "r"(a), "r"(b), "r"(d), "r"(e) : "cc", "memory");
    }
#else
    for (; k; k--, p += 8) for (int i = 0; i < 8; i++) p[i] = c;
#endif
    while (n--) *p++ = c;
}

static int look_at_one(void)
{
    g_create = (uint32_t *(*)(int, int, uint32_t))phook_real_fn("libanolis", "anolis_picture_create");
    g_fill = (void (*)(uint32_t *, uint32_t))phook_real_fn("libanolis", "anolis_picture_fill");
    if (!phook_in_phoenix()) return g_ours = -1;
    int ok = 0;
    uint32_t *p = g_create && g_fill ? g_create(3, 2, 0x12345678u) : NULL;
    if (p) {
        ok = p[0] == 1 && p[1] == 3 && p[2] == 2;
        for (int i = 3; i < 9 && ok; i++) ok = p[i] == 0x12345678u;
        if (ok) g_fill(p, 0x9abcdef0u);
        for (int i = 3; i < 9 && ok; i++) ok = p[i] == 0x9abcdef0u;
        ok = ok && p[0] == 1 && p[1] == 3 && p[2] == 2;
        free(p);
    }
    phook_report("fill", ok ? "on" : "stock", ok ? "pictures are filled eight pixels at a time" : "libanolis's pictures look different");
    g_ours = ok ? 1 : -1;
    return g_ours;
}

void anolis_picture_fill(uint32_t *pic, uint32_t c)
{
    if (!g_ours) look_at_one();
    if (g_ours > 0) { if (pic) fill32(pic + 3, c, pic[1] * pic[2]); }
    else if (g_fill) g_fill(pic, c);
}

uint32_t *anolis_picture_create(int w, int h, uint32_t c)
{
    if (!g_ours) look_at_one();
    if (g_ours < 0) return g_create ? g_create(w, h, c) : NULL;
    uint32_t n = (uint32_t)w * (uint32_t)h, *p = malloc((n + 3) * 4);
    if (!p) return NULL;
    p[0] = 1;
    p[1] = (uint32_t)w;
    p[2] = (uint32_t)h;
    fill32(p + 3, c, n);
    return p;
}
