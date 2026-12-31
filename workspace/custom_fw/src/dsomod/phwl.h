/* phwl.h - nograb.so: the traces in a layer of the display engine (phwl.c) */
#ifndef PHWL_H
#define PHWL_H
#include <stdint.h>
#ifndef HIDDEN
#define HIDDEN __attribute__((visibility("hidden")))
#endif

/* A picture of the layer: a byte a pixel, an entry of the palette; 0 is
 * transparent. Its memory is not cached: what is read out of it is slow, and
 * so is every write apart from its neighbours. mask: the tiles, 16 pixels by
 * 8 rows, that hold something. */
#define HWL_TILES 64
typedef struct { uint8_t *px; int pitch; uint64_t mask[HWL_TILES]; } hwl_pic_t;

/* What a pixel of one channel is, before it becomes an entry of the palette:
 * 0 nothing, 1..128 its colour, ever less transparent, 129..255 the colour
 * turning into that of the hot core. */
typedef struct { uint8_t to[256]; } hwl_lut_t;
#define HWL_MAXCH 9

/* entries 1..255 are shared out among n channels */
void hwl_palette(uint32_t pal[256], uint8_t from[256], hwl_lut_t *lut, int n, const uint16_t *col, const uint16_t *core) HIDDEN;

/* more traces for the picture that phwl_begin() gave for this frame, with colours it was told then; NULL: there is none */
hwl_pic_t *phwl_more(const void *plot) HIDDEN;

/* the picture of h rows is empty again: what its mask says is cleared */
void hwl_wipe(hwl_pic_t *p, int h) HIDDEN;

/* a frame, from pwave.c: the picture to draw in, empty; NULL: draw into the frame, as before */
hwl_pic_t *phwl_begin(const void *plot, int w, int h, int n, const uint16_t *col, const uint16_t *core) HIDDEN;
const hwl_lut_t *phwl_lut(int k) HIDDEN;        /* of the k-th channel of phwl_begin */
const uint8_t *phwl_from(void) HIDDEN;          /* an entry of the palette -> what it was (0..255) */
void phwl_drawn(int layer) HIDDEN;              /* the traces are drawn: into the picture (1) or the frame */

/* from pcopy.c: a new frame; something was drawn into it (over the traces, once they are drawn);
 * the frame goes to the LCD */
int  phwl_ready(void) HIDDEN;                   /* the last frame's traces are in the layer, and nothing speaks against the next one's */
void phwl_frame(const void *plot, int light) HIDDEN;
void phwl_over(int x, int y, int w, int h) HIDDEN;
void phwl_over_all(void) HIDDEN;
void phwl_show(const void *plot, const int *place) HIDDEN;
/* from pui.c: a window has been painted, opened or closed */
void phwl_windows(void) HIDDEN;
/* another screen has the LCD: the layers go until the next copy of a frame */
void phwl_off(void) HIDDEN;

/* For other programs (the web page's screen): what the layer shows, in
 * HWL_FILE. Its picture is read through /dev/mem. */
#define HWL_FILE  "/tmp/dsomod-layer"
#define HWL_MAGIC 0x324c5748u           /* "HWL2" */
typedef struct {
    uint32_t magic, pid, on;
    uint32_t phys;                      /* of the picture on the screen */
    /* A picture is drawn into again a few pictures later. begun: how many were begun so far; mine: the one on
     * the screen, counted the same way. A copy of it is whole when begun - mine < pics after the copy. */
    uint32_t begun, mine, pics;
    int x, y, w, h, pitch;
    int nwin, win[2][4];                /* windows above it: x, y, w, h */
    uint64_t mask[HWL_TILES];           /* hwl_pic_t's */
    uint32_t pal[256];                  /* A8 R8 G8 B8, red and blue as in the framebuffer */
} hwl_info_t;

/* a row of the layer onto a row of the LCD, the pixels from x0 on */
static inline void hwl_row(uint16_t *lcd, const uint8_t *px, int n, const uint32_t *pal)
{
    for (int i = 0; i < n; i++) {
        uint32_t c = pal[px[i]], a = c >> 24;
        if (!px[i] || !a) continue;
        a += a >> 7;                    /* 0..256 */
        uint32_t v = lcd[i], r = c >> 19 & 31, g = c >> 10 & 63, b = c >> 3 & 31;
        r = (r * a + (v >> 11) * (256 - a) + 128) >> 8;
        g = (g * a + (v >> 5 & 63) * (256 - a) + 128) >> 8;
        b = (b * a + (v & 31) * (256 - a) + 128) >> 8;
        lcd[i] = (uint16_t)(r << 11 | g << 5 | b);
    }
}
#endif
