/* fuzz.c - DAB: a list of stations comes out of the air, so anything can be in it.
 * Blocks with a right checksum and nonsense inside: wholly random, random but
 * shaped as the real ones are (types and lengths that exist), and real ones
 * with a few bits turned. The block and the ensemble each end where a page
 * begins that must not be touched, and the program is built with the undefined
 * sanitizer (indices of arrays): it dies when something is read or written out
 * of bounds. The numbers that come out must be ones that can be drawn. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../../src/dsomod/dab.h"

static uint32_t g_r = 12345;
static uint32_t rnd(void) { g_r ^= g_r << 13; g_r ^= g_r >> 17; g_r ^= g_r << 5; return g_r; }

/* n bytes that end at a page nobody may touch */
static void *edge(size_t n)
{
    size_t p = (size_t)sysconf(_SC_PAGESIZE), k = (n + p - 1) / p * p;
    char *m = mmap(NULL, k + p, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED || mprotect(m + k, p, PROT_NONE)) exit(2);
    return m + k - n;
}

static void crc(uint8_t b[32]) { int c = dab_crc(b, 30); b[30] = (uint8_t)(c >> 8); b[31] = (uint8_t)c; }

static void shaped(uint8_t b[32])
{
    static const uint8_t EXT[] = { 0, 1, 2, 5, 9, 10, 17, 3, 8, 13 };
    int i = 0;
    memset(b, 0xff, 32);
    while (i < 30) {
        int left = 29 - i, t = rnd() % 8 < 5 ? 0 : rnd() % 8 < 6 ? 1 : (int)(rnd() % 8), n;
        if (left < 1) break;
        n = t == 1 && left >= 21 ? 21 + (int)(rnd() % 3) : 1 + (int)(rnd() % (unsigned)left);
        if (n > 29) n = 29;
        if (rnd() % 16 && n > left) n = left;          /* (now and then longer than what is left) */
        b[i] = (uint8_t)(t << 5 | (n & 31));
        for (int j = 1; j <= n && i + j < 30; j++) b[i + j] = (uint8_t)rnd();
        if (i + 1 < 30) {
            if (t == 0) b[i + 1] = (uint8_t)(EXT[rnd() % sizeof EXT] | (rnd() % 4 ? 0 : 0x20));
            if (t == 1) b[i + 1] = (uint8_t)((rnd() % 3 ? 0 : rnd() % 16) << 4 | (rnd() % 3 ? 1 : rnd() % 2 ? 0 : 5));
        }
        if (t == 0 && i + 3 < 30 && !(rnd() % 4)) { b[i + 2] = 0x12; b[i + 3] = 0x34; }       /* the same ensemble again */
        i += n + 1;
    }
}

int main(void)
{
    dab_ens_t *e = edge(sizeof *e);
    uint8_t *b = edge(32), keep[32] = { 0 };
    char t[40];
    long sum = 0;
    int most = 0;
    for (int way = 0; way < 3; way++) {
        dab_clear(e);
        for (int k = 0; k < 400000; k++) {
            if (way == 0) for (int i = 0; i < 30; i++) b[i] = (uint8_t)rnd();
            else if (way == 1 || !(k & 15)) { shaped(b); memcpy(keep, b, 32); }
            else { memcpy(b, keep, 32); for (int i = 1 + (int)(rnd() % 4); i > 0; i--) { uint32_t q = rnd() % 240; b[q >> 3] ^= (uint8_t)(1 << (q & 7)); } }
            crc(b);
            if (!dab_fib(e, b)) { printf("FAIL: a right checksum was refused\n"); return 1; }
            if (e->nsrv < 0 || e->nsrv > DAB_MAXSRV || strlen(e->name) > 48) { printf("FAIL: %d services\n", e->nsrv); return 1; }
            if (e->nsrv > most) most = e->nsrv;
            if (k % 64) continue;
            int snd;
            sum += dab_named(e, &snd) + snd + dab_cu(e);
            dab_time(e, t, sizeof t);
            sum += (long)strlen(t);
            for (int i = 0; i < e->nsrv; i++) {
                const char *codec = "";
                char p[8] = "";
                const dab_sub_t *u = dab_sound(e, &e->srv[i], &codec, p);
                if (u && (u->kbps < 0 || u->kbps > 4096)) { printf("FAIL: %d kbit/s\n", u->kbps); return 1; }
                sum += (long)(strlen(codec) + strlen(p) + strlen(e->srv[i].name) + strlen(e->srv[i].shrt) + strlen(dab_lang(e->srv[i].lang)));
            }
        }
    }
    /* a wrong checksum: nothing of it is taken */
    dab_clear(e);
    shaped(b); crc(b); b[31] ^= 1;
    if (dab_fib(e, b) || e->bad != 1 || e->fibs) { printf("FAIL: a wrong checksum was taken\n"); return 1; }
    printf("nonsense with right checksums: 1200000 blocks taken in, at most %d services, nothing out of bounds (%ld)\n", most, sum % 1000);
    return 0;
}
