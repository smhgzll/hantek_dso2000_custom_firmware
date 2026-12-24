/* vg.c - filled shapes with smooth edges (vg.h).
 *
 * The filling is exact: for every pixel the part of it that lies inside the
 * path. Each edge adds, line by line, what it covers to the pixel it is in and
 * to everything right of it; the sum along the line is the coverage. Contours
 * turn clockwise for what is filled, the other way for holes, as the
 * TrueType outlines in vfonts.h do. */
#include "vg.h"
#include "vfonts.h"
#include <stdlib.h>
#include <string.h>

typedef struct { int x0, y0, y1; int64_t slope; int dir; int next; } edge_t;      /* y0 < y1; slope: 16 more bits */
static edge_t *E;
static int En, Eroom, sorted;
static int Bx0, By0, Bx1, By1;                 /* the path's box */
static int px0, py0, sx, sy, open_;

static const uint16_t SIN[91] = {              /* 0 .. 90 degrees, 65536 less a little */
    0, 1144, 2287, 3430, 4572, 5712, 6850, 7987, 9121, 10252, 11380, 12505, 13626, 14742, 15855, 16962, 18064, 19161, 20252,
    21336, 22415, 23486, 24550, 25607, 26656, 27697, 28729, 29753, 30767, 31772, 32768, 33754, 34729, 35693, 36647, 37590,
    38521, 39441, 40348, 41243, 42126, 42995, 43852, 44695, 45525, 46341, 47143, 47930, 48703, 49461, 50203, 50931, 51643,
    52339, 53020, 53684, 54332, 54963, 55578, 56175, 56756, 57319, 57865, 58393, 58903, 59396, 59870, 60326, 60764, 61183,
    61584, 61966, 62328, 62672, 62997, 63303, 63589, 63856, 64104, 64332, 64540, 64729, 64898, 65048, 65177, 65287, 65376,
    65446, 65496, 65526, 65535 };

int vg_sin(int a)
{
    a %= 360 * 64;
    if (a < 0) a += 360 * 64;
    int neg = a >= 180 * 64;
    if (neg) a -= 180 * 64;
    if (a > 90 * 64) a = 180 * 64 - a;
    int d = a >> 6, f = a & 63;
    int s = d >= 90 ? 65536 : SIN[d] + (((d == 89 ? 65536 : SIN[d + 1]) - SIN[d]) * f >> 6);
    return neg ? -s : s;
}
int vg_cos(int a) { return vg_sin(a + 90 * 64); }

int vg_isqrt(uint64_t x)
{
    if (x >> 32) {
        int s = 0;
        while (x >> 32) { x >>= 2; s++; }
        return vg_isqrt(x) << s;
    }
    uint32_t v = (uint32_t)x, r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
        b >>= 2;
    }
    return (int)r;
}

uint32_t vg_mix(uint32_t a, uint32_t b, int t) { return t <= 0 ? a : t >= 256 ? b : vg_mix_fast(a, b, (unsigned)t); }

uint32_t vg_rand(uint32_t *s)
{
    uint32_t x = *s ? *s : 2463534242u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}

/* ================================================================= path */
void vg_on(vg_t *v, uint32_t *px, int w, int h, int layer)
{
    v->px = px; v->w = w; v->h = h; v->layer = layer;
    vg_clip(v, 0, 0, w, h);
}

void vg_clip(vg_t *v, int x, int y, int w, int h)
{
    v->x0 = x < 0 ? 0 : x; v->y0 = y < 0 ? 0 : y;
    v->x1 = x + w > v->w ? v->w : x + w; v->y1 = y + h > v->h ? v->h : y + h;
}

void vg_new(void)
{
    En = 0; open_ = 0; sorted = 0;
    Bx0 = By0 = 1 << 30; Bx1 = By1 = -(1 << 30);
}

static void seg(int ax, int ay, int bx, int by)
{
    if (ax < Bx0) Bx0 = ax;
    if (ax > Bx1) Bx1 = ax;
    if (bx < Bx0) Bx0 = bx;
    if (bx > Bx1) Bx1 = bx;
    if (ay == by) return;
    int dir = 1;
    if (ay > by) { int t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; dir = -1; }
    if (ay < By0) By0 = ay;
    if (by > By1) By1 = by;
    if (En == Eroom) {
        int n = Eroom ? Eroom * 2 : 1024;
        edge_t *e = realloc(E, (size_t)n * sizeof *e);
        if (!e) return;
        E = e; Eroom = n;
    }
    E[En++] = (edge_t){ ax, ay, by, (((int64_t)(bx - ax)) << 16) / (by - ay), dir, 0 };
    sorted = 0;
}

void vg_close(void)
{
    if (open_ && (px0 != sx || py0 != sy)) seg(px0, py0, sx, sy);
    open_ = 0;
}
void vg_move(int x, int y) { vg_close(); px0 = sx = x; py0 = sy = y; open_ = 1; }
void vg_line(int x, int y) { seg(px0, py0, x, y); px0 = x; py0 = y; }

static int parts(int d)                        /* for a curve that lies d / 256 pixels beside its chord */
{
    int n = 1;
    if (d < 0) d = -d;
    while (n < 32 && d > 40 * n * n) n++;
    return n;
}

void vg_quad(int cx, int cy, int x, int y)
{
    int ax = px0, ay = py0, ex = ax - 2 * cx + x, ey = ay - 2 * cy + y;
    int n = parts(abs(ex) + abs(ey));
    for (int i = 1; i < n; i++) {
        int64_t t = i, u = n - i, nn = (int64_t)n * n;
        vg_line((int)((ax * u * u + 2 * cx * u * t + x * t * t) / nn), (int)((ay * u * u + 2 * cy * u * t + y * t * t) / nn));
    }
    vg_line(x, y);
}

void vg_cubic(int bx, int by, int cx, int cy, int x, int y)
{
    int ax = px0, ay = py0;
    int n = parts(2 * (abs(ax - 2 * bx + cx) + abs(ay - 2 * by + cy) + abs(bx - 2 * cx + x) + abs(by - 2 * cy + y)));
    for (int i = 1; i < n; i++) {
        int64_t t = i, u = n - i, nn = (int64_t)n * n * n;
        vg_line((int)((ax * u * u * u + 3 * bx * u * u * t + 3 * cx * u * t * t + x * t * t * t) / nn),
                (int)((ay * u * u * u + 3 * by * u * u * t + 3 * cy * u * t * t + y * t * t * t) / nn));
    }
    vg_line(x, y);
}

/* four curves; k: 0.5523 of the radius */
static void ring(int cx, int cy, int rx, int ry, int back)
{
    int kx = (int)((int64_t)rx * 36195 >> 16), ky = (int)((int64_t)ry * 36195 >> 16);
    if (back) { ry = -ry; ky = -ky; }
    vg_move(cx + rx, cy);
    vg_cubic(cx + rx, cy + ky, cx + kx, cy + ry, cx, cy + ry);
    vg_cubic(cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy);
    vg_cubic(cx - rx, cy - ky, cx - kx, cy - ry, cx, cy - ry);
    vg_cubic(cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy);
    vg_close();
}
void vg_ellipse(int cx, int cy, int rx, int ry) { ring(cx, cy, rx, ry, 0); }
void vg_hole(int cx, int cy, int rx, int ry) { ring(cx, cy, rx, ry, 1); }

void vg_rect(int x, int y, int w, int h)
{
    vg_move(x, y); vg_line(x + w, y); vg_line(x + w, y + h); vg_line(x, y + h); vg_close();
}

void vg_rrect(int x, int y, int w, int h, int r)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { vg_rect(x, y, w, h); return; }
    int k = r - (int)((int64_t)r * 36195 >> 16);
    vg_move(x + r, y);
    vg_line(x + w - r, y); vg_cubic(x + w - k, y, x + w, y + k, x + w, y + r);
    vg_line(x + w, y + h - r); vg_cubic(x + w, y + h - k, x + w - k, y + h, x + w - r, y + h);
    vg_line(x + r, y + h); vg_cubic(x + k, y + h, x, y + h - k, x, y + h - r);
    vg_line(x, y + r); vg_cubic(x, y + k, x + k, y, x + r, y);
    vg_close();
}

void vg_rod(int x0, int y0, int x1, int y1, int w0, int w1)
{
    int dx = x1 - x0, dy = y1 - y0, l = vg_isqrt((uint64_t)((int64_t)dx * dx + (int64_t)dy * dy));
    if (l < 1) { vg_ellipse(x0, y0, w0 / 2, w0 / 2); return; }
    /* across the line, as long as half its width; along it for the round ends */
    int ax = (int)((int64_t)-dy * (w0 / 2) / l), ay = (int)((int64_t)dx * (w0 / 2) / l);
    int bx = (int)((int64_t)-dy * (w1 / 2) / l), by = (int)((int64_t)dx * (w1 / 2) / l);
    int kax = (int)((int64_t)ax * 36195 >> 16), kay = (int)((int64_t)ay * 36195 >> 16);
    int kbx = (int)((int64_t)bx * 36195 >> 16), kby = (int)((int64_t)by * 36195 >> 16);
    vg_move(x0 - ax, y0 - ay);
    vg_line(x1 - bx, y1 - by);
    vg_cubic(x1 - bx + kby, y1 - by - kbx, x1 + by - kbx, y1 - bx - kby, x1 + by, y1 - bx);
    vg_cubic(x1 + by + kbx, y1 - bx + kby, x1 + bx + kby, y1 + by - kbx, x1 + bx, y1 + by);
    vg_line(x0 + ax, y0 + ay);
    vg_cubic(x0 + ax - kay, y0 + ay + kax, x0 - ay + kax, y0 + ax + kay, x0 - ay, y0 + ax);
    vg_cubic(x0 - ay - kax, y0 + ax - kay, x0 - ax - kay, y0 - ay + kax, x0 - ax, y0 - ay);
    vg_close();
}

void vg_poly(const int *xy, int n)
{
    /* clockwise, whatever the order of the corners */
    int64_t a = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) a += (int64_t)xy[2 * j] * xy[2 * i + 1] - (int64_t)xy[2 * i] * xy[2 * j + 1];
    for (int i = 0; i < n; i++) {
        int k = a >= 0 ? i : n - 1 - i;
        if (!i) vg_move(xy[2 * k], xy[2 * k + 1]); else vg_line(xy[2 * k], xy[2 * k + 1]);
    }
    vg_close();
}

/* =============================================================== paints */
const vg_paint_t *vg_solid(uint32_t c, int a)
{
    static vg_paint_t p;
    p.kind = 0; p.lut[0] = c; p.la[0] = 256; p.alpha = a;
    return &p;
}

static void stops(vg_paint_t *p, const vg_stop_t *s, int n)
{
    for (int t = 0, k = 0; t <= 256; t++) {
        while (k < n - 1 && t > s[k + 1].at) k++;
        if (k == n - 1 || t <= s[k].at) { p->lut[t] = s[k].c; p->la[t] = (uint16_t)s[k].a; continue; }
        int d = s[k + 1].at - s[k].at, f = (t - s[k].at) * 256 / d;
        p->lut[t] = vg_mix(s[k].c, s[k + 1].c, f);
        p->la[t] = (uint16_t)(s[k].a + ((s[k + 1].a - s[k].a) * f >> 8));
    }
}

const vg_paint_t *vg_linear(int x0, int y0, int x1, int y1, const vg_stop_t *s, int n, int a)
{
    static vg_paint_t p;
    p.kind = 1; p.x = x0; p.y = y0; p.dx = x1 - x0; p.dy = y1 - y0; p.alpha = a;
    stops(&p, s, n);
    return &p;
}

const vg_paint_t *vg_radial(int cx, int cy, int rx, int ry, const vg_stop_t *s, int n, int a)
{
    static vg_paint_t p;
    p.kind = 2; p.x = cx; p.y = cy; p.dx = rx > 0 ? rx : 1; p.dy = ry > 0 ? ry : 1; p.alpha = a;
    stops(&p, s, n);
    return &p;
}

/* ============================================================== filling */
static int by_y(const void *a, const void *b)
{
    int p = ((const edge_t *)a)->y0, q = ((const edge_t *)b)->y0;
    return p < q ? -1 : p > q;
}

#define WMAX 1024
static int32_t acc[WMAX + 4];

/* one line's part of an edge: from xa to xb while y goes down by dy (1/256
 * pixel); x from the left border of the box, w pixels wide */
static inline void part(int xa, int xb, int dy, int w)
{
    if (!dy) return;
    if (xa <= 0 && xb <= 0) { acc[0] += dy * 256; return; }
    if (xa >= w << 8 && xb >= w << 8) return;
    int ca = xa >> 8, cb = xb >> 8;
    if (ca == cb && ca >= 0) {
        int f = ((xa & 255) + (xb & 255)) >> 1;
        acc[ca] += dy * (256 - f);
        acc[ca + 1] += dy * f;
        return;
    }
    if (xa > xb) { int t = xa; xa = xb; xb = t; ca = xa >> 8; }
    int64_t per = ((int64_t)dy << 20) / (xb - xa);
    int done = 0, x = xa;
    if (x < 0) {                                       /* what lies left of the box counts in full */
        int d = (int)((int64_t)-x * per >> 20);
        acc[0] += d * 256; done = d; x = 0; ca = 0;
    }
    for (int c = ca; c < w; c++) {
        int e = (c + 1) << 8, last = e >= xb;
        if (last) e = xb;
        int d = last ? dy - done : (int)((int64_t)(e - xa) * per >> 20) - done;
        int f = ((x - (c << 8)) + (e - (c << 8))) >> 1;
        acc[c] += d * (256 - f);
        acc[c + 1] += d * f;
        done += d; x = e;
        if (last) return;
    }
}

/* the coverage of the line y into cov[0 .. w-1] (0 .. 256), of the box that
 * starts at pixel x0; *first: edges before it are above this line for good */
static void line_cov(int y, int x0, int w, uint16_t *cov, int *first, int *from, int *to)
{
    int top = y << 8, bot = top + 256, lo = w, hi = -1;
    while (*first < En && E[*first].y1 <= top) (*first)++;
    memset(acc, 0, (size_t)(w + 2) * sizeof acc[0]);
    for (int i = *first; i < En && E[i].y0 < bot; i++) {
        const edge_t *e = &E[i];
        if (e->y1 <= top) continue;
        int ya = e->y0 > top ? e->y0 : top, yb = e->y1 < bot ? e->y1 : bot;
        int xa = e->x0 + (int)((ya - e->y0) * e->slope >> 16) - (x0 << 8);
        int xb = e->x0 + (int)((yb - e->y0) * e->slope >> 16) - (x0 << 8);
        int l = (xa < xb ? xa : xb) >> 8, h = ((xa > xb ? xa : xb) >> 8) + 1;
        if (l < lo) lo = l;
        if (h > hi) hi = h;
        part(xa, xb, e->dir * (yb - ya), w);
    }
    if (lo < 0) lo = 0;
    if (hi >= w) hi = w - 1;
    int32_t s = 0;
    for (int x = 0; x < lo && x < w; x++) s += acc[x];
    for (int x = lo; x <= hi; x++) {
        s += acc[x];
        int c = (s < 0 ? -s : s) >> 8;
        cov[x] = (uint16_t)(c > 256 ? 256 : c);
    }
    *from = lo; *to = hi;
}

static void ready(void)
{
    vg_close();
    if (!sorted) { qsort(E, (size_t)En, sizeof *E, by_y); sorted = 1; }
}

void vg_fill(vg_t *v, const vg_paint_t *p)
{
    static uint16_t cov[WMAX + 4];
    ready();
    if (!En || !p->alpha) return;
    int bx0 = Bx0 >> 8, bx1 = (Bx1 >> 8) + 1, by0 = By0 >> 8, by1 = (By1 + 255) >> 8, first = 0;
    if (bx0 < v->x0) bx0 = v->x0;
    if (bx1 > v->x1) bx1 = v->x1;
    if (by0 < v->y0) by0 = v->y0;
    if (by1 > v->y1) by1 = v->y1;
    int w = bx1 - bx0;
    if (w <= 0 || w > WMAX) return;
    int64_t len2 = p->kind == 1 ? (int64_t)p->dx * p->dx + (int64_t)p->dy * p->dy : 1;
    if (!len2) len2 = 1;
    /* along a line: t * 65536 grows by this much for each pixel */
    int64_t tx = p->kind == 1 ? ((int64_t)p->dx * 256 << 24) / len2 : 0;
    int64_t ix = p->kind == 2 ? (1 << 28) / p->dx : 0, iy = p->kind == 2 ? (1 << 28) / p->dy : 0;
    for (int y = by0; y < by1; y++) {
        int a, b;
        line_cov(y, bx0, w, cov, &first, &a, &b);
        uint32_t *d = v->px + (long)y * v->w + bx0;
        int64_t t = 0, ry2 = 0;
        if (p->kind == 1) {
            int64_t rx = ((bx0 + a) << 8) + 128 - p->x, ry = (y << 8) + 128 - p->y;
            t = ((rx * p->dx + ry * p->dy) << 16) / (len2 >> 8 ? len2 >> 8 : 1);          /* 256 = the end, 16 more bits */
        } else if (p->kind == 2) {
            int64_t ry = ((int64_t)((y << 8) + 128 - p->y) * iy) >> 16;                    /* 4096 = the radius */
            ry2 = ry * ry;
        }
        for (int x = a; x <= b; x++, t += tx) {
            int c = cov[x], k = 0;
            if (!c) continue;
            if (p->kind == 1) { int64_t q = t >> 16; k = q < 0 ? 0 : q > 256 ? 256 : (int)q; }
            else if (p->kind == 2) {
                int64_t rx = ((int64_t)(((bx0 + x) << 8) + 128 - p->x) * ix) >> 16, r2 = rx * rx + ry2;
                k = r2 >= 4096 * 4096 ? 256 : vg_isqrt((uint32_t)r2) >> 4;
            }
            int al = p->la[k] * p->alpha >> 8;
            al = al * c >> 8;
            if (!al) continue;
            uint32_t col = p->lut[k];
            if (v->layer == VG_FLAT) d[x] = al >= 256 ? col : vg_mix_fast(d[x], col, (unsigned)al);
            else if (v->layer == VG_ATOP) {
                unsigned da = d[x] >> 24;
                uint32_t m = (((col & 0xff00ff) * (da + (da >> 7))) >> 8 & 0xff00ff) | (((col & 0xff00) * (da + (da >> 7))) >> 8 & 0xff00);
                d[x] = da << 24 | vg_mix_fast(d[x], m, (unsigned)al);
            } else {
                unsigned a8 = (unsigned)(al * 255) >> 8;
                uint32_t pre = al >= 256 ? 0xff000000u | col
                             : a8 << 24 | (((col & 0xff00ff) * (unsigned)al) >> 8 & 0xff00ff) | (((col & 0xff00) * (unsigned)al) >> 8 & 0xff00);
                uint32_t o = d[x];
                unsigned kk = 256 - ((pre >> 24) + (pre >> 31));
                d[x] = pre + ((((o & 0xff00ff) * kk) >> 8 & 0xff00ff) | (((o >> 8 & 0xff00ff) * kk) & 0xff00ff00));
            }
        }
    }
}

void vg_mask(uint8_t *m, int w, int h)
{
    static uint16_t cov[WMAX + 4];
    int first = 0, a, b;
    ready();
    if (w > WMAX) return;
    for (int y = 0; y < h; y++) {
        memset(m + (long)y * w, 0, (size_t)w);
        line_cov(y, 0, w, cov, &first, &a, &b);
        for (int x = a; x <= b; x++) m[(long)y * w + x] = (uint8_t)(cov[x] > 255 ? 255 : cov[x]);
    }
}

/* ============================================================== letters */
static const vglyph_t *glyph_of(const vface_t *f, unsigned cp)
{
    int lo = 0, hi = f->n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (f->g[m].cp == cp) return &f->g[m];
        if (f->g[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    return NULL;
}

static unsigned next_cp(const char **ps)
{
    const unsigned char *p = (const unsigned char *)*ps;
    unsigned c = *p++, v = c;
    int n = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
    if (n < 0) { *ps = (const char *)p; return '?'; }
    if (n) v = c & (0x3f >> n);
    for (; n > 0; n--, p++) {
        if ((*p & 0xc0) != 0x80) { *ps = (const char *)p; return '?'; }
        v = v << 6 | (*p & 0x3f);
    }
    *ps = (const char *)p;
    return v;
}

static const vglyph_t *pick(const vface_t *f, const char **s)
{
    const vglyph_t *g = glyph_of(f, next_cp(s));
    return g ? g : glyph_of(f, '?');
}

static inline int em(int v, int size) { return (int)(((int64_t)v * size + 1024) >> 11); }

int vg_text_w(int face, int size, const char *s)
{
    int w = 0;
    while (*s) w += em(pick(&VF_FACES[face], &s)->adv, size);
    return w;
}

int vg_cap(int face, int size) { (void)face; return em(1490, size); }

void vg_letters(int face, int size, int x, int base, const char *s)
{
    const vface_t *f = &VF_FACES[face];
    while (*s) {
        const vglyph_t *g = pick(f, &s);
        const int16_t *p = f->p + g->off;
        for (int c = 0; c < g->ncont; c++) {
            int n = *p++;
#define PX(i) (x + em(p[2 * ((i) % n)] >> 1, size))
#define PY(i) (base + em(p[2 * ((i) % n) + 1], size))
#define ON(i) (p[2 * ((i) % n)] & 1)
            vg_move(PX(0), PY(0));                     /* (the first point always lies on the line) */
            for (int i = 1; i <= n; i++) {
                if (ON(i)) { vg_line(PX(i), PY(i)); continue; }
                if (ON(i + 1)) { vg_quad(PX(i), PY(i), PX(i + 1), PY(i + 1)); i++; }
                else vg_quad(PX(i), PY(i), (PX(i) + PX(i + 1)) / 2, (PY(i) + PY(i + 1)) / 2);
            }
            vg_close();
            p += 2 * n;
        }
        x += em(g->adv, size);
    }
}

void vg_text(vg_t *v, int face, int size, int x, int base, const char *s, uint32_t c, int a)
{
    vg_new();
    vg_letters(face, size, x, base, s);
    vg_fill(v, vg_solid(c, a));
}
void vg_text_r(vg_t *v, int face, int size, int xr, int base, const char *s, uint32_t c, int a)
{
    vg_text(v, face, size, xr - vg_text_w(face, size, s), base, s, c, a);
}
void vg_text_c(vg_t *v, int face, int size, int xm, int base, const char *s, uint32_t c, int a)
{
    vg_text(v, face, size, xm - vg_text_w(face, size, s) / 2, base, s, c, a);
}
