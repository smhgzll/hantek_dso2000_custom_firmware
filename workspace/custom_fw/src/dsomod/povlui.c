/* povlui.c - nograb.so: the overlay's panels (overlay.h) in the display
 * theme's style.
 *
 * povl.c maps /tmp/dsomod-overlay and, for each live panel, first offers it
 * here (povl_styled). While the theme's cards are on (theme_ui: a theme,
 * renderer dsomod, ui = cards) this draws it into the wave area's RGB565
 * frame: a rounded card in the theme's panel colours with a hairline
 * border, anti-aliased text (ptext.c's faces: Inter, and JetBrains Mono for
 * lines whose columns are made with spaces), a plotting area in the theme's
 * background, grid and axis colours, anti-aliased series lines, and axis
 * labels on small chips. Otherwise it returns 0 and povl.c draws the panel
 * as before (8x16 font, square box).
 *
 * Geometry is the overlay's own: a graph box at x, y, w, h (1/1000 of the
 * wave area), points and labels in 0..65535 of the plotting area, so every
 * point and label lands where the writer put it; only the look changes.
 * A colour tagged with a role (overlay.h: title, text, axis, a series, ...)
 * takes the colour the theme in use gives that role, so a panel that stays
 * up (a finished Bode plot) follows a theme change; an untagged colour is
 * the writer's. One that would not read on the card is moved towards the
 * theme's text colour.
 *
 * Everything is integer arithmetic (no FPU on the scope). Text goes through
 * ptext.c's text_put() into a small 32-bit scratch line, then is blended
 * into the frame, so the glyph data stays in ptext.c only.
 */
#include <stdint.h>
#include <string.h>
#include "overlay.h"
#include "theme.h"
#define DFONTS_IDS_ONLY
#include "dfonts.h"

#define HIDDEN __attribute__((visibility("hidden")))
void theme_ui(ui_params_t *u) HIDDEN;
uint32_t phook_fb(uint32_t rgb) HIDDEN;
int text_put(uint32_t *px, int stride, int x0, int y0, int x1, int y1, int face, const char *s,
             int x, int base, uint32_t fg) HIDDEN;
int povl_styled(uint16_t *pix, int w, int h, const ovl_panel_t *p) HIDDEN;
int pspec_top(void) HIDDEN;                      /* pspec.c: below the spectrum's header */

typedef struct { uint16_t *pix; int w, h; } s16_t;

/* ------------------------------------------------------------ colours */
static inline uint16_t to565(uint32_t c)
{
    return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x001f));
}

static inline uint32_t mix(uint32_t a, uint32_t b, unsigned t)       /* t 0..256 */
{
    uint32_t rb = ((a & 0xff00ff) * (256 - t) + (b & 0xff00ff) * t) >> 8 & 0xff00ff;
    uint32_t g = ((a & 0xff00) * (256 - t) + (b & 0xff00) * t) >> 8 & 0xff00;
    return rb | g;
}

static int luma(uint32_t c) { return (int)((c >> 16 & 255) * 77 + (c >> 8 & 255) * 151 + (c & 255) * 28) >> 8; }

/* c, moved towards the theme's text colour until it reads on bg */
static uint32_t readable(uint32_t c, uint32_t bg, uint32_t text)
{
    int lb = luma(bg);
    for (unsigned k = 0; k <= 256; k += 64) {
        uint32_t m = mix(c, text, k);
        int d = luma(m) - lb;
        if (d < 0) d = -d;
        if (d >= 80) return m;
    }
    return text;
}

/* a colour from the overlay, in framebuffer order: a role (overlay.h) in
 * the theme's colour for it, else the writer's colour as it is */
static uint32_t role_col(const ui_params_t *u, uint32_t rgb)
{
    const uint32_t *c = u->c;
    switch (OVL_ROLE(rgb)) {
    case OC_TEXT: case OC_TITLE: return c[TC_TEXT];
    case OC_TEXT2: return mix(c[TC_TEXT], c[TC_TEXT_DIM], 96);
    case OC_DIM:   return c[TC_TEXT_DIM];
    case OC_AXIS:  return mix(c[TC_TEXT_DIM], c[TC_TEXT], 64);
    case OC_OK: case OC_S3: return c[TC_RUN];
    case OC_ERR:   return c[TC_STOP];
    case OC_WARN:  return mix(c[TC_STOP], c[TC_CH1], 128);
    case OC_BOX:   return c[TC_PANEL];
    case OC_FRAME: return c[TC_PANEL_HI];
    case OC_GRID:  return c[TC_GRID];
    case OC_S1:    return c[TC_CH2];
    case OC_S2:    return c[TC_MATH];
    }
    return phook_fb(rgb);
}

static inline uint16_t blend565(uint16_t d, uint16_t s, unsigned a)  /* a 0..256 */
{
    if (a >= 256) return s;
    a = (a + 4) >> 3;
    uint32_t dd = (d | (uint32_t)d << 16) & 0x07e0f81fu, ss = (s | (uint32_t)s << 16) & 0x07e0f81fu;
    uint32_t m = (dd * (32 - a) + ss * a) >> 5 & 0x07e0f81fu;
    return (uint16_t)(m | m >> 16);
}

static inline void px(const s16_t *s, int x, int y, uint16_t c, unsigned a)
{
    if (a && x >= 0 && y >= 0 && x < s->w && y < s->h) {
        uint16_t *p = s->pix + y * s->w + x;
        *p = blend565(*p, c, a);
    }
}

/* ------------------------------------------------------------- shapes */
static unsigned isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
        b >>= 2;
    }
    return r;
}

/* coverage 0..256 of pixel (i, j) of a w x h box with corner radius r
 * (256 away from the corners) */
static unsigned corner_cov(int i, int j, int w, int h, int r)
{
    int cx = i < r ? r : i >= w - r ? w - r : -1;
    int cy = j < r ? r : j >= h - r ? h - r : -1;
    if (cx < 0 || cy < 0) return 256;
    int dx = i * 16 + 8 - cx * 16, dy = j * 16 + 8 - cy * 16;
    int cov = r * 16 + 8 - (int)isqrt((uint32_t)(dx * dx + dy * dy));
    return cov <= 0 ? 0 : cov >= 16 ? 256 : (unsigned)cov << 4;
}

static int clamp_r(int r, int w, int h)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    return r < 0 ? 0 : r;
}

/* a rounded box, top..bot gradient, alpha 0..256 (256: plain stores) */
static void rrect(const s16_t *s, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot, unsigned alpha)
{
    r = clamp_r(r, w, h);
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= s->h) continue;
        uint16_t c = to565(h > 1 ? mix(top, bot, (unsigned)(j * 256 / (h - 1))) : top);
        int edge = j < r || j >= h - r;
        uint16_t *row = s->pix + yy * s->w;
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            if (xx < 0 || xx >= s->w) continue;
            unsigned a = edge && (i < r || i >= w - r) ? alpha * corner_cov(i, j, w, h, r) >> 8 : alpha;
            if (a >= 256) row[xx] = c;
            else if (a) row[xx] = blend565(row[xx], c, a);
        }
    }
}

static void rrect_line(const s16_t *s, int x, int y, int w, int h, int r, uint32_t col, unsigned alpha)
{
    if (w < 2 || h < 2) return;
    r = clamp_r(r, w, h);
    uint16_t c = to565(col);
    for (int j = 0; j < h; j++) {
        if (j >= r && j < h - r && j && j != h - 1) {
            px(s, x, y + j, c, alpha);
            px(s, x + w - 1, y + j, c, alpha);
            continue;
        }
        for (int i = 0; i < w; i++) {
            int cx = i < r ? r : i >= w - r ? w - r : -1;
            int cy = j < r ? r : j >= h - r ? h - r : -1;
            if (cx >= 0 && cy >= 0) {
                int dx = i * 16 + 8 - cx * 16, dy = j * 16 + 8 - cy * 16;
                int off = (int)isqrt((uint32_t)(dx * dx + dy * dy)) - (r * 16 - 8);
                if (off < 0) off = -off;
                if (off < 16) px(s, x + i, y + j, c, alpha * (unsigned)(16 - off) >> 4);
            } else if (i == 0 || j == 0 || i == w - 1 || j == h - 1)
                px(s, x + i, y + j, c, alpha);
        }
    }
}

static void hline(const s16_t *s, int x, int y, int w, uint32_t c, unsigned a)
{
    uint16_t c16 = to565(c);
    for (int i = 0; i < w; i++) px(s, x + i, y, c16, a);
}

static void vline(const s16_t *s, int x, int y, int h, uint32_t c, unsigned a)
{
    uint16_t c16 = to565(c);
    for (int j = 0; j < h; j++) px(s, x, y + j, c16, a);
}

/* an anti-aliased line between points in 1/16 pixel, about width_q8/256
 * pixels wide (box filter across the line), clipped to the box cx0..cx1,
 * cy0..cy1 */
static void aline(const s16_t *s, int x0, int y0, int x1, int y1, int width_q8, uint16_t c,
                  int cx0, int cy0, int cx1, int cy1)
{
    int dx = x1 - x0, dy = y1 - y0;
    int steep = (dy < 0 ? -dy : dy) > (dx < 0 ? -dx : dx);
    if (steep) { int t = x0; x0 = y0; y0 = t; t = x1; x1 = y1; y1 = t; t = dx; dx = dy; dy = t; }
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dx = -dx; dy = -dy; }
    /* the span across the major axis grows with the slope: width * sqrt(1 + k^2) */
    int64_t k_q16 = dx ? ((int64_t)dy << 16) / dx : 0;
    uint32_t k2 = (uint32_t)((k_q16 * k_q16) >> 16);           /* k^2, Q16 */
    int span = (int)((int64_t)width_q8 * isqrt((uint32_t)((65536u + k2) >> 0)) >> 8);   /* Q8 */
    int half = span / 2;
    int a = (x0 + 8) >> 4, b = (x1 + 8) >> 4;                   /* major-axis pixels */
    if (b == a) b = a + 1;
    for (int m = a; m < b; m++) {
        int mc = m * 16 + 8;                                     /* pixel centre, 1/16 */
        int64_t t = mc - x0;
        int yq = dx ? (int)(((int64_t)y0 << 4) + ((t * dy) << 4) / dx) : y0 << 4;   /* minor, Q8 */
        int lo = yq - half, hi = yq + half;
        for (int n = (lo >> 8) - 1; n <= (hi >> 8) + 1; n++) {
            int p0 = n * 256, p1 = p0 + 256;                     /* the pixel's extent, Q8 */
            int ov = (hi < p1 ? hi : p1) - (lo > p0 ? lo : p0);
            if (ov <= 0) continue;
            int X = steep ? n : m, Y = steep ? m : n;
            if (X < cx0 || X >= cx1 || Y < cy0 || Y >= cy1) continue;
            px(s, X, Y, c, (unsigned)(ov > 256 ? 256 : ov));
        }
    }
}

/* -------------------------------------------------------------- text */
#define TXT_W 640
#define TXT_H 28
static uint32_t g_txt[TXT_W * TXT_H];

/* the faces' 116 characters; anything else is drawn as '?' */
static int text_w(int face, const char *t, int max, char *out, int osz)
{
    int n = 0;
    for (int i = 0; i < max && t[i] && n < osz - 1; i++) out[n++] = t[i];
    out[n] = 0;
    int w = text_put(NULL, 0, 0, 0, 0, 0, face, out, 0, 0, 0xff000000u);
    if (w >= 0) return w;
    n = 0;                                                       /* plain ASCII then */
    for (int i = 0; i < max && t[i] && n < osz - 1; i++) {
        unsigned char ch = (unsigned char)t[i];
        if ((ch & 0xc0) == 0x80) continue;
        out[n++] = ch < 0x80 ? (char)ch : '?';
    }
    out[n] = 0;
    w = text_put(NULL, 0, 0, 0, 0, 0, face, out, 0, 0, 0xff000000u);
    return w < 0 ? 0 : w;
}

/* text at pen x, baseline base, clipped to x0..x1; returns its width */
static int text(const s16_t *s, int face, const char *t, int max, int x, int base, uint32_t col, int x0, int x1)
{
    char b[OVL_COLS * 3 + 4];
    int w = text_w(face, t, max, b, (int)sizeof b);
    if (!w) return 0;
    int line = 26, asc = 20;            /* room above and below the baseline for every face used here */
    int tw = w + 4 > TXT_W ? TXT_W : w + 4;
    for (int j = 0; j < line && j < TXT_H; j++) memset(g_txt + j * TXT_W, 0, (size_t)tw * 4);
    text_put(g_txt, TXT_W, 0, 0, tw, line < TXT_H ? line : TXT_H, face, b, 2, asc, 0xff000000u | col);
    uint16_t c16 = to565(col);
    for (int j = 0; j < line && j < TXT_H; j++) {
        int yy = base - asc + j;
        if (yy < 0 || yy >= s->h) continue;
        for (int i = 0; i < tw; i++) {
            unsigned a = g_txt[j * TXT_W + i] >> 24;
            int xx = x - 2 + i;
            if (a && xx >= x0 && xx < x1) px(s, xx, yy, c16, a + (a >> 7));
        }
    }
    return w;
}

/* ------------------------------------------------------------- panels */
#define LINE_H 18

static int line_face(const ovl_panel_t *p, int i)
{
    if (i == 0 && p->style & OVL_ST_TITLE) return DFACE_UI18;
    return p->style & OVL_ST_PROP ? DFACE_UI15 : DFACE_MONO15;
}

static int slen(const char *t, int max)
{
    int n = 0;
    while (n < max && t[n]) n++;
    return n;
}

HIDDEN int povl_styled(uint16_t *pix, int w, int h, const ovl_panel_t *p)
{
    ui_params_t u;
    theme_ui(&u);
    if (!u.on) return 0;
    s16_t s = { pix, w, h };
    const uint32_t *c = u.c;
    uint32_t panel = c[TC_PANEL], text_c = c[TC_TEXT];
    int r = u.radius > 10 ? 10 : u.radius;
    int nl = p->nlines > OVL_LINES ? OVL_LINES : p->nlines;
    int title = nl > 0 && p->style & OVL_ST_TITLE;
    int graph = p->w > 0 && p->h > 0;

    /* the text block's size */
    int tw = 0, th = nl * LINE_H + (title && nl > 1 ? 6 : 0);
    char tmp[OVL_COLS * 3 + 4];
    for (int i = 0; i < nl; i++) {
        int lw = text_w(line_face(p, i), p->line[i].text, OVL_COLS, tmp, (int)sizeof tmp);
        if (lw > tw) tw = lw;
    }
    int bx, by, bw, bh, pad = 10;
    if (graph) {
        bx = p->x * w / 1000; by = p->y * h / 1000;
        bw = p->w * w / 1000; bh = p->h * h / 1000;
    } else {
        if (!tw) return 1;
        bw = tw + 2 * pad; bh = th + 12;
        bx = p->corner == OVL_TR || p->corner == OVL_BR ? w - bw - 6 : p->corner == OVL_TC ? (w - bw) / 2 : 6;
        by = p->corner == OVL_BL || p->corner == OVL_BR ? h - bh - 30 : 6 + pspec_top();
    }
    if (bw < 8 || bh < 8) return 1;

    /* the card */
    if (p->box != OVL_BOX_NONE) {
        unsigned a = p->box == OVL_BOX_SOLID || graph ? 256 : 215;
        rrect(&s, bx, by, bw, bh, r, mix(c[TC_PANEL_HI], panel, 150), panel, a);
        rrect_line(&s, bx, by, bw, bh, r, mix(c[TC_PANEL_HI], c[TC_ACCENT], 70), 230);
    }
    /* the lines; a title gets the accent's hairline under it */
    int y = by + 6;
    for (int i = 0; i < nl; i++) {
        uint32_t lc = readable(role_col(&u, p->line[i].rgb), panel, text_c);
        text(&s, line_face(p, i), p->line[i].text, OVL_COLS, bx + pad, y + 14, lc, bx + 2, bx + bw - 2);
        y += LINE_H;
        if (i == 0 && title && nl > 1) {
            hline(&s, bx + pad, y + 1, (graph ? bw : tw + pad) - 2 * pad + (graph ? 0 : pad), c[TC_ACCENT], 150);
            y += 6;
        }
    }

    /* the plotting area under the lines */
    int ax = bx + 8, ay = by + 6 + th + 6, aw = bw - 16, ah = by + bh - 8 - ay;
    if (aw < 16 || ah < 16 || (!p->nseries && !p->nlabels && !p->grid_x && !p->grid_y)) return 1;
    /* flat: a gradient this small bands in RGB565, and the label chips
     * would stand out on it */
    uint32_t plot_bg = mix(c[TC_BG], panel, 60);
    rrect(&s, ax - 2, ay - 2, aw + 4, ah + 4, r > 4 ? 4 : r, plot_bg, plot_bg, 256);
    uint32_t gc = p->grid_rgb ? mix(c[TC_GRID], c[TC_AXIS], 60) : 0;
    if (gc) {
        for (int g = 1; g < p->grid_x; g++) vline(&s, ax + g * (aw - 1) / p->grid_x, ay, ah, gc, 200);
        for (int g = 1; g < p->grid_y; g++) hline(&s, ax, ay + g * (ah - 1) / p->grid_y, aw, gc, 200);
    }
    if (p->grid_x || p->grid_y) rrect_line(&s, ax - 1, ay - 1, aw + 2, ah + 2, r > 4 ? 4 : r, c[TC_AXIS], 220);

    int ns = p->nseries > OVL_SERIES ? OVL_SERIES : p->nseries;
    for (int k = 0; k < ns; k++) {
        int n = p->series[k].n > OVL_PTS ? OVL_PTS : p->series[k].n;
        uint16_t sc = to565(readable(role_col(&u, p->series[k].rgb), plot_bg, text_c));
        int px0 = 0, py0 = 0;
        for (int i = 0; i < n; i++) {
            int x = ax * 16 + 8 + (int)((uint32_t)p->series[k].x[i] * (uint32_t)(aw - 1) * 16u / 65535u);
            int y = ay * 16 + 8 + (int)((uint32_t)p->series[k].y[i] * (uint32_t)(ah - 1) * 16u / 65535u);
            if (i) aline(&s, px0, py0, x, y, 400, sc, ax - 1, ay - 1, ax + aw + 1, ay + ah + 1);
            else if (n == 1) aline(&s, x - 8, y, x + 8, y, 400, sc, ax - 1, ay - 1, ax + aw + 1, ay + ah + 1);
            px0 = x; py0 = y;
        }
    }

    /* labels: on chips centred on their point (a grid line), moved inside
     * the plotting area at its edges */
    int nb = p->nlabels > OVL_LABELS ? OVL_LABELS : p->nlabels;
    for (int i = 0; i < nb; i++) {
        if (!slen(p->label[i].text, 12)) continue;
        int lw = text_w(DFACE_UI12, p->label[i].text, 12, tmp, (int)sizeof tmp);
        int x = ax + (int)((uint32_t)p->label[i].x * (uint32_t)(aw - 1) / 65535u) - (lw + 6) / 2;
        int y = ay + (int)((uint32_t)p->label[i].y * (uint32_t)(ah - 1) / 65535u) - 8;
        if (x + lw + 6 > ax + aw) x = ax + aw - lw - 6;
        if (y + 16 > ay + ah) y = ay + ah - 16;
        if (x < ax) x = ax;
        if (y < ay) y = ay;
        rrect(&s, x, y, lw + 6, 16, 4, plot_bg, plot_bg, 200);
        uint32_t lc = readable(role_col(&u, p->label[i].rgb), plot_bg, text_c);
        text(&s, DFACE_UI12, p->label[i].text, 12, x + 3, y + 12, lc, ax, ax + aw);
    }
    return 1;
}
