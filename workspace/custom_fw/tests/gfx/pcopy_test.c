/* pcopy_test.c - host test: the tile copier (pcopy.c) against whole copies.
 *
 * A made-up phoenix: frames with random things drawn and marked, panels,
 * new background pictures, menus that open, move and close, copies without a
 * new frame, frames without a copy, other sizes. After every step the frame
 * and the LCD must hold what whole copies would have left there. The rows
 * that are copied in turns (which would mend a mistake) are switched off.
 *
 *   make test-gfx */
#define PCOPY_TEST
#define TURN 0
#define P_PIX 0x100
#define P_BG  0x110
#include <stdio.h>
#include <stdlib.h>
#include "phwl.h"
void phwl_frame(const void *plot, int light) { (void)plot; (void)light; }
int phwl_ready(void) { return 0; }
int ppace_key_ms(void) { return -1; }
int phook_in_phoenix(void) { return 0; }   /* (whole frames only: light ones read phoenix's own state) */
void phwl_over(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void phwl_over_all(void) { }
void phwl_show(const void *plot, const int *place) { (void)plot; (void)place; }
#include "pcopy.c"
int povl_main(const void *plot) { return ((const char *)plot)[0x300] == 0; }

static uint32_t R = 88172645u;
static uint32_t rnd(void) { R ^= R << 13; R ^= R >> 17; R ^= R << 5; return R; }
static int rr(int a, int b) { return a + (int)(rnd() % (unsigned)(b - a + 1)); }

static uint16_t bg[770 * 400], pix[770 * 400], want[770 * 400], lcd[800 * 480], seen[800 * 480];
static char plot[0x400], other[0x400], panel[8][0x40];
static int pic[8][3];
static int W, H, src[4];
static int pop[4], popped;             /* a window over the wave area */

static void P(void *b, int off, const void *p) { memcpy((char *)b + off, &p, sizeof p); }
static void I(void *b, int off, int v) { memcpy((char *)b + off, &v, 4); }

static void size(int w, int h)
{
    W = w; H = h;
    I(plot, P_W, w); I(plot, P_H, h); P(plot, P_PIX, pix); P(plot, P_BG, bg);
    src[0] = 15; src[1] = 31; src[2] = w; src[3] = h;
}
static void new_bg(void)               /* as libanolis does it: into the frame first */
{
    uint16_t c = (uint16_t)rnd(), g = (uint16_t)rnd();
    for (int i = 0; i < W * H; i++) bg[i] = i % 7 ? c : g;
    memcpy(pix, bg, (size_t)W * H * 2);
}
static void draw(int x, int y, int w, int h)
{
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++)
        if (i >= 0 && j >= 0 && i < W && j < H) pix[j * W + i] = want[j * W + i] = (uint16_t)rnd();
}
/* the wave area without the window: up to 4 parts */
static int parts(int r[4][4])
{
    int n = 0, x0 = src[0], y0 = src[1], x1 = x0 + W, y1 = y0 + H;
    int a = pop[0], b = pop[1], c = a + pop[2], d = b + pop[3];
#define PART(X0, Y0, X1, Y1) if ((X0) < (X1) && (Y0) < (Y1)) { r[n][0] = X0; r[n][1] = Y0; r[n][2] = (X1) - (X0); r[n][3] = (Y1) - (Y0); n++; }
    if (!popped || a >= x1 || c <= x0 || b >= y1 || d <= y0) { PART(x0, y0, x1, y1); return n; }
    if (a < x0) a = x0;
    if (b < y0) b = y0;
    if (c > x1) c = x1;
    if (d > y1) d = y1;
    PART(x0, y0, x1, b); PART(x0, b, a, d); PART(c, b, x1, d); PART(x0, d, x1, y1);
    return n;
}
static void copies(void)
{
    int r[4][4], n = parts(r);
    for (int k = 0; k < n; k++) {
        if (!pcopy_screen(plot, lcd, r[k], src)) { puts("pcopy_screen refused"); exit(1); }
        for (int y = r[k][1]; y < r[k][1] + r[k][3]; y++)
            memcpy(seen + y * 800 + r[k][0], want + (y - src[1]) * W + r[k][0] - src[0], (size_t)r[k][2] * 2);
    }
}
static void check(const char *what, int it)
{
    if (memcmp(pix, want, (size_t)W * H * 2)) { printf("frame differs: %s, step %d\n", what, it); exit(1); }
    if (memcmp(lcd, seen, sizeof lcd)) {
        int i = 0; while (lcd[i] == seen[i]) i++;
        printf("LCD differs: %s, step %d, at %d, %d\n", what, it, i % 800, i / 800); exit(1);
    }
}
/* the FFT view's graticule and labels: something that depends on g_fnow, into the frame that is wanted, and
 * into the real one when the code asks for it */
static void graticule(int real)
{
    uint32_t k = g_fnow * 2654435761u;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
        if (y % 50 == (int)(k >> 28) || x % 50 == (int)(k >> 24 & 15) || (y % 50 < 12 && x % 50 < 20 && ((x * 7 + y * 3 + k) & 3) == 0)) {
            want[y * W + x] = (uint16_t)k;
            if (real) pix[y * W + x] = (uint16_t)k;
        }
}
static void paint_lcd(const int *q, int whole)
{
    uint16_t c = (uint16_t)rnd();
    for (int y = q[1]; y < q[1] + q[3]; y++) for (int x = q[0]; x < q[0] + q[2]; x++) lcd[y * 800 + x] = seen[y * 800 + x] = c;
    (void)whole;
}

int main(void)
{
    g_state = 1;
    other[0x300] = 1;
    for (int k = 0; k < 8; k++) { P(panel[k], PN_PIC, pic[k]); P(panel[k], PN_NEXT, k < 7 ? panel[k + 1] : NULL); }
    P(plot, P_PANELS, panel[0]);
    size(770, 400); new_bg();
    long tiles = 0, copied = 0, frames = 0, ffts = 0, kept = 0;
    int fft = 0;
    for (int it = 0; it < 6000; it++) {
        int q = rr(0, 99);
        if (q < 1) { static const int Z[3][2] = { { 770, 400 }, { 770, 199 }, { 640, 333 } }; int k = rr(0, 2); size(Z[k][0], Z[k][1]); new_bg(); }
        else if (q < 3) new_bg();
        else if (q < 4) { int k[4] = { rr(0, 300), rr(0, 200), rr(1, 400), rr(1, 200) }; paint_lcd(k, 0); pcopy_lost(); popped = 0; }
        if (!popped && q >= 90) {       /* a menu opens */
            pop[0] = rr(0, 700); pop[1] = rr(0, 400); pop[2] = rr(1, 800 - pop[0]); pop[3] = rr(1, 480 - pop[1]);
            popped = 1; paint_lcd(pop, 0);
        } else if (popped && q < 12 && q >= 4) {
            popped = 0;                 /* it closes: phoenix's other thread copies the last frame again, or a new one comes */
            if (q < 8 && frames) {
                int r[4] = { src[0], src[1], W, H };
                long was = T.tid;
                T.tid = -1;
                if (pcopy_screen(plot, lcd, r, src)) { puts("another thread's copy was not left to libanolis"); return 1; }
                T.tid = was;
                for (int y = 0; y < H; y++) {
                    memcpy(lcd + (y + src[1]) * 800 + src[0], pix + y * W, (size_t)W * 2);
                    memcpy(seen + (y + src[1]) * 800 + src[0], want + y * W, (size_t)W * 2);
                }
                check("a menu closed", it);
            }
        }
        if (q == 50 && frames && T.done[0]) {     /* the scope is stopped: a window came and went, and the last frame once more */
            int k[4] = { rr(0, 300), rr(0, 200), rr(1, 400), rr(1, 200) };
            if (!popped) paint_lcd(k, 0);
            copies(); check("copied again", it); continue;
        }
        /* a frame */
        frames++;
        if (rnd() % 40 == 0) fft = !fft;
        if (fft && rnd() % 12 == 0) g_fnow = rnd();             /* another centre, another scale */
        g_fkeep = 0; g_fcall = fft;
        pcopy_frame(plot);
        memcpy(want, bg, (size_t)W * H * 2);
        if (!pcopy_back(plot)) { puts("pcopy_back refused"); return 1; }
        g_fcall = 0;
        if (fft) {
            ffts++; kept += g_fkeep;
            graticule(!g_fkeep);
            if (!g_fkeep) pcopy_fft_grid();
            g_view = 1; pcopy_fft_keep(); pcopy_fft_next();
        }
        if (memcmp(pix, want, (size_t)W * H * 2)) { printf("background not back: step %d%s\n", it, fft ? ", FFT" : ""); return 1; }
        for (int k = rr(0, 12); k > 0; k--) {
            int x = rr(-20, W), y = rr(-20, H), w = rr(1, 60), h = rr(1, 60);
            draw(x, y, w, h); pcopy_mark(x, y, w, h);
        }
        for (int k = 0; k < 8; k++) {
            pic[k][1] = rr(1, 100); pic[k][2] = rr(1, 40);
            int on = rnd() & 1, x = rr(-10, W), y = rr(-10, H);
            I(panel[k], PN_SHOWN, on); I(panel[k], PN_X, x); I(panel[k], PN_Y, y);
            if (on) draw(x, y, pic[k][1], pic[k][2]);
        }
        pcopy_mark_panels(plot);
        if (rnd() % 50 == 0) { draw(0, 0, W, H); pcopy_mark_all(); }
        if (rnd() % 40 == 0) { pcopy_frame(other); pcopy_mark(0, 0, 100, 100); if (pcopy_back(other)) return 1; }   /* Zoom's plot in between */
        for (int t = 0; t < T.rows; t++) copied += bits(T.c[t] & T.line);
        tiles += T.rows * bits(T.line);
        if (rnd() % 30 == 0) continue;      /* no copy this time */
        copies();
        check("a frame", it);
    }
    printf("the FFT's view: %ld frames, %ld without drawing the graticule\n", ffts, kept);
    if (kept < ffts / 2 || kept == ffts) { puts("(no test of that)"); return 1; }
    printf("tiles: 6000 steps, %ld frames: the frame and the LCD as after whole copies; %ld %% of the LCD's tiles copied\n", frames, copied * 100 / tiles);
    if (copied * 100 / tiles > 70) { puts("(too much to be a test)"); return 1; }
    return 0;
}
