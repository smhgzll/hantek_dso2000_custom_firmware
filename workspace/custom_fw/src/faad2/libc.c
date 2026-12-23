/* the little of a C library that FAAD2 needs in the browser; sin, cos, exp, log, pow come from JavaScript */
#include <stdlib.h>
#include <string.h>
extern unsigned char __heap_base;
static size_t g_top;
static void *g_free[32];                /* pieces of 2^i bytes that were given back; the word in front of a piece says i */
void *malloc(size_t n)
{
    int i = 4;
    while (((size_t)1 << i) < n + 8) if (++i > 27) return 0;
    void **p = g_free[i];
    if (p) { g_free[i] = *p; return p; }
    if (!g_top) g_top = ((size_t)&__heap_base + 15) & ~(size_t)15;
    size_t at = g_top, end = at + ((size_t)1 << i);
    size_t have = __builtin_wasm_memory_size(0) << 16;
    if (end > have && __builtin_wasm_memory_grow(0, (end - have + 65535) >> 16) == (size_t)-1) return 0;
    g_top = end;
    *(int *)at = i;
    return (void *)(at + 8);
}
void free(void *p) { if (p) { int i = *(int *)((char *)p - 8); *(void **)p = g_free[i]; g_free[i] = p; } }
void *calloc(size_t n, size_t m) { void *p = malloc(n * m); return p ? memset(p, 0, n * m) : p; }
int abs(int v) { return v < 0 ? -v : v; }
void *memcpy(void *a, const void *b, size_t n) { char *x = a; const char *y = b; while (n--) *x++ = *y++; return a; }
void *memmove(void *a, const void *b, size_t n) { char *x = a; const char *y = b; if (x < y) while (n--) *x++ = *y++; else while (n--) x[n] = y[n]; return a; }
void *memset(void *a, int c, size_t n) { char *x = a; while (n--) *x++ = (char)c; return a; }
int memcmp(const void *a, const void *b, size_t n) { const unsigned char *x = a, *y = b; for (; n--; x++, y++) if (*x != *y) return *x - *y; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
void qsort(void *a, size_t n, size_t w, int (*less)(const void *, const void *))    /* (short lists only: SBR's bands) */
{
    char *x = a;
    for (size_t i = 1; i < n; i++)
        for (size_t j = i; j && less(x + (j - 1) * w, x + j * w) > 0; j--)
            for (size_t k = 0; k < w; k++) { char t = x[j * w + k]; x[j * w + k] = x[(j - 1) * w + k]; x[(j - 1) * w + k] = t; }
}
