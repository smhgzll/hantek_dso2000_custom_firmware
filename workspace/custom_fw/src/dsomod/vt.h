/* vt.h - the terminal engine (vt.c): bytes in, a grid of cells out.
 * The scope's Terminal screen (term_ui.c) and the web page's Terminal tab
 * (term_web.c) both use it. No files, no drawing: make test-term. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define VT_MINC 20
#define VT_MAXC 200
#define VT_MINR 5
#define VT_MAXR 80

/* attributes of a cell; VA_FG / VA_BG: fg / bg hold a colour (0..255, the
 * xterm palette), otherwise the cell has the terminal's own one */
enum { VA_BOLD = 1, VA_DIM = 2, VA_ITALIC = 4, VA_UL = 8, VA_REV = 16, VA_HIDE = 32,
       VA_STRIKE = 64, VA_FG = 128, VA_BG = 256 };
typedef struct { uint16_t ch, at; uint8_t fg, bg; } vtcell_t;   /* ch 0: never written */

typedef struct { int x, y, origin, g0, g1, gl; vtcell_t pen; } vtsave_t;

typedef struct {
    int w, h;
    vtcell_t *scr[2];                /* w * h cells: the screen, the alternate screen */
    int alt;
    int x, y, wrap;                  /* the cursor; wrap: the next character starts a new line */
    int top, bot;                    /* the scroll region, rows */
    vtcell_t pen;                    /* attributes of what is written next */
    int autowrap, origin, insert, newline, show, appkeys;
    int g0, g1, gl;                  /* character sets: 1 = DEC line drawing; gl: g1 in use */
    vtsave_t save[2];
    uint8_t tab[VT_MAXC];
    uint8_t dirty[VT_MAXR];          /* row changed: set here, cleared by who drew it */
    /* lines that left the screen at the top: a ring of hcap lines of w cells */
    vtcell_t *hist;
    int hcap, hlen, hnext;
    uint32_t htotal;                 /* all that ever left */
    char title[80];
    int title_new, bell;             /* set here, cleared by who showed it */
    char rep[160];                   /* answers for the program (cursor position, ...) */
    int nrep;
    /* the parser */
    int st, np, p[16], priv, inter, osc_n;
    char osc[96];
    uint32_t u8; int u8n;
    uint16_t last;                   /* for REP */
} vt_t;

int  vt_init(vt_t *v, int w, int h, int hist);    /* 0 ok; sizes are clipped to the limits */
void vt_free(vt_t *v);
int  vt_resize(vt_t *v, int w, int h);            /* 0 ok; nothing is re-wrapped */
void vt_write(vt_t *v, const void *p, size_t n);
/* row y of the screen; y < 0: the lines that left it, -1 the newest. NULL: no such row */
const vtcell_t *vt_row(const vt_t *v, int y);
void vt_dirty_all(vt_t *v);
uint32_t vt_rgb(int i);                           /* palette colour 16..255 */
int  vt_utf8(char *out, unsigned cp);             /* bytes written (1..3) */
