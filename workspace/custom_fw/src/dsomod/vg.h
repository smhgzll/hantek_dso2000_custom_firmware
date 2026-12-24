/* vg.h - filled shapes and letters of any size with smooth edges, for the
 * screen savers (vg.c). Integers only: the scope has no floating point unit.
 *
 * Coordinates are in 1/256 pixel: V(12.5) is a constant of the compiler's,
 * n << 8 a number of pixels. A shape is a path of closed contours; shapes that
 * overlap in one path are one area. Colours are 0xRRGGBB as the panel shows
 * them, alpha 0 .. 256. */
#pragma once
#include <stdint.h>

enum { VG_FLAT, VG_LAYER, VG_ATOP };
#define V(x) ((int)((x) * 256))

typedef struct {
    int w, h;
    uint32_t *px;                      /* w * h: 0x00RRGGBB, or a layer: 0xAARRGGBB with the colours multiplied by A */
    int layer;                         /* VG_ATOP: only where a layer has something already */
    int x0, y0, x1, y1;                /* what may be drawn on */
} vg_t;

void vg_on(vg_t *v, uint32_t *px, int w, int h, int layer);      /* everything may be drawn on */
void vg_clip(vg_t *v, int x, int y, int w, int h);

/* ------------------------------------------------------------- the path */
void vg_new(void);
void vg_move(int x, int y);
void vg_line(int x, int y);
void vg_quad(int cx, int cy, int x, int y);
void vg_cubic(int ax, int ay, int bx, int by, int x, int y);
void vg_close(void);                                             /* (vg_move and the filling close it too) */
void vg_ellipse(int cx, int cy, int rx, int ry);
void vg_hole(int cx, int cy, int rx, int ry);                    /* the other way round: cut out of what is around it */
void vg_rect(int x, int y, int w, int h);
void vg_rrect(int x, int y, int w, int h, int r);
void vg_rod(int x0, int y0, int x1, int y1, int w0, int w1);     /* a thick line with round ends, w0 wide at its start, w1 at its end */
void vg_poly(const int *xy, int n);                              /* n corners */

/* ----------------------------------------------------------- the filling */
typedef struct { int at; uint32_t c; int a; } vg_stop_t;         /* at 0 .. 256 */
typedef struct {
    int kind;                          /* 0 one colour, 1 along a line, 2 around a point */
    int x, y;                          /* 1: where it starts; 2: the middle */
    int dx, dy;                        /* 1: from there to the end; 2: the radii */
    uint32_t lut[257];                 /* 0xRRGGBB */
    uint16_t la[257];
    int alpha;                         /* on top of the stops' */
} vg_paint_t;

const vg_paint_t *vg_solid(uint32_t c, int a);                   /* (the three: good until the next one of the kind) */
const vg_paint_t *vg_linear(int x0, int y0, int x1, int y1, const vg_stop_t *s, int n, int a);
const vg_paint_t *vg_radial(int cx, int cy, int rx, int ry, const vg_stop_t *s, int n, int a);
void vg_fill(vg_t *v, const vg_paint_t *p);                      /* the path stays: it can be filled again */
/* its coverage alone, 0 .. 255, into w x h bytes; for shapes that are drawn again and again */
void vg_mask(uint8_t *m, int w, int h);

/* ------------------------------------------------------------ the letters */
enum { VF_LIGHT, VF_MEDIUM, VF_BOLD };
int  vg_text_w(int face, int size, const char *s);               /* 1/256 pixel; size: of the em, 1/256 pixel */
void vg_letters(int face, int size, int x, int base, const char *s);   /* into the path */
int  vg_cap(int face, int size);                                 /* the height of a figure */
void vg_text(vg_t *v, int face, int size, int x, int base, const char *s, uint32_t c, int a);
void vg_text_r(vg_t *v, int face, int size, int xr, int base, const char *s, uint32_t c, int a);
void vg_text_c(vg_t *v, int face, int size, int xm, int base, const char *s, uint32_t c, int a);

/* ----------------------------------------------------------------- helpers */
int      vg_sin(int deg64);                                      /* of deg64 / 64 degrees, 1 = 65536 */
int      vg_cos(int deg64);
int      vg_isqrt(uint64_t x);
uint32_t vg_mix(uint32_t a, uint32_t b, int t);                  /* t 0 .. 256: a .. b */
uint32_t vg_rand(uint32_t *seed);

static inline uint32_t vg_mix_fast(uint32_t a, uint32_t b, unsigned t)
{
    uint32_t rb = ((a & 0xff00ff) * (256 - t) + (b & 0xff00ff) * t) >> 8 & 0xff00ff;
    uint32_t g = ((a & 0xff00) * (256 - t) + (b & 0xff00) * t) >> 8 & 0xff00;
    return rb | g;
}
/* a layer's pixel over a colour */
static inline uint32_t vg_over(uint32_t c, uint32_t top)
{
    unsigned k = 256 - ((top >> 24) + (top >> 31));
    return (top & 0xffffff) + ((((c & 0xff00ff) * k) >> 8 & 0xff00ff) | (((c & 0xff00) * k) >> 8 & 0xff00));
}
