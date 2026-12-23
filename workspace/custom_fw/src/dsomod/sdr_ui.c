/* sdr_ui.c - the receiver's screen (sdr_job.c, docs/SDR.md): the whole
 * 800 x 480 LCD in the theme's colours. At the top the frequency and the
 * station, under it the spectrum with the tuned channel in the middle and its
 * waterfall, at the bottom the channel itself and the sound. Only drawing;
 * tests/sdr/ui_render.c makes pictures of it on a PC. */
#define MUI_SHORT
#include "sdr_app.h"
#include "brand.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const SUI_MODE[SDR_MODES] = { "WFM", "NFM", "AM", "USB", "LSB", "CW" };

#define HY 46                            /* the card with the frequency */
#define HH 100
#define GY 152                           /* the spectrum, its waterfall under it */
#define GH 124
#define WY (GY + GH + 16)
#define LY (WY + SV_WFH + 8)             /* the channel and the sound */
#define LH 104
#define SX (CX + SV_CH + 12)             /* the sound's card */

void sui_hz(double f, char *b, size_t n)
{
    if (f >= 999999.5) snprintf(b, n, "%.4g MHz", f / 1e6);
    else if (f >= 999.95) snprintf(b, n, "%.4g kHz", f / 1e3);
    else snprintf(b, n, "%.4g Hz", f);
}

void sui_freq(double f, char *b, size_t n, const char **unit)
{
    *unit = f < 1e6 ? "kHz" : "MHz";
    double v = f < 1e6 ? f / 1e3 : f / 1e6;
    int d = f < 1e6 ? 1 : 3, most = f < 1e6 ? 3 : 6;         /* as many places as it needs */
    while (d < most && fabs(v * pow(10, d) - rint(v * pow(10, d))) > 0.05) d++;
    snprintf(b, n, "%.*f", d, v);
}

double sui_plot_f(const sdr_view_t *v, const sdr_set_t *s, int x) { return v->f + ((x - CX + 0.5) / SV_TR - 0.5) * s->span; }

/* ---------------------------------------------------------------- top */
static void topbar(const sdr_set_t *s, const sdr_view_t *v)
{
    fb_vgrad(&g_fb, 0, 0, MX, 40, ui_mix(K(TC_PANEL_HI), K(TC_PANEL), 60), K(TC_PANEL));
    fb_fill(&g_fb, 0, 39, MX, 1, K(TC_ACCENT));
    brand_mark_small(&g_fb, 12, (40 - BRAND_MARK_SMALL_PX) / 2);
    int x = 20 + BRAND_MARK_SMALL_PX;
    x += text(DFACE_UI25, x, 28, v->rtl ? "RTL-SDR" : "SDR", K(TC_TEXT)) + 12;
    text(DFACE_UI18, x, 27, SB_BAND[s->band].name, dim());
    x = MX - 12;
    static const char *const PH[] = { "INPUT", "SPECTRUM", "SCAN", "LISTENING", "LISTENING" };
    x -= pill(x, 9, v->phase == SP_READ && v->quiet ? "QUIET" : PH[v->phase], K(v->phase >= SP_READ ? TC_RUN : TC_TEXT_DIM), 1) + 6;
    if (v->web) x -= pill(x, 9, "WEB", K(TC_ACCENT), 1) + 6;
    if (v->gen > 0) x -= pill(x, 9, "GEN OUT", K(TC_ACCENT), 1) + 6;
    if (v->rec) { char b[24]; snprintf(b, sizeof b, "REC %.1f s", v->rec_s); x -= pill(x, 9, b, K(TC_STOP), 1) + 6; }
    if (!v->rtl) pill(x, 9, s->ch ? "CH2" : "CH1", K(s->ch ? TC_CH2 : TC_CH1), 1);
    else if (v->rtl < 0) pill(x, 9, "NO STICK", K(TC_STOP), 1);
    else { char b[24]; snprintf(b, sizeof b, "GAIN %.0f dB", v->gain / 10.0); pill(x, 9, b, K(TC_CH1), 1); }
}

static void bar(int x, int y, int w, int h, double q, uint32_t c)
{
    if (!(q > 0)) q = 0;
    if (q > 1) q = 1;
    fb_rrect(&g_fb, x, y, w, h, h / 2, K(TC_GRID), K(TC_GRID), 200);
    int n = (int)(w * q + 0.5);
    if (n >= h) fb_rrect(&g_fb, x, y, n, h, h / 2, c, c, 256);
}

static void head(const sdr_set_t *s, const sdr_view_t *v)
{
    char b[96], t[24];
    const char *u;
    background(HY - 6, HH + 12);
    card(CX, HY, CW, HH);
    sui_freq(v->f, b, sizeof b, &u);
    int x = CX + 14;
    int big = mwidth(MID, b) < 230 ? MID : SML;
    x += mtext(big, x, HY + 42, b, K(TC_TEXT)) + 8;
    text(DFACE_UI25, x, HY + 42, u, ink(TC_ACCENT));
    /* the mode, the bandwidth, the step */
    x = CX + 14;
    x += pill(x, HY + 54, SUI_MODE[s->mode], K(TC_ACCENT), 0) + 10;
    sui_hz(s->bw, t, sizeof t);
    x += text(DFACE_UI15, x, HY + 70, t, K(TC_TEXT)) + 14;
    sui_hz(s->step, t, sizeof t);
    snprintf(b, sizeof b, "step %s", t);
    text(DFACE_UI15, x, HY + 70, b, dim());
    /* how strong */
    x = CX + 316;
    int w = CW - 316 - 14;
    if (isfinite(v->dbm)) {
        snprintf(b, sizeof b, v->rtl ? "%.0f dB" : "%.0f dBm", v->dbm);
        text(DFACE_UI18, x, HY + 24, b, K(TC_TEXT));
        snprintf(b, sizeof b, "%.0f dB over the noise", v->snr < 0 ? 0 : v->snr);
        text_r(DFACE_UI14, x + w, HY + 23, v->lock ? b : "noise", v->lock ? ink(TC_RUN) : dim());
    } else text(DFACE_UI18, x, HY + 24, "\xe2\x80\x94", dim());
    bar(x, HY + 32, w, 8, isfinite(v->dbm) ? (v->snr + 3) / 43 : 0, K(v->lock ? TC_RUN : TC_TEXT_DIM));
    /* the station's texts, else what is known of the signal */
    const rds_t *r = &v->rds;
    if (s->mode == SDR_FM && r->name[0]) {
        char p[68];
        rds_plain(r->name, p, sizeof p);
        int n = text(DFACE_UI25, x, HY + 66, p, K(TC_TEXT));
        if (r->pty > 0) text(DFACE_UI14, x + n + 12, HY + 65, rds_pty(r->pty), dim());
    } else if (v->have && (s->mode == SDR_FM || s->mode == SDR_NFM)) {
        snprintf(b, sizeof b, "deviation %.*f kHz%s", v->r.dev < 9950 ? 1 : 0, v->r.dev / 1e3, v->r.pilot > 0 ? ", stereo pilot" : "");
        text(DFACE_UI15, x, HY + 62, b, dim());
    } else if (v->have && s->mode == SDR_AM && isfinite(v->r.depth)) {
        snprintf(b, sizeof b, "modulation %.0f %%", 100 * v->r.depth);
        text(DFACE_UI15, x, HY + 62, b, dim());
    }
    if (s->mode == SDR_FM && r->text[0]) {
        char p[68];
        rds_plain(r->text, p, sizeof p);
        text_wrap(DFACE_UI14, CX + 14, HY + 92, CW - (r->clock[0] ? 76 : 28), 18, 1, p, K(TC_TEXT));
    } else if (s->mode == SDR_FM && r->total && !r->name[0]) text(DFACE_UI14, CX + 14, HY + 92, "RDS: collecting the station's name\xe2\x80\xa6", dim());
    if (s->mode == SDR_FM && r->clock[0]) text_r(DFACE_UI12, CX + CW - 14, HY + 92, r->clock + 11, dim());
}

/* -------------------------------------------------------------- graphs */
static int ypos(float v, float top, float bot, int y, int h)
{
    float q = (top - v) / (top - bot);
    int p = y + (int)(q * (float)h + 0.5f);
    return p < y ? y : p > y + h - 1 ? y + h - 1 : p;
}

static uint32_t wf_color(int k)          /* 0..255: the ground, the channel's colour, white */
{
    static uint32_t lut[256], key;
    uint32_t bg = K(TC_BG), hot = K(TC_CH1), mid = ui_mix(K(TC_ACCENT), bg, 90);
    if (!lut[255] || key != (bg ^ hot * 3 ^ mid * 7)) {
        key = bg ^ hot * 3 ^ mid * 7;
        for (int i = 0; i < 256; i++)
            lut[i] = i < 40 ? bg : i < 130 ? ui_mix(bg, mid, (unsigned)(i - 40) * 256 / 90) : i < 220 ? ui_mix(mid, hot, (unsigned)(i - 130) * 256 / 90)
                   : ui_mix(hot, T->light ? 0 : 0xffffff, (unsigned)(i - 220) * 4);
    }
    return lut[k];
}

static void trace(const float *v, int n, int x, int y, int h, float top, float bot, uint32_t c)
{
    int was = -1;
    uint32_t fill = ui_mix(K(TC_BG), c, 46);
    for (int i = 0; i < n; i++) {
        if (!isfinite(v[i])) { was = -1; continue; }
        int p = ypos(v[i], top, bot, y, h), a = p, b = p;
        if (was >= 0) { if (was < a) a = was; if (was > b) b = was; }
        uint32_t *px = g_fb.back + (size_t)a * g_fb.w + x + i;
        for (int j = a; j < y + h; j++, px += g_fb.w) *px = j <= b + 1 ? c : *px == K(TC_GRID) ? *px : fill;
        was = p;
    }
}

static void spectrum(const sdr_set_t *s, const sdr_view_t *v)
{
    char b[40];
    background(GY + GH, WY - GY - GH);
    uint32_t bg = K(TC_BG);
    fb_fill(&g_fb, CX, GY, SV_TR, GH, bg);
    for (int i = 1; i < 10; i++) fb_fill(&g_fb, CX + i * SV_TR / 10, GY, 1, GH, K(TC_GRID));
    float st = v->top - v->bot > 60 ? 20 : 10;
    for (float q = ceilf(v->bot / st) * st; q < v->top; q += st) {
        int y = ypos(q, v->top, v->bot, GY, GH);
        fb_fill(&g_fb, CX, y, SV_TR, 1, K(TC_GRID));
    }
    /* the channel, in the middle */
    double lo = s->mode == SDR_USB ? 0 : -s->bw / (s->mode == SDR_LSB ? 1 : 2), hi = s->mode == SDR_LSB ? 0 : s->bw / (s->mode == SDR_USB ? 1 : 2);
    int xa = CX + (int)((lo / s->span + 0.5) * SV_TR), xb = CX + (int)((hi / s->span + 0.5) * SV_TR) + 1;
    if (xa < CX) xa = CX;
    if (xb > CX + SV_TR) xb = CX + SV_TR;
    uint32_t band = ui_mix(bg, K(TC_ACCENT), 60);
    fb_fill(&g_fb, xa, GY, xb - xa, GH, band);
    /* the spectrum that is there, at its place */
    if (v->t1 > v->t0) {
        if (fabs((v->t1 - v->t0) / s->span - 1) < 0.001 && fabs(v->t0 - (v->f - s->span / 2)) < s->span / SV_TR) trace(v->tr, SV_TR, CX, GY, GH, v->top, v->bot, K(s->ch ? TC_CH2 : TC_CH1));
        else {
            static float q[SV_TR];
            for (int i = 0; i < SV_TR; i++) {
                double f = v->f + ((i + 0.5) / SV_TR - 0.5) * s->span, k = (f - v->t0) / (v->t1 - v->t0) * SV_TR - 0.5;
                int n = (int)floor(k + 0.5);
                q[i] = n < 0 || n >= SV_TR ? NAN : v->tr[n];
            }
            trace(q, SV_TR, CX, GY, GH, v->top, v->bot, ui_mix(K(s->ch ? TC_CH2 : TC_CH1), bg, 80));
        }
    }
    fb_fill(&g_fb, CX + SV_TR / 2, GY, 1, GH, K(TC_ACCENT));
    /* the stations that were found; marks that do not run into one another */
    int mark = 5;
    for (int i = 1; i < v->nst; i++) { double d = fabs(v->st[i].f - v->st[i - 1].f) / s->span * SV_TR; if (d >= 1 && d < 2 * mark + 2) mark = d < 6 ? 2 : (int)(d / 2) - 1; }
    for (int i = 0; i < v->nst; i++) {
        double q = (v->st[i].f - v->f) / s->span + 0.5;
        if (q < 0.005 || q > 0.995) continue;
        int x = CX + (int)(q * SV_TR), on = fabs(v->st[i].f - v->f) < s->step / 2;
        for (int j = 0, h = on ? 5 : mark; j <= h; j++) fb_fill(&g_fb, x - h + j, GY + j, 2 * h + 1 - 2 * j, 1, K(on ? TC_ACCENT : TC_TEXT_DIM));
    }
    for (float q = ceilf(v->bot / st) * st; q < v->top; q += st) {
        int y = ypos(q, v->top, v->bot, GY, GH);
        if (y < GY + 12 || y > GY + GH - 4) continue;
        snprintf(b, sizeof b, "%.0f", q);
        text(DFACE_UI12, CX + 4, y - 2, b, ui_readable(K(TC_TEXT_DIM), bg));
    }
    if (v->rbw > 0) { char t[24]; sui_hz(v->rbw, t, sizeof t); snprintf(b, sizeof b, "RBW %s", t); text_r(DFACE_UI12, CX + SV_TR - 5, GY + 13, b, ui_readable(K(TC_TEXT_DIM), bg)); }
    /* frequencies under it */
    for (int i = 0; i <= 4; i++) {
        double f = v->f + (i / 4.0 - 0.5) * s->span;
        const char *u;
        if (f < 0) continue;
        sui_freq(rint(f / 100) * 100, b, sizeof b, &u);
        if (s->span >= 2e6 && f >= 1e6) snprintf(b, sizeof b, "%.1f", f / 1e6);
        int x = CX + i * SV_TR / 4, y = GY + GH + 13;
        uint32_t c = i == 2 ? K(TC_TEXT) : dim();
        if (!i) text(DFACE_UI12, x, y, b, c); else if (i == 4) text_r(DFACE_UI12, x, y, b, c); else text_c(DFACE_UI12, x, y, b, c);
    }
    for (int r = 0; r < SV_WFH; r++) {
        uint32_t *px = g_fb.back + (size_t)(WY + r) * g_fb.w + CX;
        for (int i = 0; i < SV_TR; i++) px[i] = wf_color(v->wf[r][i]);
    }
}

static void sound_card(const sdr_view_t *v)
{
    char b[48];
    card(SX, LY, SV_SND + 4, LH);
    text(DFACE_UI12, SX + 10, LY + 13, "Sound", dim());
    int y = LY + 18, h = LH - 22, mid = y + h / 2, amp = h / 2 - 2;
    if (v->calm) {                               /* the processor works for the sound itself: what is worth knowing in words, once */
        int x = SX + 10;
        text(DFACE_UI18, x, LY + 38, v->quiet ? "Squelch" : v->have ? "Gapless" : "Gapless, starting\xe2\x80\xa6", v->quiet ? dim() : ink(TC_RUN));
        if (v->share < 1) snprintf(b, sizeof b, "%.0f %% received, the web page fills in the rest", 100 * v->share);
        else snprintf(b, sizeof b, "all of the sound is received");
        text(DFACE_UI14, x, LY + 60, b, K(TC_TEXT));
        if (v->gaps) snprintf(b, sizeof b, v->gaps == 1 ? "1 gap so far" : "%u gaps so far", v->gaps);
        else snprintf(b, sizeof b, "no gaps so far");
        text(DFACE_UI14, x, LY + 80, b, dim());
        return;
    }
    fb_fill(&g_fb, SX + 2, y, SV_SND, h, K(TC_BG));
    fb_fill(&g_fb, SX + 2, mid, SV_SND, 1, K(TC_GRID));
    if (!v->have) return;
    uint32_t c = K(v->quiet ? TC_TEXT_DIM : TC_MATH);
    for (int i = 0; i < SV_SND; i++) {
        int a = mid - v->hi[i] * amp / 128, e = mid - v->lo[i] * amp / 128;
        fb_fill(&g_fb, SX + 2 + i, a, 1, e - a + 1, c);
    }
    if (v->quiet) snprintf(b, sizeof b, "squelch");
    else if (v->gap) snprintf(b, sizeof b, v->gaps == 1 ? "gapless, 1 gap" : v->gaps ? "gapless, %u gaps" : "gapless", v->gaps);
    else snprintf(b, sizeof b, "piece %u, %.2f s", v->piece, v->secs);
    text_r(DFACE_UI12, SX + SV_SND - 6, LY + 13, b, dim());
}

static void channel(const sdr_set_t *s, const sdr_view_t *v)
{
    char b[48];
    sound_card(v);
    card(CX, LY, SV_CH + 4, LH);
    uint32_t bg = K(TC_BG);
    int gh = LH - 22 - SV_CWH, x = CX + 2, y = LY + 18;
    text(DFACE_UI12, CX + 10, LY + 13, "Channel", dim());
    fb_fill(&g_fb, x, y, SV_CH, gh + SV_CWH, bg);
    if (!v->have) return;
    if (v->chw > 0) {
        int half = (int)(s->bw / v->chw * SV_CH / 2);
        if (half > SV_CH / 2) half = SV_CH / 2;
        fb_fill(&g_fb, x + SV_CH / 2 - half, y, 2 * half, gh, ui_mix(bg, K(TC_ACCENT), 60));
    }
    trace(v->ch, SV_CH, x, y, gh, v->ctop, v->cbot, K(s->ch ? TC_CH2 : TC_CH1));
    for (int r = 0; r < SV_CWH; r++) {
        uint32_t *px = g_fb.back + (size_t)(y + gh + r) * g_fb.w + x;
        for (int i = 0; i < SV_CH; i++) px[i] = wf_color(v->cwf[r][i]);
    }
    snprintf(b, sizeof b, "%.0f kHz wide", v->chw / 1e3);
    text_r(DFACE_UI12, CX + SV_CH - 6, LY + 13, b, dim());
}

/* the line at the bottom: how far the next piece is, and the message */
static void foot(const sdr_set_t *s, const sdr_view_t *v)
{
    int y = LY + LH + 4, h = 480 - y - 4;
    background(y - 2, 480 - y + 2);
    (void)s;
    uint32_t c = v->msg_kind == 1 ? K(TC_RUN) : v->msg_kind == 2 ? T->warn : v->msg_kind == 3 ? K(TC_STOP) : K(TC_TEXT);
    double q = v->phase == SP_READ && v->of > 0 ? (double)v->at / v->of : 0;
    bar(CX, y, CW, 5, q, K(TC_RUN));
    text_wrap(DFACE_UI14, CX + 2, y + h - 3, CW - 4, 16, 1, v->msg, v->msg_kind ? ui_readable(c, K(TC_PANEL)) : dim());
}

void sui_draw(const sdr_set_t *s, const sdr_view_t *v, int what)
{
    static int was_list;
    static uint32_t was_snd;
    uint32_t snd = !v->calm ? 0 : 1u + 2u * (v->have != 0) + 4u * (v->quiet != 0) + 8u * (uint32_t)lrintf(100 * v->share) + 1024u * v->gaps;      /* what the card says */
    if (!g_fb.back) return;
    mui_begin();
    if (v->m.sel >= 0 || was_list) what |= SD_ALL;
    was_list = v->m.sel >= 0;
    if (what & SD_ALL) {
        was_snd = snd;
        topbar(s, v);
        background(40, 440);
        head(s, v);
        spectrum(s, v);
        channel(s, v);
        foot(s, v);
        menu(&v->m);
        fb_flush(&g_fb);
        return;
    }
    if (what & SD_VIEW) {
        spectrum(s, v);
        fb_flush_part(&g_fb, CX, GY, SV_TR, WY + SV_WFH - GY);
        if (!(what & (SD_PIECE | SD_STATE))) return;
    }
    if (what & SD_PIECE) {                       /* the spectrum, the waterfall and the menu are as they were */
        head(s, v);
        fb_flush_part(&g_fb, CX, HY, CW, HH);
        if (v->slim) {
            if (!snd || snd != was_snd) {
                sound_card(v);
                fb_flush_part(&g_fb, SX, LY, SV_SND + 4, LH);
            }
        } else {
            background(LY - 4, LH + 8);
            channel(s, v);
            fb_flush_rows(&g_fb, LY - 4, LH + 6);
        }
        was_snd = snd;
        if (v->slim && !(what & SD_STATE)) return;
    }
    topbar(s, v);
    foot(s, v);
    fb_flush_rows(&g_fb, 0, 40);
    fb_flush_rows(&g_fb, LY + LH + 2, 480 - LY - LH - 2);
}

void sui_spots(mouse_t *m, const sdr_set_t *s, const sdr_view_t *v)
{
    (void)s;
    mouse_clear(m);
    mouse_spot(m, CX, HY, 300, 50, MS_CARD);
    mouse_spot(m, CX, HY + 50, 64, 34, MS_CARD + 1);
    mouse_spot(m, CX + 64, HY + 50, 76, 34, MS_CARD + 2);
    mouse_spot(m, CX + 140, HY + 50, 160, 34, MS_CARD + 3);
    mouse_spot(m, CX, GY, SV_TR, WY + SV_WFH - GY, MS_PLOT);
    mui_menu_spots(m, &v->m);
}
