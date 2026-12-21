/* ddcw.h - a narrow band out of a fast stream, for a sixth of ddc.h's work a
 * sample (docs/SDR.md, "FM radio without gaps"): proll.c reads the FPGA's ring
 * at up to 10 MSa/s with it.
 *
 * ddc.h's first stage adds six sums for every sample and looks its table up in
 * step. Here eight samples at a time are multiplied and added up, nothing more:
 * the band is at 0 Hz after the mixer, so what would fold onto it at an eighth
 * of the rate sits where such a sum of eight is zero (a channel of 200 kHz at
 * 10 MSa/s: 22 dB down at its edges, more towards its middle). What is left goes
 * through ddc.h's second stage, a third order CIC by d2.
 *
 * Four samples are taken out of a word at once (two halves, then the other two),
 * and the converter's middle, 128, is not taken from each of them: every block
 * starts from -128 times the sum of its cosines and sines, which are in the
 * table, two words in front of the eight pairs. (A half of what the shift
 * behind it throws away is in them as well: ddcw_start().) The mixer's frequency is k / L of
 * the sample rate, L a multiple of 8 up to 512 after which the table repeats: a
 * station is met within a few hundred Hz, and the rest is known (sdr.c). So
 * short a table stays in the CPU's small cache.
 *
 * Measured on a real DSO2D15 (2026-12-21): 12.5 ns a sample for the first
 * stage and 18 to 19 for both, against 60 to 74 for all of ddc.h. The second
 * stage's sums are in registers as well: they took longer than the first stage
 * before. The C below gives the same numbers.
 */
#pragma once
#include <stdint.h>

#define DDCW_M      8                   /* samples a block */
#define DDCW_BLOCKS 64                  /* blocks in the table, at most */
#define DDCW_ROW    (2 + DDCW_M)        /* words of the table a block */
#define DDCW_MAXD2  32
#define DDCW_GO     256                 /* blocks of one go */

typedef struct {
    int d2, blocks, at;                 /* at: the next block's place in the table */
    int id;                             /* pairs of the first stage that wait in y for the rest of their group of d2 */
    int sh, pre, post;                  /* as in ddc.h */
    uint32_t b[6], c[6];                /* the second stage: its sums (three of I, three of Q), its combs */
    int32_t y[2 * DDCW_GO];
    int32_t tab[DDCW_BLOCKS * DDCW_ROW];
} ddcw_t;

/* the shift that brings the output to 2^28 .. 2^30 at full scale */
static inline int ddcw_shift(int d2)
{
    uint32_t g = (uint32_t)DDCW_M * (uint32_t)d2 * (uint32_t)d2 * (uint32_t)d2;
    int l = 0;
    while (g >>= 1) l++;
    return l - 8;
}

/* tab: blocks * DDCW_ROW words (sdr.c, sdr_wide_table()) */
static inline void ddcw_start(ddcw_t *s, const int32_t *tab, int blocks, int d2)
{
    for (int i = 0; i < 3; i++) s->b[i] = s->b[3 + i] = s->c[i] = s->c[3 + i] = 0;
    for (int i = 0; i < blocks * DDCW_ROW; i++) s->tab[i] = tab[i];
    s->d2 = d2; s->id = 0; s->blocks = blocks; s->at = 0;
    s->sh = ddcw_shift(d2);
    s->pre = s->sh > 1 ? s->sh - 1 : 0;
    s->post = s->sh - s->pre;
    if (s->pre) for (int i = 0; i < blocks * DDCW_ROW; i += DDCW_ROW) for (int j = 0; j < 2; j++)      /* (rounded, not cut off) */
        s->tab[i + j] = (int32_t)((uint32_t)s->tab[i + j] + (1u << (s->pre - 1)));
}

/* blocks of eight samples (x: at an address that is a multiple of 4), t their
 * rows of the table; y gets I and Q of each, >> pre */
#if defined __arm__ && !defined __thumb__ && defined __ARM_FEATURE_DSP
#define DDCW_ASM 1
#endif
#ifdef DDCW_ASM
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define DDCW_BOX(NAME, SHIFT) \
static __attribute__((naked, noinline, unused)) void NAME(const uint8_t *x, const int32_t *t, int32_t *y, int blocks, int pre) \
{ \
    __asm__ volatile( \
        "push {r4-r11, lr}\n" \
        "ldr r12, [sp, #36]\n" \
        "mov lr, #0xff\n" \
        "orr lr, lr, lr, lsl #16\n" \
        "1:\n" \
        "ldm r1!, {r4, r5}\n" \
        ".rept 2\n" \
        "ldr r6, [r0], #4\n" \
        "ldm r1!, {r7-r10}\n" \
        "and r11, lr, r6\n" \
        "and r6, lr, r6, lsr #8\n" \
        "smlabb r4, r11, r7, r4\n" \
        "smlabt r5, r11, r7, r5\n" \
        "smlatb r4, r11, r9, r4\n" \
        "smlatt r5, r11, r9, r5\n" \
        "smlabb r4, r6, r8, r4\n" \
        "smlabt r5, r6, r8, r5\n" \
        "smlatb r4, r6, r10, r4\n" \
        "smlatt r5, r6, r10, r5\n" \
        ".endr\n" \
        "subs r3, r3, #1\n" \
        SHIFT \
        "stm r2!, {r4, r5}\n" \
        "bne 1b\n" \
        "pop {r4-r11, pc}\n"); \
}
DDCW_BOX(ddcw_box_0, "")
DDCW_BOX(ddcw_box_n, "mov r4, r4, asr r12\n mov r5, r5, asr r12\n")
#pragma GCC diagnostic pop
static inline void ddcw_box(const uint8_t *x, const int32_t *t, int32_t *y, int blocks, int pre) { (pre ? ddcw_box_n : ddcw_box_0)(x, t, y, blocks, pre); }
#else
static inline void ddcw_box(const uint8_t *x, const int32_t *t, int32_t *y, int blocks, int pre)
{
    for (; blocks; blocks--, x += DDCW_M, t += DDCW_ROW) {
        uint32_t a = (uint32_t)t[0], b = (uint32_t)t[1];
        for (int j = 0; j < DDCW_M; j++) {
            a += (uint32_t)(x[j] * (int16_t)t[2 + j]);
            b += (uint32_t)(x[j] * (t[2 + j] >> 16));
        }
        *y++ = (int32_t)a >> pre; *y++ = (int32_t)b >> pre;
    }
}
#endif

/* the second stage's sums: groups of d2 pairs from y; what the last sums are
 * after each group goes to the start of y. st: the three sums of I, those of Q */
#ifdef DDCW_ASM
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define DDCW_PAIR "ldm r1!, {r10, r11}\n add r4, r4, r10\n add r7, r7, r11\n add r5, r5, r4\n add r8, r8, r7\n add r6, r6, r5\n add r9, r9, r8\n"
#define DDCW_SUMS(NAME, BEFORE, INNER) \
static __attribute__((naked, noinline, unused)) void NAME(uint32_t *st, int32_t *y, int groups, int d2) \
{ \
    __asm__ volatile( \
        "push {r0, r4-r11, lr}\n" \
        "mov r12, r1\n" \
        "ldm r0, {r4-r9}\n" \
        BEFORE \
        "1:\n" INNER \
        "subs r2, r2, #1\n" \
        "str r6, [r12], #4\n" \
        "str r9, [r12], #4\n" \
        "bne 1b\n" \
        "pop {r0}\n" \
        "stm r0, {r4-r9}\n" \
        "pop {r4-r11, pc}\n"); \
}
DDCW_SUMS(ddcw_sums_4, "", DDCW_PAIR DDCW_PAIR DDCW_PAIR DDCW_PAIR)
DDCW_SUMS(ddcw_sums_5, "", DDCW_PAIR DDCW_PAIR DDCW_PAIR DDCW_PAIR DDCW_PAIR)
/* up to 16: into the row of 16 so late that d2 of them are left (a pair is seven instructions) */
DDCW_SUMS(ddcw_sums_16, "rsb r0, r3, #16\n rsb r0, r0, r0, lsl #3\n mov r0, r0, lsl #2\n", "add pc, pc, r0\n mov r0, r0\n .rept 16\n" DDCW_PAIR ".endr\n")
DDCW_SUMS(ddcw_sums_n, "", "mov r0, r3\n 2:\n" DDCW_PAIR "subs r0, r0, #1\n bne 2b\n")
#pragma GCC diagnostic pop
static inline void ddcw_sums(uint32_t *st, int32_t *y, int groups, int d2)
{
    (d2 == 4 ? ddcw_sums_4 : d2 == 5 ? ddcw_sums_5 : d2 <= 16 ? ddcw_sums_16 : ddcw_sums_n)(st, y, groups, d2);
}
#else
static inline void ddcw_sums(uint32_t *st, int32_t *y, int groups, int d2)
{
    for (int32_t *o = y; groups; groups--) {
        for (int j = 0; j < d2; j++, y += 2) {
            st[0] += (uint32_t)y[0]; st[1] += st[0]; st[2] += st[1];
            st[3] += (uint32_t)y[1]; st[4] += st[3]; st[5] += st[4];
        }
        *o++ = (int32_t)st[2]; *o++ = (int32_t)st[5];
    }
}
#endif

/* the combs: out = v - 3 v1 + 3 v2 - v3, of what the sums were at the end of this group and of the three before it (c: I,
 * then Q, the newest first), >> post. The scope's CPU takes 68 cycles a pair for it from a compiler */
#ifdef DDCW_ASM
#define DDCW_COMB(N, V1, V2, V3) \
    "sub r12, " N ", " V3 "\n sub lr, " V1 ", " V2 "\n sub r12, r12, lr\n sub r12, r12, lr, lsl #1\n mov r12, r12, asr r11\n str r12, [r1], #4\n"
/* four groups: after them the names stand for the same places again. n: a multiple of 4, not 0 */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
static __attribute__((naked, noinline, unused)) void ddcw_combs_4(const int32_t *y, int32_t *out, int n, uint32_t *c, int post)
{
    __asm__ volatile(
        "push {r3-r11, lr}\n"
        "ldr r11, [sp, #40]\n"
        "ldm r3, {r4, r5, r6, r8, r9, r10}\n"
        "1:\n"
        "ldm r0!, {r3, r7}\n"  DDCW_COMB("r3", "r4", "r5", "r6") DDCW_COMB("r7", "r8", "r9", "r10")
        "ldm r0!, {r6, r10}\n" DDCW_COMB("r6", "r3", "r4", "r5") DDCW_COMB("r10", "r7", "r8", "r9")
        "ldm r0!, {r5, r9}\n"  DDCW_COMB("r5", "r6", "r3", "r4") DDCW_COMB("r9", "r10", "r7", "r8")
        "ldm r0!, {r4, r8}\n"  DDCW_COMB("r4", "r5", "r6", "r3") DDCW_COMB("r8", "r9", "r10", "r7")
        "subs r2, r2, #4\n"
        "bne 1b\n"
        "pop {r3}\n"
        "stm r3, {r4, r5, r6, r8, r9, r10}\n"
        "pop {r4-r11, pc}\n");
}
#pragma GCC diagnostic pop
#endif
static inline void ddcw_combs(uint32_t *c, const int32_t *y, int32_t *out, int n, int post)
{
#ifdef DDCW_ASM
    int m = post >= 0 ? n & ~3 : 0;
    if (m) { ddcw_combs_4(y, out, m, c, post); y += 2 * m; out += 2 * m; n -= m; }
#endif
    int up = post < 0 ? -post : 0, down = post > 0 ? post : 0;
    for (; n; n--) for (int q = 0; q < 6; q += 3) {
        uint32_t v = (uint32_t)*y++, t = v - 3 * c[q] + 3 * c[q + 1] - c[q + 2];
        c[q + 2] = c[q + 1]; c[q + 1] = c[q]; c[q] = v;
        *out++ = (int32_t)(t << up) >> down;
    }
}

/* a new start with the same table: what comes next has nothing to do with what was before */
static inline void ddcw_again(ddcw_t *s)
{
    for (int i = 0; i < 6; i++) s->b[i] = s->c[i] = 0;
    s->id = 0; s->at = 0;
}

/* n samples, a multiple of 8, as the FPGA gives them (0x80 = 0); pairs to out,
 * at most max (what does not fit is lost). Starts where the last call ended */
static inline int ddcw_run(ddcw_t *s, const uint8_t *x, int n, int32_t *out, int max)
{
    int k = 0, d2 = s->d2;
    for (int left = n / DDCW_M; left > 0; ) {
        /* a go: what the second stage has left over, then as many blocks as fit */
        int32_t *y = s->y + 2 * s->id;
        int c = DDCW_GO - s->id;
        if (c > left) c = left;
        for (int j = 0; j < c; ) {
            int b = s->blocks - s->at;
            if (b > c - j) b = c - j;
            ddcw_box(x, s->tab + s->at * DDCW_ROW, y + 2 * j, b, s->pre);
            x += b * DDCW_M; j += b;
            s->at += b;
            if (s->at == s->blocks) s->at = 0;
        }
        left -= c;
        int all = s->id + c, g = all / d2, m = g < max - k ? g : max - k, over = all - g * d2;
        if (g) {
            int32_t rest[2 * DDCW_MAXD2];
            for (int j = 0; j < 2 * over; j++) rest[j] = s->y[2 * g * d2 + j];
            ddcw_sums(s->b, s->y, g, d2);
            ddcw_combs(s->c, s->y, out + 2 * k, m, s->post);
            k += m;
            for (int j = 0; j < 2 * over; j++) s->y[j] = rest[j];
        }
        s->id = over;
    }
    return k;
}
