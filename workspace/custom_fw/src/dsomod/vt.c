/* vt.c - a small VT100/xterm terminal: what busybox's shell, vi, less and
 * top, and programs on the other side of an SSH session send.
 *
 * Cursor movement, erase, insert/delete, scroll region, tabs, origin and
 * autowrap modes, the alternate screen, 16/256/true colours (true ones are
 * shown as the nearest of 256), line drawing characters, the window title,
 * and the answers to "where is the cursor" and "what are you". UTF-8 only;
 * every character is one cell wide, so Chinese and emoji do not line up;
 * accents that combine are dropped. Not done: mouse reports, double-size
 * lines, 132 columns, sixel.
 */
#include "vt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { S_GROUND, S_ESC, S_CSI, S_OSC, S_OSC_ESC, S_STR, S_STR_ESC, S_CHARSET, S_HASH };

static int clip(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static vtcell_t *at(vt_t *v, int x, int y) { return v->scr[v->alt] + (size_t)y * v->w + x; }
static void mark(vt_t *v, int y) { v->dirty[y] = 1; }
void vt_dirty_all(vt_t *v) { memset(v->dirty, 1, sizeof v->dirty); }

static vtcell_t blank(const vt_t *v)              /* erased cells keep the background colour */
{
    vtcell_t c = { 0, (uint16_t)(v->pen.at & VA_BG), 0, v->pen.bg };
    return c;
}

static void fill(vtcell_t *c, vtcell_t b, int n) { while (n-- > 0) *c++ = b; }

static void erase(vt_t *v, int y, int x0, int x1)  /* [x0, x1) */
{
    if (x1 > x0) fill(at(v, x0, y), blank(v), x1 - x0);
    mark(v, y);
}

static void tabs(vt_t *v) { for (int i = 0; i < VT_MAXC; i++) v->tab[i] = i % 8 == 0; }

static void home(vt_t *v) { v->x = 0; v->y = v->origin ? v->top : 0; v->wrap = 0; }

static void soft_reset(vt_t *v)
{
    memset(&v->pen, 0, sizeof v->pen);
    v->top = 0; v->bot = v->h - 1;
    v->autowrap = v->show = 1;
    v->origin = v->insert = v->newline = v->appkeys = 0;
    v->g0 = v->g1 = v->gl = 0;
    v->wrap = 0;
    memset(v->save, 0, sizeof v->save);
}

static void reset(vt_t *v)
{
    soft_reset(v);
    v->alt = 1; for (int y = 0; y < v->h; y++) erase(v, y, 0, v->w);
    v->alt = 0; for (int y = 0; y < v->h; y++) erase(v, y, 0, v->w);
    tabs(v);
    home(v);
}

int vt_init(vt_t *v, int w, int h, int hist)
{
    memset(v, 0, sizeof *v);
    v->w = clip(w, VT_MINC, VT_MAXC); v->h = clip(h, VT_MINR, VT_MAXR);
    v->hcap = hist < 0 ? 0 : hist;
    v->scr[0] = calloc((size_t)v->w * v->h, sizeof(vtcell_t));
    v->scr[1] = calloc((size_t)v->w * v->h, sizeof(vtcell_t));
    if (v->hcap) v->hist = calloc((size_t)v->w * v->hcap, sizeof(vtcell_t));
    if (!v->scr[0] || !v->scr[1] || (v->hcap && !v->hist)) { vt_free(v); return -1; }
    reset(v);
    return 0;
}

void vt_free(vt_t *v)
{
    free(v->scr[0]); free(v->scr[1]); free(v->hist);
    memset(v, 0, sizeof *v);
}

static void keep_line(vt_t *v, const vtcell_t *row)
{
    v->htotal++;
    if (!v->hcap) return;
    memcpy(v->hist + (size_t)v->hnext * v->w, row, (size_t)v->w * sizeof *row);
    v->hnext = (v->hnext + 1) % v->hcap;
    if (v->hlen < v->hcap) v->hlen++;
}

const vtcell_t *vt_row(const vt_t *v, int y)
{
    if (y >= v->h || y < -v->hlen) return NULL;
    if (y >= 0) return v->scr[v->alt] + (size_t)y * v->w;
    return v->hist + (size_t)((v->hnext + y + v->hcap) % v->hcap) * v->w;
}

/* rows top..bot move up by n; what leaves the top of the normal screen is kept */
static void scroll_up(vt_t *v, int top, int bot, int n, int keep)
{
    n = clip(n, 0, bot - top + 1);
    if (!n) return;
    if (keep && top == 0 && !v->alt) for (int i = 0; i < n; i++) keep_line(v, at(v, 0, i));
    memmove(at(v, 0, top), at(v, 0, top + n), (size_t)(bot - top + 1 - n) * v->w * sizeof(vtcell_t));
    for (int y = bot - n + 1; y <= bot; y++) erase(v, y, 0, v->w);
    for (int y = top; y <= bot; y++) mark(v, y);
}

static void scroll_down(vt_t *v, int top, int bot, int n)
{
    n = clip(n, 0, bot - top + 1);
    if (!n) return;
    if (bot - top + 1 > n)
        memmove(at(v, 0, top + n), at(v, 0, top), (size_t)(bot - top + 1 - n) * v->w * sizeof(vtcell_t));
    for (int y = top; y < top + n; y++) erase(v, y, 0, v->w);
    for (int y = top; y <= bot; y++) mark(v, y);
}

int vt_resize(vt_t *v, int w, int h)
{
    w = clip(w, VT_MINC, VT_MAXC); h = clip(h, VT_MINR, VT_MAXR);
    if (w == v->w && h == v->h) return 0;
    vtcell_t *s[2], *hs = NULL;
    s[0] = calloc((size_t)w * h, sizeof(vtcell_t));
    s[1] = calloc((size_t)w * h, sizeof(vtcell_t));
    if (v->hcap) hs = calloc((size_t)w * v->hcap, sizeof(vtcell_t));
    if (!s[0] || !s[1] || (v->hcap && !hs)) { free(s[0]); free(s[1]); free(hs); return -1; }
    int cw = w < v->w ? w : v->w;
    /* fewer rows: the top ones leave, so that the cursor's row stays */
    int alt = v->alt, cut = v->y - (h - 1);
    if (cut < 0) cut = 0;
    for (int i = 0; i < v->hlen; i++)               /* oldest first: the ring starts at 0 again */
        memcpy(hs + (size_t)i * w, vt_row(v, i - v->hlen), (size_t)cw * sizeof(vtcell_t));
    int hlen = v->hlen;
    for (int k = 0; k < 2; k++) {
        int c = k == alt ? cut : 0;
        for (int y = 0; y + c < v->h; y++) {
            const vtcell_t *row = v->scr[k] + (size_t)(y + c) * v->w;
            if (y < h) memcpy(s[k] + (size_t)y * w, row, (size_t)cw * sizeof(vtcell_t));
        }
        if (k == 0 && c && v->hcap)
            for (int i = 0; i < c; i++) {
                if (hlen == v->hcap) { memmove(hs, hs + w, (size_t)(hlen - 1) * w * sizeof(vtcell_t)); hlen--; }
                memset(hs + (size_t)hlen * w, 0, (size_t)w * sizeof(vtcell_t));
                memcpy(hs + (size_t)hlen * w, v->scr[0] + (size_t)i * v->w, (size_t)cw * sizeof(vtcell_t));
                hlen++;
            }
    }
    if (!alt) v->htotal += (uint32_t)cut;
    free(v->scr[0]); free(v->scr[1]); free(v->hist);
    v->scr[0] = s[0]; v->scr[1] = s[1]; v->hist = hs;
    v->hlen = hlen; v->hnext = v->hcap ? hlen % v->hcap : 0;
    v->w = w; v->h = h;
    v->x = clip(v->x, 0, w - 1); v->y = clip(v->y - cut, 0, h - 1);
    v->wrap = 0;
    v->top = 0; v->bot = h - 1;
    for (int k = 0; k < 2; k++) {
        v->save[k].x = clip(v->save[k].x, 0, w - 1);
        v->save[k].y = clip(v->save[k].y, 0, h - 1);
    }
    vt_dirty_all(v);
    return 0;
}

/* ------------------------------------------------------------- characters */
int vt_utf8(char *o, unsigned cp)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xc0 | cp >> 6); o[1] = (char)(0x80 | (cp & 0x3f)); return 2; }
    o[0] = (char)(0xe0 | cp >> 12); o[1] = (char)(0x80 | (cp >> 6 & 0x3f)); o[2] = (char)(0x80 | (cp & 0x3f));
    return 3;
}

/* DEC's line drawing set, 0x60 .. 0x7e */
static const uint16_t DEC[31] = {
    0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1, 0x2424, 0x240b, 0x2518, 0x2510,
    0x250c, 0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534, 0x252c,
    0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7 };

static void line_feed(vt_t *v)
{
    if (v->y == v->bot) scroll_up(v, v->top, v->bot, 1, 1);
    else if (v->y < v->h - 1) v->y++;
}

static void put(vt_t *v, unsigned cp)
{
    if ((cp >= 0x300 && cp < 0x370) || (cp >= 0x200b && cp <= 0x200f) || cp == 0xfe0f || cp == 0xfeff) return;
    if (cp > 0xffff || (cp >= 0xd800 && cp < 0xe000)) cp = 0xfffd;
    if ((v->gl ? v->g1 : v->g0) && cp >= 0x60 && cp <= 0x7e) cp = DEC[cp - 0x60];
    if (v->wrap) {
        v->wrap = 0;
        if (v->autowrap) { v->x = 0; line_feed(v); }
    }
    vtcell_t *c = at(v, v->x, v->y);
    if (v->insert && v->x < v->w - 1) memmove(c + 1, c, (size_t)(v->w - 1 - v->x) * sizeof *c);
    *c = v->pen;
    c->ch = v->last = (uint16_t)cp;
    mark(v, v->y);
    if (v->x == v->w - 1) v->wrap = 1; else v->x++;
}

static void control(vt_t *v, int c)
{
    switch (c) {
    case 7: v->bell = 1; break;
    case 8: if (v->x) v->x--; v->wrap = 0; break;
    case 9: v->wrap = 0;
        while (v->x < v->w - 1) { v->x++; if (v->tab[v->x]) break; }
        break;
    case 10: case 11: case 12:
        v->wrap = 0; line_feed(v);
        if (v->newline) v->x = 0;
        break;
    case 13: v->x = 0; v->wrap = 0; break;
    case 14: v->gl = 1; break;
    case 15: v->gl = 0; break;
    }
}

/* -------------------------------------------------------------- sequences */
static void answer(vt_t *v, const char *s)
{
    size_t n = strlen(s);
    if (v->nrep + n > sizeof v->rep) return;          /* nobody reads them: drop */
    memcpy(v->rep + v->nrep, s, n);
    v->nrep += (int)n;
}

static void save(vt_t *v)
{
    vtsave_t *s = &v->save[v->alt];
    s->x = v->x; s->y = v->y; s->origin = v->origin; s->pen = v->pen;
    s->g0 = v->g0; s->g1 = v->g1; s->gl = v->gl;
}
static void restore(vt_t *v)
{
    const vtsave_t *s = &v->save[v->alt];
    v->x = s->x; v->y = s->y; v->origin = s->origin; v->pen = s->pen;
    v->g0 = s->g0; v->g1 = s->g1; v->gl = s->gl;
    v->wrap = 0;
}

static void go(vt_t *v, int x, int y)               /* absolute; in origin mode inside the region */
{
    int lo = v->origin ? v->top : 0, hi = v->origin ? v->bot : v->h - 1;
    v->x = clip(x, 0, v->w - 1); v->y = clip(y, lo, hi); v->wrap = 0;
}

static void screen(vt_t *v, int alt, int clear)
{
    if (v->alt != alt) { v->alt = alt; vt_dirty_all(v); }
    if (clear) for (int y = 0; y < v->h; y++) erase(v, y, 0, v->w);
}

static void mode(vt_t *v, int on)
{
    for (int i = 0; i < v->np; i++) {
        int p = v->p[i];
        if (v->priv != '?') {
            if (p == 4) v->insert = on;
            else if (p == 20) v->newline = on;
            continue;
        }
        switch (p) {
        case 1: v->appkeys = on; break;
        case 6: v->origin = on; home(v); break;
        case 7: v->autowrap = on; v->wrap = 0; break;
        case 25: v->show = on; break;
        case 47: case 1047: screen(v, on, 0); break;
        case 1048: if (on) save(v); else restore(v); break;
        case 1049:
            if (on) { if (!v->alt) save(v); screen(v, 1, 1); }
            else if (v->alt) { screen(v, 0, 0); restore(v); }
            break;
        }
    }
}

static const uint8_t LEVEL[6] = { 0, 95, 135, 175, 215, 255 };
uint32_t vt_rgb(int i)
{
    if (i >= 232) { uint32_t g = (uint32_t)(8 + (i - 232) * 10); return g << 16 | g << 8 | g; }
    if (i < 16) return 0;
    i -= 16;
    return (uint32_t)LEVEL[i / 36] << 16 | (uint32_t)LEVEL[i / 6 % 6] << 8 | LEVEL[i % 6];
}
static int near_level(int c) { return c < 48 ? 0 : c < 115 ? 1 : (c - 35) / 40; }
static int near_colour(int r, int g, int b)
{
    r = clip(r, 0, 255); g = clip(g, 0, 255); b = clip(b, 0, 255);
    int cr = near_level(r), cg = near_level(g), cb = near_level(b);
    int dr = LEVEL[cr] - r, dg = LEVEL[cg] - g, db = LEVEL[cb] - b;
    int k = clip(((r + g + b) / 3 - 3) / 10, 0, 23), gv = 8 + k * 10;
    int er = gv - r, eg = gv - g, eb = gv - b;
    return er * er + eg * eg + eb * eb < dr * dr + dg * dg + db * db ? 232 + k : 16 + 36 * cr + 6 * cg + cb;
}

static void sgr(vt_t *v)
{
    vtcell_t *n = &v->pen;
    for (int i = 0; i < v->np; i++) {
        int p = v->p[i];
        if (p == 38 || p == 48) {
            int c = -1;
            if (i + 2 < v->np && v->p[i + 1] == 5) { c = clip(v->p[i + 2], 0, 255); i += 2; }
            else if (i + 4 < v->np && v->p[i + 1] == 2) { c = near_colour(v->p[i + 2], v->p[i + 3], v->p[i + 4]); i += 4; }
            else return;                              /* not known: the rest has no meaning */
            if (p == 38) { n->fg = (uint8_t)c; n->at |= VA_FG; } else { n->bg = (uint8_t)c; n->at |= VA_BG; }
            continue;
        }
        if (p >= 30 && p <= 37) { n->fg = (uint8_t)(p - 30); n->at |= VA_FG; }
        else if (p >= 40 && p <= 47) { n->bg = (uint8_t)(p - 40); n->at |= VA_BG; }
        else if (p >= 90 && p <= 97) { n->fg = (uint8_t)(p - 82); n->at |= VA_FG; }
        else if (p >= 100 && p <= 107) { n->bg = (uint8_t)(p - 92); n->at |= VA_BG; }
        else switch (p) {
        case 0: memset(n, 0, sizeof *n); break;
        case 1: n->at |= VA_BOLD; break;
        case 2: n->at |= VA_DIM; break;
        case 3: n->at |= VA_ITALIC; break;
        case 4: case 21: n->at |= VA_UL; break;
        case 7: n->at |= VA_REV; break;
        case 8: n->at |= VA_HIDE; break;
        case 9: n->at |= VA_STRIKE; break;
        case 22: n->at &= (uint16_t)~(VA_BOLD | VA_DIM); break;
        case 23: n->at &= (uint16_t)~VA_ITALIC; break;
        case 24: n->at &= (uint16_t)~VA_UL; break;
        case 27: n->at &= (uint16_t)~VA_REV; break;
        case 28: n->at &= (uint16_t)~VA_HIDE; break;
        case 29: n->at &= (uint16_t)~VA_STRIKE; break;
        case 39: n->at &= (uint16_t)~VA_FG; n->fg = 0; break;
        case 49: n->at &= (uint16_t)~VA_BG; n->bg = 0; break;
        }
    }
}

static void shift_cells(vt_t *v, int n, int insert)
{
    int room = v->w - v->x;
    n = clip(n, 1, room);
    vtcell_t *c = at(v, v->x, v->y);
    if (insert) { memmove(c + n, c, (size_t)(room - n) * sizeof *c); erase(v, v->y, v->x, v->x + n); }
    else { memmove(c, c + n, (size_t)(room - n) * sizeof *c); erase(v, v->y, v->w - n, v->w); }
    v->wrap = 0;
}

static void csi(vt_t *v, int f)
{
    int n0 = v->np ? v->p[0] : 0, n = n0 ? n0 : 1;       /* 0 or nothing: 1 */
    int m = v->np > 1 ? v->p[1] : 0;
    if (v->inter) { if (v->inter == '!' && f == 'p') soft_reset(v); return; }
    if (v->priv == '?') {
        if (f == 'h') mode(v, 1);
        else if (f == 'l') mode(v, 0);
        else if (f == 'J' || f == 'K') goto erase_cases;
        return;
    }
    if (v->priv) {
        if (v->priv == '>' && f == 'c') answer(v, "\033[>0;10;0c");
        return;
    }
    switch (f) {
    case 'A': case 'k': { int lo = v->y >= v->top ? v->top : 0; v->y = clip(v->y - n, lo, v->h - 1); v->wrap = 0; break; }
    case 'B': case 'e': { int hi = v->y <= v->bot ? v->bot : v->h - 1; v->y = clip(v->y + n, 0, hi); v->wrap = 0; break; }
    case 'C': case 'a': v->x = clip(v->x + n, 0, v->w - 1); v->wrap = 0; break;
    case 'D': v->x = clip(v->x - n, 0, v->w - 1); v->wrap = 0; break;
    case 'E': { int hi = v->y <= v->bot ? v->bot : v->h - 1; v->y = clip(v->y + n, 0, hi); v->x = 0; v->wrap = 0; break; }
    case 'F': { int lo = v->y >= v->top ? v->top : 0; v->y = clip(v->y - n, lo, v->h - 1); v->x = 0; v->wrap = 0; break; }
    case 'G': case '`': v->x = clip(n - 1, 0, v->w - 1); v->wrap = 0; break;
    case 'd': go(v, v->x, n - 1 + (v->origin ? v->top : 0)); break;
    case 'H': case 'f': go(v, (m ? m : 1) - 1, n - 1 + (v->origin ? v->top : 0)); break;
    case 'I': while (n-- > 0 && v->x < v->w - 1) control(v, 9); break;
    case 'Z': while (n-- > 0 && v->x) { v->x--; while (v->x && !v->tab[v->x]) v->x--; } v->wrap = 0; break;
    case 'J': case 'K':
    erase_cases:
        v->wrap = 0;
        if (f == 'K') {
            erase(v, v->y, n0 == 0 ? v->x : 0, n0 == 1 ? v->x + 1 : v->w);
            break;
        }
        if (n0 == 3) { v->hlen = 0; v->hnext = 0; break; }
        if (n0 == 0) erase(v, v->y, v->x, v->w);
        if (n0 == 1) erase(v, v->y, 0, v->x + 1);
        for (int y = n0 == 0 ? v->y + 1 : 0; y < (n0 == 1 ? v->y : v->h); y++) erase(v, y, 0, v->w);
        break;
    case 'L': if (v->y >= v->top && v->y <= v->bot) { scroll_down(v, v->y, v->bot, n); v->x = 0; v->wrap = 0; } break;
    case 'M': if (v->y >= v->top && v->y <= v->bot) { scroll_up(v, v->y, v->bot, n, 0); v->x = 0; v->wrap = 0; } break;
    case '@': shift_cells(v, n, 1); break;
    case 'P': shift_cells(v, n, 0); break;
    case 'X': erase(v, v->y, v->x, clip(v->x + n, 0, v->w)); v->wrap = 0; break;
    case 'S': scroll_up(v, v->top, v->bot, n, 1); break;
    case 'T': scroll_down(v, v->top, v->bot, n); break;
    case 'b': if (v->last) for (n = clip(n, 1, v->w * v->h); n > 0; n--) { int g = v->gl; v->gl = 0; int g0 = v->g0; v->g0 = 0; put(v, v->last); v->gl = g; v->g0 = g0; } break;
    case 'm': if (!v->np) { v->np = 1; v->p[0] = 0; } sgr(v); break;
    case 'r': {
        int t = n - 1, b = (m ? m : v->h) - 1;
        if (b > v->h - 1) b = v->h - 1;
        if (t < b) { v->top = t; v->bot = b; home(v); }
        break; }
    case 'h': mode(v, 1); break;
    case 'l': mode(v, 0); break;
    case 'g': if (n0 == 0) v->tab[v->x] = 0; else if (n0 == 3) memset(v->tab, 0, sizeof v->tab); break;
    case 's': save(v); break;
    case 'u': restore(v); break;
    case 'c': answer(v, "\033[?6c"); break;
    case 'n': {
        char b[32];
        if (n0 == 5) answer(v, "\033[0n");
        else if (n0 == 6) {
            snprintf(b, sizeof b, "\033[%d;%dR", v->y - (v->origin ? v->top : 0) + 1, v->x + 1);
            answer(v, b);
        }
        break; }
    case 't':
        if (n0 == 18) { char b[32]; snprintf(b, sizeof b, "\033[8;%d;%dt", v->h, v->w); answer(v, b); }
        break;
    }
}

static void esc(vt_t *v, int c)
{
    v->st = S_GROUND;
    switch (c) {
    case '[': v->st = S_CSI; v->np = 0; v->priv = v->inter = 0; memset(v->p, 0, sizeof v->p); break;
    case ']': v->st = S_OSC; v->osc_n = 0; break;
    case 'P': case 'X': case '^': case '_': v->st = S_STR; break;
    case '(': v->inter = 0; v->st = S_CHARSET; break;
    case ')': v->inter = 1; v->st = S_CHARSET; break;
    case '*': case '+': case '%': v->inter = 2; v->st = S_CHARSET; break;     /* the next byte is part of it */
    case '#': v->st = S_HASH; break;
    case '7': save(v); break;
    case '8': restore(v); break;
    case 'D': v->wrap = 0; line_feed(v); break;
    case 'E': v->wrap = 0; line_feed(v); v->x = 0; break;
    case 'M':
        v->wrap = 0;
        if (v->y == v->top) scroll_down(v, v->top, v->bot, 1);
        else if (v->y) v->y--;
        break;
    case 'H': v->tab[v->x] = 1; break;
    case 'Z': answer(v, "\033[?6c"); break;
    case 'c': reset(v); break;
    }
}

static void osc_end(vt_t *v)                         /* "0;TITLE", "2;TITLE"; the others are dropped */
{
    v->osc[v->osc_n] = 0;
    if ((v->osc[0] != '0' && v->osc[0] != '2') || v->osc[1] != ';') return;
    const char *s = v->osc + 2;
    size_t n = strlen(s);
    if (n >= sizeof v->title) {
        n = sizeof v->title - 1;
        while (n && (s[n] & 0xc0) == 0x80) n--;      /* not in the middle of a character */
    }
    memcpy(v->title, s, n);
    v->title[n] = 0;
    v->title_new = 1;
}

static void csi_byte(vt_t *v, int c)
{
    if (c >= '0' && c <= '9') {
        if (!v->np) v->np = 1;
        int *p = &v->p[v->np - 1];
        if (*p < 10000) *p = *p * 10 + c - '0';
    } else if (c == ';' || c == ':') {
        if (!v->np) v->np = 1;
        if (v->np < 16) v->np++;
        else v->st = S_GROUND;                       /* nothing real has so many */
    } else if (c >= '<' && c <= '?') v->priv = c;
    else if (c >= 0x20 && c <= 0x2f) v->inter = c;
    else if (c >= 0x40 && c <= 0x7e) { v->st = S_GROUND; csi(v, c); }
    else v->st = S_GROUND;
}

void vt_write(vt_t *v, const void *data, size_t len)
{
    const unsigned char *s = data;
    for (size_t i = 0; i < len; i++) {
        int c = s[i];
        if (v->u8n) {                                /* inside a UTF-8 character */
            if ((c & 0xc0) == 0x80) {
                v->u8 = v->u8 << 6 | (uint32_t)(c & 0x3f);
                if (--v->u8n == 0) put(v, v->u8 < 0xa0 ? 0xfffd : v->u8);
                continue;
            }
            v->u8n = 0;
            put(v, 0xfffd);
        }
        if (c == 0x1b) {
            if (v->st == S_OSC) v->st = S_OSC_ESC;
            else if (v->st == S_STR) v->st = S_STR_ESC;
            else v->st = S_ESC;
            continue;
        }
        if (c == 0x18 || c == 0x1a) { v->st = S_GROUND; continue; }
        switch (v->st) {
        case S_OSC:
            if (c == 7) { osc_end(v); v->st = S_GROUND; }
            else if (c >= 0x20 && v->osc_n < (int)sizeof v->osc - 1) v->osc[v->osc_n++] = (char)c;
            continue;
        case S_OSC_ESC:
            osc_end(v);
            if (c == '\\') { v->st = S_GROUND; continue; }
            esc(v, c);
            continue;
        case S_STR: continue;
        case S_STR_ESC:
            if (c == '\\') { v->st = S_GROUND; continue; }
            esc(v, c);
            continue;
        }
        if (c < 0x20) { control(v, c); continue; }
        switch (v->st) {
        case S_ESC: esc(v, c); continue;
        case S_CSI: csi_byte(v, c); continue;
        case S_CHARSET:
            if (v->inter == 0) v->g0 = c == '0'; else if (v->inter == 1) v->g1 = c == '0';
            v->st = S_GROUND;
            continue;
        case S_HASH:
            if (c == '8') for (int y = 0; y < v->h; y++) { vtcell_t e = { 'E', 0, 0, 0 }; fill(at(v, 0, y), e, v->w); mark(v, y); }
            v->st = S_GROUND;
            continue;
        }
        if (c == 0x7f) continue;
        if (c < 0x80) put(v, (unsigned)c);
        else if ((c & 0xe0) == 0xc0) { v->u8 = (uint32_t)(c & 0x1f); v->u8n = 1; }
        else if ((c & 0xf0) == 0xe0) { v->u8 = (uint32_t)(c & 0x0f); v->u8n = 2; }
        else if ((c & 0xf8) == 0xf0) { v->u8 = (uint32_t)(c & 0x07); v->u8n = 3; }
        else put(v, 0xfffd);
    }
}
