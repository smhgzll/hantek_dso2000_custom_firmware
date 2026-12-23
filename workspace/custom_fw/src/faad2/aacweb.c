/* aacweb.c - the web page's decoder for DAB+ sound (docs/DAB.md): AAC units with
 * 960 samples, SBR and parametric stereo, to floats. FAAD2 does the work; this
 * is the little that is around it. Built to WebAssembly (build.sh). */
#include "neaacdec.h"
#include <stdint.h>
#include <string.h>

static NeAACDecHandle g_h;
static uint8_t g_in[4096];
static float g_out[2 * 2048];
static int g_ch, g_rate;

#ifdef __wasm__
#define API(name) __attribute__((export_name(#name)))
#else
#define API(name)
#endif

API(input) uint8_t *input(void) { return g_in; }
API(output) float *output(void) { return g_out; }
API(rate) int rate(void) { return g_rate; }

/* rate48: the sound comes out at 48 kHz, else 32; sbr, ps, stereo as the superframe says. 0 = ready */
API(start) int start(int rate48, int sbr, int ps, int stereo)
{
    static const uint8_t IDX[2][2] = { { 5, 8 }, { 3, 6 } };        /* 32, 16; 48, 24 kHz */
    uint8_t c[8] = { 0 };
    unsigned long r = 0;
    unsigned char ch = 0;
    uint32_t b = 0;
    int n = 0;
#define PUT(v, k) (b = b << (k) | (uint32_t)(v), n += (k))
    if (sbr) PUT(ps ? 29 : 5, 5); else PUT(2, 5);
    PUT(IDX[rate48 & 1][sbr & 1], 4); PUT(stereo ? 2 : 1, 4);
    if (sbr) { PUT(IDX[rate48 & 1][0], 4); PUT(2, 5); }
    PUT(1, 1); PUT(0, 2);                       /* 960 samples */
    b <<= 32 - n;
    for (int i = 0; i < 4; i++) c[i] = (uint8_t)(b >> (24 - 8 * i));
    if (g_h) NeAACDecClose(g_h);
    if (!(g_h = NeAACDecOpen())) return -1;
    NeAACDecConfigurationPtr k = NeAACDecGetCurrentConfiguration(g_h);
    k->outputFormat = FAAD_FMT_FLOAT;
    NeAACDecSetConfiguration(g_h, k);
    int e = NeAACDecInit2(g_h, c, (unsigned long)((n + 7) / 8), &r, &ch);
    g_rate = (int)r;
    return e < 0 ? e : 0;
}

/* the unit of n bytes in input(): pairs in output(), left and right; below 0: it cannot be decoded */
API(unit) int unit(int n)
{
    NeAACDecFrameInfo f;
    if (!g_h || n < 1 || n > (int)sizeof g_in) return -1;
    float *x = NeAACDecDecode(g_h, &f, g_in, (unsigned long)n);
    if (f.error) return -(int)f.error;
    if (!x || !f.channels || f.samples / f.channels > 2048) return 0;
    g_ch = f.channels; g_rate = (int)f.samplerate;
    int k = (int)(f.samples / f.channels);
    for (int i = 0; i < k; i++) { g_out[2 * i] = x[i * g_ch]; g_out[2 * i + 1] = x[i * g_ch + (g_ch > 1)]; }
    return k;
}
