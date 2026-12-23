/* fuzz_snd.c: the sound's decoder (src/dsomod/dabsnd.c) on nonsense: whatever a
 * station sends, or a list says about it, nothing may be read or written outside
 * its place. What comes from outside lies in front of a page nobody may touch;
 * with -fsanitize=undefined each wrong shift, index and overflow ends the test.
 *
 * Build and run: run.sh
 */
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../../src/dsomod/dabsnd.c"

static uint32_t g_r = 4711;
static uint32_t rnd(void) { g_r ^= g_r << 13; g_r ^= g_r >> 17; g_r ^= g_r << 5; return g_r; }
static void *edge(size_t n)
{
    size_t p = (size_t)sysconf(_SC_PAGESIZE), k = (n + p - 1) / p * p;
    char *m = mmap(NULL, k + p, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED || mprotect(m + k, p, PROT_NONE)) exit(2);
    return m + k - n;
}

static long g_sum, g_right, g_wrong;
static const uint8_t *g_b;
static size_t g_n;
static void unit(void *who, const dabs_au_t *a, const uint8_t *b, int n)
{
    (void)who;
    if (!a) return;
    if (a->n >= a->of || a->of > 6) { puts("FAIL: a unit's number"); exit(1); }
    if (!b) { g_wrong++; return; }
    if (n < 1 || (g_b && (b < g_b || b + n > g_b + g_n))) { puts("FAIL: a unit outside its superframe"); exit(1); }
    for (int i = 0; i < n; i++) g_sum += b[i];
    g_right++;
}

int main(void)
{
    static dabs_t d;
    dabs_open(&d);
    d.unit = unit;
    /* superframes with a right header, and any starts of their units */
    for (int k = 0; k < 20000; k++) {
        int kbps = 8 * (1 + (int)(rnd() % 48)), n = kbps * 15;
        uint8_t *b = NULL;
        static uint8_t *place[49];
        if (!place[kbps / 8]) place[kbps / 8] = edge((size_t)n);
        b = place[kbps / 8];
        for (int i = 0; i < n; i++) b[i] = (uint8_t)rnd();
        d.kbps = kbps; d.sync = (int)(rnd() & 1);
        uint32_t c = 0;
        if (rnd() & 1) b[3] = (uint8_t)(rnd() % 3);     /* (starts that may be right ones) */
        if (!(rnd() & 3)) {                             /* right starts, and units with their checksums */
            int r = b[2] >> 6 & 1, sbr = b[2] >> 5 & 1, m = r ? sbr ? 3 : 6 : sbr ? 2 : 4, at[7], size = kbps / 8 * 110;
            at[0] = m == 2 ? 5 : m == 3 ? 6 : m == 4 ? 8 : 11; at[m] = size;
            for (int i = 1, q = 24; i < m; i++, q += 12) {
                at[i] = at[0] + (size - at[0]) * i / m;
                if (q & 7) { b[q >> 3] = (uint8_t)((b[q >> 3] & 0xf0) | at[i] >> 8); b[(q >> 3) + 1] = (uint8_t)at[i]; }
                else { b[q >> 3] = (uint8_t)(at[i] >> 4); b[(q >> 3) + 1] = (uint8_t)((b[(q >> 3) + 1] & 15) | (at[i] & 15) << 4); }
            }
            for (int i = 0; i < m; i++) if (at[i + 1] - at[i] > 2) { int e = at[i + 1] - 2, v = dab_crc(b + at[i], e - at[i]); b[e] = (uint8_t)(v >> 8); b[e + 1] = (uint8_t)v; }
        }
        for (int i = 2; i < 11; i++) { c ^= (uint32_t)b[i] << 8; for (int j = 0; j < 8; j++) c = c & 0x8000 ? (c << 1 ^ 0x782f) & 0xffff : c << 1; }
        b[0] = (uint8_t)(c >> 8); b[1] = (uint8_t)c;
        g_b = b; g_n = (size_t)n;
        super(&d, b);
    }
    g_b = NULL;
    printf("superframes of nonsense: 20000, %ld units with a right checksum, %ld without\n", g_right, g_wrong);
    /* any station that a list may name, and records of noise, zeros and full scale from any time */
    int ok = 0, not = 0;
    enum { N = 1 << 14 };
    uint32_t *ring = edge(N * 4);
    for (int k = 0; k < 400; k++) {
        dab_sub_t s = { .known = 1, .fec_b = (uint8_t)(rnd() % 4), .level = (uint8_t)(rnd() % 6), .start = (uint16_t)(rnd() % 1000), .size = (uint16_t)(rnd() % 420), .kbps = (int)(rnd() % 420) };
        if (rnd() & 3) {                                /* one that fits */
            static const uint8_t CU[2][5] = { { 0, 12, 8, 6, 4 }, { 0, 27, 21, 18, 15 } };
            s.fec_b = (uint8_t)(1 + (rnd() & 1)); s.level = (uint8_t)(1 + rnd() % 4);
            int m = 1 + (int)(rnd() % (s.fec_b == 2 ? 6 : 24));
            s.kbps = m * (s.fec_b == 2 ? 32 : 8); s.size = (uint16_t)(m * CU[s.fec_b - 1][s.level]);
            s.start = (uint16_t)(s.size < 864 ? rnd() % (864u - s.size + 1) : 0);
        }
        if (dabs_station(&d, &s, (double)(rnd() % 1000000) - 5e5, (int)(rnd() & 1), (double)(rnd() % 4000) - 2000)) { not++; continue; }
        ok++;
        int kind = (int)(rnd() % 4);
        for (int i = 0; i < N; i++) ring[i] = kind == 0 ? 0 : kind == 1 ? (rnd() & 1 ? 0x7fff7fffu : 0x80008000u) : kind == 2 ? rnd() : (rnd() & 0x00ff00ffu);
        d.epoch = 0;
        double us, len;
        int64_t t = 0;
        for (int f = 0; f < 12; f++) { dabs_where(&d, -1, &us, &len); t = (int64_t)(f * 96000 + us) + (int)(rnd() % 300) - 100; dabs_learn(&d, ring, rnd(), N - 1, (int)(rnd() % 8 ? len * 2.5 : rnd() % N), f, t); }
        d.learnt = DABS_LEARN;
        for (int no = 0; no < 30; no += rnd() % 9 ? 1 : (int)(rnd() % 60)) {
            dabs_where(&d, no & 3, &us, &len);
            t = (int64_t)((no >> 2) * 96000 + us) + (int)(rnd() % 400) - 100;
            int n = (int)(len * 2.5);
            dabs_cut(&d, ring, rnd(), N - 1, rnd() % 8 ? n : (int)(rnd() % N), no, t);
        }
        g_sum += dabs_silence(ring, rnd(), N - 1, (int)(rnd() % N));
    }
    uint8_t c[120];
    for (int k = 0; k < 100000; k++) { for (int i = 0; i < 120; i++) c[i] = (uint8_t)(k & 1 ? rnd() : 0); if (!(k & 1)) for (int i = (int)(rnd() % 9); i > 0; i--) c[rnd() % 120] = (uint8_t)rnd(); g_sum += dabs_rs(c, 1); }
    dabs_shut(&d);
    printf("stations of nonsense: %d taken, %d refused, nothing out of bounds (%ld)\n", ok, not, g_sum % 1000);
    return ok < 100 || not < 20 || g_right < 10000;
}
