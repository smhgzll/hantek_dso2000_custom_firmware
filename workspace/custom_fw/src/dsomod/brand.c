/* brand.c - dsomod's mark and wordmark (docs/BRAND.md) on dsomod's own
 * screens, in the colours of the display theme in use.
 *
 * The artwork is brand_art.h: alpha masks made from the SVG drawing by
 * scripts/brand/mkbrand.py, at their place on the 800 x 480 screen (the
 * small mark's at its own corner). Each layer gets its colour here, from
 * the theme (the formulas of mkbrand.py's tint()): the tile a vertical
 * gradient from panel_hi (a little towards the accent) to panel, its rim,
 * the graticule dots in the axis colour, the trace from CH2 on the left to
 * the accent on the right with a glow in the accent (not on light themes),
 * "dso" in the text colour and "mod" in the accent.
 *
 * Everything is blended at 8 bits per colour into the back buffer;
 * fb_flush() dithers it for the scope's RGB565 framebuffer, the same as
 * the gradients around it. Cost: about 60,000 blended pixels for the
 * splash art, integer arithmetic only, no division per pixel.
 */
#include "dsomod.h"
#include "ui.h"
#include "brand.h"
#include "brand_art.h"
#include <string.h>

#define ART_W 800
#define ART_H 480
_Static_assert(BRAND_MARK_SMALL_PX == BRAND_SMALL_SIZE, "brand.h and brand_art.h disagree");

static inline uint32_t mixc(uint32_t a, uint32_t b, unsigned t)     /* t 0..256 */
{
    unsigned u = 256 - t;
    return (((a >> 16 & 255) * u + (b >> 16 & 255) * t) >> 8) << 16 |
           (((a >> 8 & 255) * u + (b >> 8 & 255) * t) >> 8) << 8 |
           (((a & 255) * u + (b & 255) * t) >> 8);
}

/* PackBits (see brand_art.h) into out, n bytes; -1 if the data is short */
static int unpack(const brand_mask_t *m, uint8_t *out)
{
    const uint8_t *s = m->data;
    uint32_t i = 0, o = 0, n = m->size;
    while (o < n) {
        unsigned c = s[i++];
        if (c < 128) {
            if (o + c + 1 > n) return -1;
            memcpy(out + o, s + i, c + 1);
            i += c + 1; o += c + 1;
        } else {
            unsigned k = c - 125;
            if (o + k > n) return -1;
            memset(out + o, s[i++], k);
            o += k;
        }
    }
    return 0;
}

static uint8_t g_mask[160 * 128];

/* a layer's colour: flat, top to bottom, or left to right */
enum { COL_FLAT, COL_VGRAD, COL_HGRAD };
typedef struct { int kind; uint32_t a, b; int lo, hi; } paint_t;

/* one layer of the artwork, blended into the back buffer with its mask's
 * corner at (x + m->x, y + m->y); a COL_HGRAD paint runs from lo to hi in
 * the artwork's coordinates (those of m->x) */
static void layer(fb_t *fb, int k, int x, int y, const paint_t *p)
{
    const brand_mask_t *m = &BRAND_MASKS[k];
    if ((size_t)m->w * m->h > sizeof g_mask || m->w > 160 || unpack(m, g_mask)) return;
    static uint32_t col[160];                    /* COL_HGRAD: a colour per column */
    if (p->kind == COL_HGRAD)
        for (int i = 0; i < m->w; i++) {
            int u = m->x + i;
            col[i] = mixc(p->a, p->b, u <= p->lo ? 0 : u >= p->hi ? 256 : (unsigned)((u - p->lo) * 256 / (p->hi - p->lo)));
        }
    for (int j = 0; j < m->h; j++) {
        int yy = y + m->y + j;
        if (yy < 0 || yy >= fb->h) continue;
        uint32_t c = p->a, *row = fb->back + (size_t)yy * fb->w;
        if (p->kind == COL_VGRAD)
            c = mixc(p->a, p->b, (unsigned)((j * 256) / (m->h > 1 ? m->h - 1 : 1)));
        const uint8_t *a = g_mask + j * m->w;
        for (int i = 0; i < m->w; i++) {
            int xx = x + m->x + i;
            unsigned al = a[i];
            if (!al || xx < 0 || xx >= fb->w) continue;
            if (p->kind == COL_HGRAD) c = col[i];
            row[xx] = al == 255 ? c : mixc(row[xx], c, al + (al >> 7));
        }
    }
}

int brand_splash_art(fb_t *fb)
{
    if (fb->w < ART_W || fb->h < ART_H) return -1;
    const uitheme_t *t = ui_theme();
    const uint32_t *c = t->c;
    int ox = (fb->w - ART_W) / 2, oy = (fb->h - ART_H) / 2;
    uint32_t acc = c[TC_ACCENT];

    /* the mark */
    paint_t tile = { COL_VGRAD, ui_mix(c[TC_PANEL_HI], acc, 46), c[TC_PANEL], 0, 0 };
    paint_t rim = { COL_FLAT, ui_mix(c[TC_PANEL_HI], acc, 128), 0, 0, 0 };
    paint_t dots = { COL_FLAT, c[TC_AXIS], 0, 0, 0 };
    paint_t glow = { COL_FLAT, acc, 0, 0, 0 };
    paint_t trace = { COL_HGRAD, c[TC_CH2], acc, BRAND_TRACE_X0, BRAND_TRACE_X1 };
    layer(fb, BRAND_TILE, ox, oy, &tile);
    layer(fb, BRAND_RIM, ox, oy, &rim);
    layer(fb, BRAND_DOTS, ox, oy, &dots);
    if (!t->light) layer(fb, BRAND_GLOW, ox, oy, &glow);    /* no glow on a light background */
    layer(fb, BRAND_TRACE, ox, oy, &trace);

    /* the wordmark: "dso" in the text colour, "mod" in the accent (moved
     * towards the text colour if it would not read on the background) */
    paint_t dso = { COL_FLAT, c[TC_TEXT], 0, 0, 0 };
    paint_t mod = { COL_FLAT, ui_readable(acc, c[TC_BG]), 0, 0, 0 };
    layer(fb, BRAND_DSO, ox, oy, &dso);
    layer(fb, BRAND_MOD, ox, oy, &mod);
    return 0;
}

int brand_mark_small(fb_t *fb, int x, int y)
{
    const uint32_t *c = ui_theme()->c;
    uint32_t acc = c[TC_ACCENT];
    paint_t tile = { COL_VGRAD, ui_mix(c[TC_PANEL_HI], acc, 46), c[TC_PANEL], 0, 0 };
    paint_t trace = { COL_HGRAD, c[TC_CH2], acc, BRAND_SMALL_TRACE_X0, BRAND_SMALL_TRACE_X1 };
    layer(fb, BRAND_SMALL_TILE, x, y, &tile);
    layer(fb, BRAND_SMALL_TRACE, x, y, &trace);
    return BRAND_SMALL_SIZE;
}

void brand_art_geometry(int *word_x, int *word_w, int *tag_base, int *mark_y, int *mark_size)
{
    if (word_x) *word_x = BRAND_WORD_X;
    if (word_w) *word_w = BRAND_WORD_W;
    if (tag_base) *tag_base = BRAND_TAG_BASE;
    if (mark_y) *mark_y = BRAND_MARK_Y;
    if (mark_size) *mark_size = BRAND_MARK_SIZE;
}
