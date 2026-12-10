/* pdraw.c - nograb.so: anti-aliased shapes for the presentation layer
 * (pui.c), on libanolis's 32-bit pictures. Rounded rectangles get their
 * corner coverage from the distance to the corner's circle (integer square
 * root), polylines from the distance to their segments; both are drawn
 * only when phoenix repaints a widget, so they cost nothing per frame.
 * Pictures with transparent pixels (the wave area's panels) are blended
 * with straight alpha, as libanolis composites them. */
#include <stdint.h>
#include "pdraw.h"

int text_put(uint32_t *px, int stride, int x0, int y0, int x1, int y1, int face, const char *s,
             int x, int base, uint32_t fg) HIDDEN;

HIDDEN uint32_t pd_mix(uint32_t a, uint32_t b, unsigned t)
{
    if (t >= 256) return b & 0xffffff;
    uint32_t rb = ((a & 0xff00ff) * (256 - t) + (b & 0xff00ff) * t) >> 8 & 0xff00ff;
    uint32_t g = ((a & 0xff00) * (256 - t) + (b & 0xff00) * t) >> 8 & 0xff00;
    return rb | g;
}

/* c over d with coverage a (0..256) */
static inline uint32_t over(uint32_t d, uint32_t c, unsigned a)
{
    if (!a) return d;
    if (a >= 256) return c | 0xff000000u;
    unsigned da = d >> 24;
    if (da == 255) return pd_mix(d, c, a) | 0xff000000u;
    if (!da) return (c & 0xffffff) | (uint32_t)(a * 255 >> 8) << 24;
    /* straight alpha: out = (c a + d da (1 - a)) / (a + da (1 - a)) */
    unsigned db = da * (256 - a) >> 8;                       /* 0..255 */
    unsigned oa = (a * 255 >> 8) + db;
    if (!oa) return d;
    uint32_t r = (((c >> 16 & 255) * (a * 255 >> 8) + (d >> 16 & 255) * db) / oa) & 255;
    uint32_t g = (((c >> 8 & 255) * (a * 255 >> 8) + (d >> 8 & 255) * db) / oa) & 255;
    uint32_t b = (((c & 255) * (a * 255 >> 8) + (d & 255) * db) / oa) & 255;
    return (uint32_t)(oa > 255 ? 255 : oa) << 24 | r << 16 | g << 8 | b;
}

static uint32_t isqrt32(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return r;
}

/* coverage (0..256) of pixel (i, j) of a w x h rectangle at the origin with
 * corner radius r */
static unsigned rr_cov(int i, int j, int w, int h, int r)
{
    if (i < 0 || j < 0 || i >= w || j >= h) return 0;
    int cx = i < r ? r : i >= w - r ? w - r : -1;
    int cy = j < r ? r : j >= h - r ? h - r : -1;
    if (cx < 0 || cy < 0) return 256;
    int dx = 2 * i + 1 - 2 * cx, dy = 2 * j + 1 - 2 * cy;       /* half pixels */
    int d = (int)isqrt32((uint32_t)(dx * dx + dy * dy) << 14);  /* pixels * 256 */
    int c = r * 256 + 128 - d;
    return c <= 0 ? 0 : c >= 256 ? 256 : (unsigned)c;
}

static int fix_r(int r, int w, int h)
{
    if (r < 0) r = 0;
    if (2 * r > w) r = w / 2;
    if (2 * r > h) r = h / 2;
    return r;
}

/* c over the pixels xa..xb-1 of a row, all with coverage a: what over()
 * gives pixel by pixel, with the colour's share worked out once */
static void span(uint32_t *row, int xa, int xb, uint32_t c, unsigned a)
{
    if (!a || xa >= xb) return;
    if (a >= 256) {
        uint32_t v = c | 0xff000000u;
        for (int x = xa; x < xb; x++) row[x] = v;
        return;
    }
    uint32_t crb = (c & 0xff00ff) * a, cg = (c & 0xff00) * a;
    unsigned na = 256 - a;
    for (int x = xa; x < xb; x++) {
        uint32_t d = row[x];
        row[x] = d >> 24 == 255 ? (((d & 0xff00ff) * na + crb) >> 8 & 0xff00ff) |
                                  (((d & 0xff00) * na + cg) >> 8 & 0xff00) | 0xff000000u
                                : over(d, c, a);
    }
}

/* Inside the corners' squares the coverage is worked out per pixel; the
 * rest of the box (coverage 256) is filled a row span at a time. The pixels
 * are the same as with coverage per pixel everywhere (tests/gfx/pdraw_test.c). */
HIDDEN void pd_rrect(const surf_t *s, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot, unsigned alpha)
{
    if (w <= 0 || h <= 0) return;
    r = fix_r(r, w, h);
    int ia = s->x0 > x ? s->x0 - x : 0, ib = s->x1 < x + w ? s->x1 - x : w;   /* i range on the surface */
    if (ia >= ib) return;
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < s->y0 || yy >= s->y1) continue;
        uint32_t c = h > 1 ? pd_mix(top, bot, (unsigned)(j * 256 / (h - 1))) : top;
        uint32_t *row = s->px + yy * s->stride;
        int ma = r, mb = w - r;                    /* full coverage between */
        if (j >= r && j < h - r) ma = 0, mb = w;
        for (int i = ia; i < ib && i < ma; i++) {
            unsigned a = rr_cov(i, j, w, h, r);
            if (a) row[x + i] = over(row[x + i], c, a * alpha >> 8);
        }
        span(row, x + (ia > ma ? ia : ma), x + (ib < mb ? ib : mb), c, 256 * alpha >> 8);
        for (int i = ia > mb ? ia : mb; i < ib; i++) {
            unsigned a = rr_cov(i, j, w, h, r);
            if (a) row[x + i] = over(row[x + i], c, a * alpha >> 8);
        }
    }
}

/* one pixel of the outline: the outer box's coverage less the inner one's */
static inline void line_px(uint32_t *row, int x, int i, int j, int w, int h, int r, int ri, uint32_t c,
                           unsigned alpha)
{
    int a = (int)rr_cov(i, j, w, h, r) - (int)rr_cov(i - 1, j - 1, w - 2, h - 2, ri);
    if (a > 0) row[x + i] = over(row[x + i], c, (unsigned)a * alpha >> 8);
}

/* Only the edges and the corners' squares are visited; the straight parts
 * of the top and bottom rows are spans. */
HIDDEN void pd_rrect_line(const surf_t *s, int x, int y, int w, int h, int r, uint32_t c, unsigned alpha)
{
    if (w <= 2 || h <= 2) { pd_rrect(s, x, y, w, h, r, c, c, alpha); return; }
    r = fix_r(r, w, h);
    int ri = r > 1 ? r - 1 : 0;
    int ia = s->x0 > x ? s->x0 - x : 0, ib = s->x1 < x + w ? s->x1 - x : w;
    if (ia >= ib) return;
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < s->y0 || yy >= s->y1) continue;
        uint32_t *row = s->px + yy * s->stride;
        if (j == 0 || j == h - 1) {
            /* the top and bottom rows: corners per pixel, full coverage
             * between them (the inner box does not reach these rows) */
            int ma = r, mb = w - r;
            for (int i = ia; i < ib && i < ma; i++) line_px(row, x, i, j, w, h, r, ri, c, alpha);
            span(row, x + (ia > ma ? ia : ma), x + (ib < mb ? ib : mb), c, 256 * alpha >> 8);
            for (int i = ia > mb ? ia : mb; i < ib; i++) line_px(row, x, i, j, w, h, r, ri, c, alpha);
            continue;
        }
        /* inner rows: pixels 0 and w-1, and the corners' squares
         * (i <= r, i >= w-1-r) on rows j <= r or j >= h-1-r */
        int corner = !(j > r && j < h - 1 - r);
        int la = corner ? r + 1 : 1, lb = corner ? w - 1 - r : w - 1;   /* skipped: la..lb-1 */
        if (la > lb) la = lb = w;
        for (int i = ia; i < ib && i < la; i++) line_px(row, x, i, j, w, h, r, ri, c, alpha);
        for (int i = ia > lb ? ia : lb; i < ib; i++) line_px(row, x, i, j, w, h, r, ri, c, alpha);
    }
}

HIDDEN void pd_poly(const surf_t *s, const int16_t *pts, int n, int ox, int oy, int width_q4, uint32_t c, unsigned alpha)
{
    if (n < 2) return;
    int hw = width_q4 / 2;
    int minx = pts[0], maxx = pts[0], miny = pts[1], maxy = pts[1];
    for (int k = 1; k < n; k++) {
        if (pts[2 * k] < minx) minx = pts[2 * k];
        if (pts[2 * k] > maxx) maxx = pts[2 * k];
        if (pts[2 * k + 1] < miny) miny = pts[2 * k + 1];
        if (pts[2 * k + 1] > maxy) maxy = pts[2 * k + 1];
    }
    int xa = ox + ((minx - hw) >> 4) - 1, xb = ox + ((maxx + hw) >> 4) + 1;
    int ya = oy + ((miny - hw) >> 4) - 1, yb = oy + ((maxy + hw) >> 4) + 1;
    if (xa < s->x0) xa = s->x0;
    if (ya < s->y0) ya = s->y0;
    if (xb >= s->x1) xb = s->x1 - 1;
    if (yb >= s->y1) yb = s->y1 - 1;
    for (int yy = ya; yy <= yb; yy++) {
        uint32_t *row = s->px + yy * s->stride;
        int py = (yy - oy) * 16 + 8;
        for (int xx = xa; xx <= xb; xx++) {
            int px = (xx - ox) * 16 + 8;
            int64_t best = INT64_MAX;
            for (int k = 0; k + 1 < n; k++) {
                int ax = pts[2 * k], ay = pts[2 * k + 1], bx = pts[2 * k + 2], by = pts[2 * k + 3];
                int64_t abx = bx - ax, aby = by - ay, apx = px - ax, apy = py - ay;
                int64_t l2 = abx * abx + aby * aby, dot = apx * abx + apy * aby, d2;
                if (dot <= 0 || !l2) d2 = apx * apx + apy * apy;
                else if (dot >= l2) d2 = (px - bx) * (int64_t)(px - bx) + (py - by) * (int64_t)(py - by);
                else d2 = apx * apx + apy * apy - dot * dot / l2;
                if (d2 < best) best = d2;
            }
            int d = (int)isqrt32((uint32_t)(best > 0x3fffffff ? 0x3fffffff : best));   /* 1/16 px */
            int a = (hw + 8 - d) * 16;
            if (a > 0) row[xx] = over(row[xx], c, (unsigned)(a > 256 ? 256 : a) * alpha >> 8);
        }
    }
}

HIDDEN int pd_text(const surf_t *s, int face, const char *t, int x, int base, uint32_t c)
{
    return text_put(s->px, s->stride, s->x0, s->y0, s->x1, s->y1, face, t, x, base, c | 0xff000000u);
}

HIDDEN int pd_text_w(int face, const char *t)
{
    return text_put(0, 0, 0, 0, 0, 0, face, t, 0, 0, 0);
}
