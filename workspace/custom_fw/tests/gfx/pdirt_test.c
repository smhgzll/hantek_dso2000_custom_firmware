/* pdirt_test.c - host test: painting only the changed places (pdirt.c) must
 * leave the same screen as painting the whole window, and pictures filled by
 * pfast.c must be libanolis's.
 *
 * A small libanolis of its own: a window with random widgets in three
 * levels. They fill, blend, draw pictures (whole ones, if any part is inside
 * the clip, as libanolis does) and a shadow that reaches over their edge.
 * Round after round some of them change colour and go into the dirty list;
 * then the part is painted and copied, and the screen is compared with a
 * whole paint. Texts leave out the letters that reach over the clip, as
 * libanolis's do, and are a little wider than their widget. In some rounds a rectangle is added while the window is being
 * painted, as another thread does.
 *
 *   make test-gfx */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PDIRT_KNOWN(paint, upd) ((paint) && (upd))
#include "pdirt.c"
#include "pfast.c"

#define OVER 12                          /* the shadow's reach; pdirt.c allows NEAR */
#define MAXW 60

typedef struct { int32_t v[64]; } blk_t; /* widget, data, private data, canvas: by offsets */
static blk_t W[MAXW], WD[MAXW], PRIV, CV;
static struct { int x, y, w, h, kind; uint32_t col; int visible; } A[MAXW];
static int g_n, g_drawn, g_late = -1;
static uint32_t px[WIN_W * WIN_H], lcd[WIN_W * WIN_H], ref[WIN_W * WIN_H];

static void setp(void *b, int off, void *p) { memcpy((char *)b + off, &p, sizeof p); }
static int idx(const void *w) { return (int)((const blk_t *)w - W); }

static int f_setclip(void *cv, const void *l)
{
    node_t c = *(const node_t *)l;       /* (libanolis cuts negative starts, not the size) */
    if (c.x < 0) c.x = 0;
    if (c.y < 0) c.y = 0;
    memcpy((char *)cv + 44, &c, 16);
    return 0;
}
static void f_rect(void *w, int *r) { int i = idx(w); r[0] = A[i].x; r[1] = A[i].y; r[2] = A[i].w; r[3] = A[i].h; }
static void *f_canvas(void *w) { (void)w; return &CV; }
static void *f_priv(void *w) { (void)w; return &PRIV; }
static int f_visible(void *w) { return A[idx(w)].visible; }

static void add_dirty(int i)
{
    node_t *n = malloc(sizeof *n), *l = at(&WD[0], 0xb0);
    *n = (node_t){ A[i].x, A[i].y, A[i].w, A[i].h, NULL };
    if (!l) setp(&WD[0], 0xb0, n);
    else { while (l->next) l = l->next; l->next = n; }
    WD[0].v[0xac / 4]++;
}

static void put_px(int x, int y, uint32_t c, int blend)
{
    uint32_t *p = &px[y * WIN_W + x];
    *p = blend ? ((*p >> 1 & 0x7f7f7f) + (c >> 1 & 0x7f7f7f)) : c;
    g_drawn++;
}

static void box(int x, int y, int w, int h, uint32_t c, int blend, int clipped)
{
    int k[4] = { 0, 0, WIN_W, WIN_H };
    if (clipped) memcpy(k, (char *)&CV + 44, 16);
    for (int j = y < k[1] ? k[1] : y; j < y + h && j < k[1] + k[3] && j < WIN_H; j++)
        for (int i = x < k[0] ? k[0] : x; i < x + w && i < k[0] + k[2] && i < WIN_W; i++) put_px(i, j, c, blend);
}

/* letters as libanolis cuts them: one that begins before the clip is left out,
 * one that ends behind its right or lower edge ends the text */
static void letters(void *arg)
{
    int i = *(int *)arg, k[4], x = A[i].x - 3, n = (A[i].w + 6) / 7, y = A[i].y - 2, h = 11;
    memcpy(k, (char *)&CV + 44, 16);
    for (int g = 0; g < n; g++, x += 7) {
        if (x + 6 >= k[0] + k[2] || y + h >= k[1] + k[3]) return;
        if (x < k[0]) continue;
        for (int j = 0; j < h; j++) for (int l = 0; l < 6; l++) if (y + j >= k[1] && (g + j + l) % 3) put_px(x + l, y + j, 0xf0e020, 1);
    }
}

static void f_paint(void *w)
{
    for (; w; w = at(w, 0x14)) {
        if (!anolis_widget_is_visible(w)) continue;
        int i = idx(w);
        if (A[i].kind & 1) box(A[i].x - OVER, A[i].y - OVER, A[i].w + 2 * OVER, A[i].h + 2 * OVER, 0x101010, 1, 1);
        if (A[i].kind & 2) {             /* a picture: whole, if pdirt_cut does not cut it */
            int s[4] = { 0, 0, A[i].w, A[i].h }, x = A[i].x, y = A[i].y;
            if (pdirt_cut(&CV, s, &x, &y)) box(x, y, s[2], s[3], A[i].col, A[i].kind & 4, 0);
        } else {
            box(A[i].x, A[i].y, A[i].w, A[i].h, A[i].col, A[i].kind & 4, 1);
        }
        if (A[i].kind & 8) {
            int b[4] = { A[i].x - 7, A[i].y - 6, A[i].w + 20, 24 };
            if (!pdirt_text(&CV, b, letters, &i)) letters(&i);
        }
        if (g_late == i) { g_late = -1; A[1].col ^= 0x3f5f7f; add_dirty(1); }
        if (at(w, 0x1c)) f_paint(at(w, 0x1c));
    }
}

static int f_update(void *win, void *r)
{
    (void)win;
    const int *a = r;
    for (int y = a[1] < 0 ? 0 : a[1]; y < a[1] + a[3] && y < WIN_H; y++)
        for (int x = a[0] < 0 ? 0 : a[0]; x < a[0] + a[2] && x < WIN_W; x++) lcd[y * WIN_W + x] = px[y * WIN_W + x];
    return 0;
}

static uint32_t *f_create(int w, int h, uint32_t c)
{
    uint32_t *p = malloc((size_t)(w * h + 3) * 4);
    p[0] = 1; p[1] = (uint32_t)w; p[2] = (uint32_t)h;
    for (int i = 0; i < w * h; i++) p[3 + i] = c;
    return p;
}
static void f_fill(uint32_t *p, uint32_t c) { for (uint32_t i = 0; i < p[1] * p[2]; i++) p[3 + i] = c; }

int phook_in_phoenix(void) { return 1; }
void phook_report(const char *n, const char *s, const char *d) { (void)n; (void)s; (void)d; }
void *phook_real_fn(const char *lib, const char *name)
{
    (void)lib;
    static const struct { const char *n; void *f; } F[] = {
        { "anolis_window_update", (void *)f_update }, { "anolis_canvas_set_clip_region", (void *)f_setclip },
        { "anolis_widget_rect", (void *)f_rect }, { "anolis_widget_canvas", (void *)f_canvas },
        { "anolis_widget_priv_data", (void *)f_priv }, { "anolis_widget_is_visible", (void *)f_visible },
        { "anolis_picture_create", (void *)f_create }, { "anolis_picture_fill", (void *)f_fill } };
    for (unsigned i = 0; i < sizeof F / sizeof F[0]; i++) if (!strcmp(F[i].n, name)) return F[i].f;
    return NULL;
}

static int rnd(int n) { return (int)((unsigned)rand() % (unsigned)n); }

static void tree(void)
{
    memset(W, 0, sizeof W); memset(WD, 0, sizeof WD); memset(&CV, 0, sizeof CV); memset(&PRIV, 0, sizeof PRIV);
    CV.v[0] = WIN_W; CV.v[1] = WIN_H;
    setp(&CV, 8, px);
    g_n = 8 + rnd(MAXW - 8);
    void *last[MAXW] = { 0 };
    for (int i = 0; i < g_n; i++) {
        setp(&W[i], 0x3c, &WD[i]);
        A[i].visible = !i || rnd(8) > 0;
        A[i].col = (uint32_t)rnd(0x1000000);
        if (!i) { A[0].x = A[0].y = 0; A[0].w = WIN_W; A[0].h = WIN_H; A[0].kind = rnd(2) * 2; continue; }
        int up = i < 4 ? 0 : rnd(i);
        while (up && (up > 12 || at(&W[up], 0x1c) == NULL) && up > 3) up--;
        A[i].kind = rnd(16);
        A[i].w = 8 + rnd(i < 4 ? 400 : 120);
        A[i].h = 8 + rnd(i < 4 ? 120 : 40);
        A[i].x = rnd(WIN_W - 8) - 4;
        A[i].y = rnd(WIN_H - 8) - 4;
        if (last[up]) setp(last[up], 0x14, &W[i]); else setp(&W[up], 0x1c, &W[i]);
        last[up] = &W[i];
    }
}

static void free_list(void)
{
    for (node_t *l = at(&WD[0], 0xb0), *n; l; l = n) { n = l->next; free(l); }
    setp(&WD[0], 0xb0, NULL);
    WD[0].v[0xac / 4] = 0;
}

int main(void)
{
    srand(7);
    node_t whole = { 0, 0, WIN_W, WIN_H, NULL };
    long parts = 0, wholes = 0, late = 0, part_px = 0, whole_px = 0;
    for (int t = 0; t < 60; t++) {
        tree();
        f_setclip(&CV, &whole);
        f_paint(&W[0]);
        memcpy(lcd, px, sizeof px);
        for (int round = 0; round < 25; round++) {
            int k = 1 + rnd(5);
            for (int i = 0; i < k; i++) {
                int w = 1 + rnd(g_n - 1);
                A[w].col = (uint32_t)rnd(0x1000000);
                add_dirty(w);
            }
            if (A[1].visible && !rnd(5)) { g_late = 0; late++; }
            /* as flush_dirty does it */
            f_setclip(&CV, &whole);
            g_drawn = 0;
            int part = pdirt_paint(&W[0], 1, f_paint);
            if (!part) f_paint(&W[0]);
            int up = pdirt_update(&W[0], f_update, f_paint);
            if (!up) f_update(&W[0], &whole);
            if (!part != !up) { printf("FAIL painted %d copied %d\n", part, up); return 1; }
            if (part) { parts++; part_px += g_drawn; } else wholes++;
            g_late = -1;
            free_list();
            if (memcmp((char *)&CV + 44, &whole, 16)) { printf("FAIL the clip was left behind\n"); return 1; }
            memcpy(ref, px, sizeof px);                 /* the picture stays as it is */
            g_drawn = 0;
            f_paint(&W[0]);
            if (part) whole_px += g_drawn;
            for (int i = 0; i < WIN_W * WIN_H; i++)
                if (lcd[i] != px[i]) { printf("FAIL tree %d round %d at %d,%d (part %d)\n", t, round, i % WIN_W, i / WIN_W, part); return 1; }
            memcpy(px, ref, sizeof px);
        }
    }
    printf("repaint: %ld paints in parts (%ld %% of the pixels), %ld whole, %ld with a late rectangle: the same screen\n",
           parts, whole_px ? part_px * 100 / whole_px : 0, wholes, late);
    if (parts < 300) { printf("FAIL too few in parts\n"); return 1; }
    for (int w = 1; w < 40; w += 3)
        for (int h = 1; h < 9; h++) {
            uint32_t c = (uint32_t)rand(), *a = f_create(w, h, c), *b = anolis_picture_create(w, h, c);
            if (memcmp(a, b, (size_t)(w * h + 3) * 4)) { printf("FAIL create %dx%d\n", w, h); return 1; }
            f_fill(a, ~c);
            anolis_picture_fill(b, ~c);
            if (memcmp(a, b, (size_t)(w * h + 3) * 4)) { printf("FAIL fill %dx%d\n", w, h); return 1; }
            free(a);
            free(b);
        }
    printf("pictures made and filled: the same as libanolis's\n");
    return 0;
}
