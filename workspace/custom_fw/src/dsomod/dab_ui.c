/* dab_ui.c - the DAB screen: Band III with its blocks, the one that is chosen,
 * its stations. Only drawing (dab_app.h, mui.h). docs/DAB.md */
#define MUI_SHORT
#include "dab_app.h"
#include "rds.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define AY 38                               /* the band's card */
#define AH 150
#define PY (AY + 8)                         /* in it: the spectrum .. */
#define PH 92
#define BY (PY + PH + 4)                    /* .. the blocks .. */
#define BH 18
#define PX (CX + 21)
#define LY (AY + AH + 8)                    /* the cards below */
#define LH (480 - LY - 8)
#define LW 196                              /* the block's */
#define RX (CX + LW + 8)                    /* the stations' */
#define RW (CW - LW - 8)
#define RY (LY + 84)
#define RH 21

static double xof(double f) { return PX + (f - DV_F0) / (DV_F1 - DV_F0) * DV_SPEC; }

void dui_top(const dab_view_t *v)
{
    mui_begin();
    background(0, AY - 4);
    int x = text(DFACE_UI25, 12, 26, "DAB", K(TC_TEXT)) + 24;
    uint32_t c = v->kind == 1 ? K(TC_RUN) : v->kind == 2 ? T->warn : v->kind == 3 ? K(TC_STOP) : K(TC_TEXT);
    text_wrap(DFACE_UI15, x, 24, MX - x - 8, 18, 1, v->msg, ui_readable(c, K(TC_BG)));
    fb_flush_part(&g_fb, 0, 0, MX, AY - 4);
}

static uint32_t state_color(int s)
{
    switch (s) {
    case DB_DONE: return K(TC_RUN);
    case DB_LIST: return ui_mix(K(TC_RUN), K(TC_BG), 90);
    case DB_SIGNAL: return K(TC_ACCENT);
    case DB_WEAK: return ui_mix(K(TC_ACCENT), K(TC_BG), 170);
    default: return K(TC_GRID);
    }
}

static void band(const dab_view_t *v)
{
    uint32_t bg = K(TC_BG);
    card(CX, AY, CW, AH);
    fb_fill(&g_fb, PX, PY, DV_SPEC, PH, bg);
    for (int f = 180; f < 240; f += 10) fb_fill(&g_fb, (int)xof(f * 1e6), PY, 1, PH, K(TC_GRID));
    int s0 = (int)xof(dab_freq(v->sel) - 768e3), s1 = (int)xof(dab_freq(v->sel) + 768e3) + 1;
    fb_fill(&g_fb, s0, PY, s1 - s0, PH, ui_mix(bg, K(TC_ACCENT), 70));
    if (v->have && v->hi > v->lo) {
        uint32_t c = K(v->input ? TC_CH2 : TC_CH1), fill = ui_mix(bg, c, 46);
        int was = -1;
        for (int i = 0; i < DV_SPEC; i++) {
            if (!isfinite(v->spec[i])) { was = -1; continue; }
            int p = PY + (int)((v->hi - v->spec[i]) / (v->hi - v->lo) * PH);
            p = p < PY ? PY : p > PY + PH - 1 ? PY + PH - 1 : p;
            int a = was >= 0 && was < p ? was : p, e = was > p ? was : p;
            fb_fill(&g_fb, PX + i, a, 1, e - a + 2 > PY + PH - a ? PY + PH - a : e - a + 2, c);
            if (e + 2 < PY + PH) fb_fill(&g_fb, PX + i, e + 2, 1, PY + PH - e - 2, fill);
            was = p;
        }
    }
    /* the blocks */
    for (int i = 0; i < DAB_BLOCKS; i++) {
        int x0 = (int)xof(dab_freq(i) - 768e3) + 1, x1 = (int)xof(dab_freq(i) + 768e3);
        const dab_blk_t *k = &v->b[i];
        if (k->state == DB_NEW) fb_rrect_line(&g_fb, x0, BY, x1 - x0, BH - 4, 3, K(TC_TEXT_DIM), 110);
        else if (k->state == DB_NONE) fb_fill(&g_fb, x0 + 3, BY + BH / 2 - 3, x1 - x0 - 6, 2, K(TC_TEXT_DIM));
        else fb_rrect(&g_fb, x0, BY, x1 - x0, BH - 4, 3, state_color(k->state), state_color(k->state), 256);
        if (i == v->now) fb_fill(&g_fb, x0, BY + BH - 2, x1 - x0, 2, K(TC_TEXT));
        if (i == v->sel) fb_rrect_line(&g_fb, x0 - 1, BY - 1, x1 - x0 + 2, BH - 2, 3, K(TC_TEXT), 256);
        if (DAB_NAME[i][strlen(DAB_NAME[i]) - 1] == 'A' && i != v->sel) {
            int d = (int)xof(dab_freq(i)) - (int)xof(dab_freq(v->sel));
            if (d < -34 || d > 34) text_c(DFACE_UI12, (x0 + x1) / 2, BY + BH + 11, DAB_NAME[i], dim());
        }
    }
    text_c(DFACE_UI15, (s0 + s1) / 2, BY + BH + 13, DAB_NAME[v->sel], K(TC_TEXT));
}

static void row(int y, const char *what, const char *is, uint32_t c)
{
    text(DFACE_UI14, CX + 12, y, what, dim());
    text_r(DFACE_UI14, CX + LW - 12, y, is, c);
}

static void block(const dab_view_t *v)
{
    static const char *const WHAT[] = { "not looked at yet", "no DAB here", "too weak", "waiting for its list", "reading its list", "all read" };
    const dab_blk_t *k = &v->b[v->sel];
    char b[48];
    card(CX, LY, LW, LH);
    int x = CX + 12 + fb_atext_big(&g_fb, DFACE_UI18, 2, CX + 12, LY + 40, DAB_NAME[v->sel], K(TC_TEXT)) + 10;
    snprintf(b, sizeof b, "%.3f", dab_freq(v->sel) / 1e6);
    text(DFACE_UI18, x, LY + 22, b, K(TC_TEXT));
    text(DFACE_UI14, x, LY + 39, "MHz", dim());
    text(DFACE_UI15, CX + 12, LY + 62, WHAT[k->state], k->state >= DB_LIST ? ink(TC_RUN) : k->state == DB_SIGNAL ? ink(TC_ACCENT) : K(TC_TEXT));
    int y = LY + 86;
    if (k->cn > -90) snprintf(b, sizeof b, k->cn < -5 ? "under -5 dB" : "%.1f dB", k->cn); else snprintf(b, sizeof b, "\xe2\x80\x94");
    row(y, "Signal", b, k->cn >= 5 ? ink(TC_RUN) : K(TC_TEXT));
    if (k->lists) snprintf(b, sizeof b, "%+.1f kHz", k->offset / 1e3); else snprintf(b, sizeof b, "\xe2\x80\x94");
    row(y + 19, "Off by", b, K(TC_TEXT));
    snprintf(b, sizeof b, "%d of %d", k->lists, k->reads);
    row(y + 38, "Lists read", b, K(TC_TEXT));
    /* the turns of the carriers: four heaps when the signal is good */
    int q = LH - 138, px = CX + (LW - q) / 2, py = LY + LH - q - 10;
    if (q < 40) return;
    fb_fill(&g_fb, px, py, q, q, K(TC_BG));
    fb_fill(&g_fb, px + q / 2, py, 1, q, K(TC_GRID));
    fb_fill(&g_fb, px, py + q / 2, q, 1, K(TC_GRID));
    for (int i = 0; i < k->npt; i++) {
        int a = px + q / 2 + k->pt[2 * i] * q / 150, e = py + q / 2 - k->pt[2 * i + 1] * q / 150;
        if (a <= px || e <= py || a >= px + q || e >= py + q) continue;
        fb_fill(&g_fb, a - 1, e - 1, 2, 2, K(v->input ? TC_CH2 : TC_CH1));
    }
}

int dui_rows(const dab_ens_t *e) { return e ? e->nsrv : 0; }

static void stations(const dab_view_t *v)
{
    const dab_blk_t *k = &v->b[v->sel];
    const dab_ens_t *e = k->e;
    char b[96], t[24], prot[8];
    card(RX, LY, RW, LH);
    int xr = RX + RW - 12;
    if (!e) {
        static const char *const WHY[] = {
            "This block is looked at soon.",
            "There is no DAB signal in this block, or it is far too weak. The V0 knob goes to the next block, "
            "the Level knob to the next one with a signal.",
            "There is a signal, but too weak for its list: about 5 dB are needed. An antenna of 32 cm (a quarter of the wave) "
            "at the window, upright, and the probe's tip on it directly helps most.",
            "The list of stations comes every 96 ms and lasts 5: a record that has it is waited for.", "", "" };
        text_wrap(DFACE_UI15, RX + 14, LY + 34, RW - 28, 21, 6, WHY[k->state], dim());
        return;
    }
    rds_plain(e->name, b, sizeof b);
    text(DFACE_UI25, RX + 14, LY + 32, b[0] ? b : "\xe2\x80\xa6", K(TC_TEXT));
    dab_time(e, t, sizeof t);
    text_r(DFACE_UI14, xr, LY + 30, t, dim());
    int sounds, named = dab_named(e, &sounds), kb = 0;
    for (int i = 0; i < 64; i++) kb += e->sub[i].known ? e->sub[i].kbps : 0;
    if (named < e->nsrv) snprintf(b, sizeof b, "%d of %d names", named, e->nsrv);
    else snprintf(b, sizeof b, e->nsrv == 1 ? "1 station" : "%d stations", sounds);
    if (named == e->nsrv && e->nsrv > sounds) snprintf(b + strlen(b), sizeof b - strlen(b), ", %d data", e->nsrv - sounds);
    if (kb) snprintf(b + strlen(b), sizeof b - strlen(b), " \xc2\xb7 %d kbit/s \xc2\xb7 %d %% full", kb, (dab_cu(e) * 100 + 432) / 864);
    text(DFACE_UI14, RX + 14, LY + 53, b, K(TC_TEXT));
    if (e->eid) { snprintf(b, sizeof b, "%04X", (unsigned)e->eid); text_r(DFACE_UI14, xr, LY + 53, b, dim()); }
    int c1 = RX + 14, c2 = RX + 206, c3 = RX + 268, c4 = RX + 330;
    text(DFACE_UI12, c1, RY - 6, "Station", dim());
    text_r(DFACE_UI12, c2 + 42, RY - 6, "kbit/s", dim());
    text(DFACE_UI12, c3, RY - 6, "Codec", dim());
    text(DFACE_UI12, c4, RY - 6, "Kind", dim());
    fb_fill(&g_fb, RX + 10, RY - 1, RW - 20, 1, K(TC_GRID));
    int top = v->top;
    if (top > e->nsrv - DV_ROWS) top = e->nsrv - DV_ROWS;
    if (top < 0) top = 0;
    for (int i = 0; i < DV_ROWS && top + i < e->nsrv; i++) {
        const dab_srv_t *s = &e->srv[top + i];
        const char *codec = "data";
        const dab_sub_t *u = dab_sound(e, s, &codec, prot);
        int y = RY + (i + 1) * RH - 5, on = v->play && v->now == v->sel && s->sid == v->psid;
        if (top + i == v->cur) fb_rrect(&g_fb, RX + 8, y - RH + 6, RW - 20, RH - 1, 4, ui_mix(K(TC_PANEL), K(TC_ACCENT), 70), ui_mix(K(TC_PANEL), K(TC_ACCENT), 70), 256);
        if (on) for (int j = 0; j < 9; j++) fb_fill(&g_fb, RX + RW - 26 + j, y - 10 + (j + 1) / 2, 1, 10 - (j + 1) / 2 * 2, ink(TC_RUN));
        if (s->named) rds_plain(s->name, b, sizeof b); else snprintf(b, sizeof b, "%0*X \xe2\x80\xa6", s->data ? 8 : 4, (unsigned)s->sid);
        text_wrap(DFACE_UI15, c1, y, c2 - c1 - 4, RH, 1, b, s->named ? K(TC_TEXT) : dim());
        if (u && u->kbps) { snprintf(b, sizeof b, "%d", u->kbps); text_r(DFACE_UI15, c2 + 42, y, b, K(TC_TEXT)); }
        text(DFACE_UI14, c3, y, s->data || !u ? "data" : codec, dim());
        if (s->pty > 0) text_wrap(DFACE_UI14, c4, y, xr - c4 - 4, RH, 1, rds_pty(s->pty), dim());
    }
    if (e->nsrv > DV_ROWS) {                                /* where in the list */
        int h = DV_ROWS * RH, a = h * DV_ROWS / e->nsrv;
        fb_rrect(&g_fb, RX + RW - 9, RY + 2, 4, h, 2, K(TC_GRID), K(TC_GRID), 256);
        fb_rrect(&g_fb, RX + RW - 9, RY + 2 + (h - a) * top / (e->nsrv - DV_ROWS), 4, a, 2, K(TC_ACCENT), K(TC_ACCENT), 256);
    }
}

void dui_draw(const dab_view_t *v)
{
    if (!g_fb.back) return;
    mui_begin();
    background(0, 480);
    band(v);
    block(v);
    stations(v);
    menu(&v->m);
    fb_flush(&g_fb);
    dui_top(v);
}

/* Black in every theme, and letters of one colour with hard edges, in which a single wire of the display's cable moves
 * (green's highest bit): measured, they cost the reception nothing. White or smooth ones cost it 0.6 dB (docs/DAB.md) */
#define NAME_INK  0x008000
void dui_name(const dab_view_t *v, int all)
{
    if (!g_fb.back) return;
    mui_begin();
    char b[64];
    int y = all ? 0 : 262, h = all ? 480 : 36;
    fb_fill(&g_fb, 0, y, 800, h, 0);
    if (all) {
        int w = fb_atext_big_w(DFACE_UI25, 2, v->pname);
        if (w <= 780) fb_atext_big(&g_fb, DFACE_UI25, 2, (800 - w) / 2, 236, v->pname, NAME_INK);
        else text_c(DFACE_UI25, 400, 236, v->pname, NAME_INK);
        snprintf(b, sizeof b, "Block %s \xc2\xb7 %d kbit/s \xc2\xb7 any key: the menu", DAB_NAME[v->now >= 0 ? v->now : v->sel], v->kbps);
        text_c(DFACE_UI15, 400, 326, b, NAME_INK);
    }
    if (v->play < 2 || v->pcn < -90) snprintf(b, sizeof b, "looking for it\xe2\x80\xa6");
    else if (v->quality < 0) snprintf(b, sizeof b, "%.1f dB", v->pcn);
    else snprintf(b, sizeof b, "%.1f dB \xc2\xb7 %d %% right", v->pcn, v->quality);
    text_c(DFACE_UI25, 400, 288, b, NAME_INK);
    uint32_t *p = g_fb.back + (size_t)y * (size_t)g_fb.w;
    for (int k = 0; k < h * g_fb.w; k++) if (p[k]) p[k] = (p[k] >> 8 & 255) >= 0x48 ? NAME_INK : 0;
    if (all) fb_flush(&g_fb); else fb_flush_part(&g_fb, 0, y, 800, h);
}

void dui_spots(mouse_t *m, const dab_view_t *v)
{
    mouse_clear(m);
    for (int i = 0; i < DAB_BLOCKS; i++) {
        int x0 = (int)xof(dab_freq(i) - 840e3), x1 = (int)xof(dab_freq(i) + 840e3);
        mouse_spot(m, x0, PY, x1 - x0, AH - 10, DS_BLOCK + i);
    }
    mouse_spot(m, RX, LY, RW, LH, DS_LIST);
    const dab_ens_t *e = v->b[v->sel].e;
    for (int i = 0; i < DV_ROWS && e && v->top + i < e->nsrv; i++) mouse_spot(m, RX, RY + i * RH, RW, RH, DS_ROW + i);
    mui_menu_spots(m, &v->m);
}
