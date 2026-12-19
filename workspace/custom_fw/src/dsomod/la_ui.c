/* dsomod la screen: the USB logic analyzer on the scope's LCD.
 *
 * Opened from phoenix's Decode menu (item "Logic Analyzer": dsomod native
 * open-la, the watcher runs "dsomod la screen"), or from a console. phoenix
 * stops while it is open and starts again when it closes, as for the dsomod
 * menu. phoenix's wave area has no hook for drawing other traces, so the
 * analyzer has a screen of its own (docs/LOGIC_ANALYZER.md).
 *
 * Left: the settings; right: D0..D7 of the last capture, with the decoded
 * bytes on their channel.
 *   V0 knob      select a setting        H-POS knob   change it
 *   V0 push      Capture / Save / Exit   MENU         exit (cancels a capture)
 *   T/DIV knob   zoom                    LEVEL knob   move the view
 *   RUN/STOP, SINGLE                     capture
 * Settings: /etc/dsomod/la.conf.
 */
#include "dsomod.h"
#include "ui.h"
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_ANN   20000

/* front panel codes (emu/suniv/README.md) */
#define PK_SINGLE   20
#define PK_RUN      21
#define PK_LEVEL_UP 43
#define PK_LEVEL_DN 44
#define PK_TBASE_UP 51          /* clockwise: finer time base = zoom in */
#define PK_TBASE_DN 52

static const uint32_t samp_opts[] = { 10000, 50000, 100000, 200000, 500000, 1000000,
                                      2000000, 5000000, 10000000, 20000000 };
#define NSAMP ((int)(sizeof samp_opts / sizeof samp_opts[0]))
static const uint32_t baud_opts[] = { 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200,
                                      230400, 460800, 921600, 1000000 };
#define NBAUD ((int)(sizeof baud_opts / sizeof baud_opts[0]))
static const char *const proto_name[] = { "off", "UART", "I2C", "SPI" };
/* the lanes' colours; a theme's lane_colors replace them (la_screen) */
static uint32_t ch_col[8] = { 0xf2c230, 0x39c5cf, 0xff6ec7, 0x3fb950,
                              0xf0883e, 0xa371f7, 0x58a6ff, 0xd8dee9 };

enum { I_RATE, I_SAMP, I_TRIG, I_PRE, I_DEC, I_P1, I_P2, I_P3, I_P4,
       I_RUN, I_SAVE, I_ZOOM, I_POS, I_EXIT };

typedef struct {
    ui_t u;
    int sel;
    int rate_i, samp_i, trig_i, pre, baud_i;   /* trig_i: 0 none, 1 + 2 * ch + fall */
    la_dec_cfg_t dec;
    uint8_t *buf;
    la_res_t res;
    uint32_t rate;
    la_ann_t *ann;
    int nann;
    double zoom, pos;                  /* window: n / zoom samples from sample pos */
    char status[160];
    uint32_t status_col;
    char dev[96];
    double last_scan;
} las_t;

static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void fmt_time(double s, char *out, size_t n)
{
    double a = s < 0 ? -s : s;
    if (a < 1e-6) snprintf(out, n, "%.0f ns", s * 1e9);
    else if (a < 1e-3) snprintf(out, n, "%.3g us", s * 1e6);
    else if (a < 1) snprintf(out, n, "%.3g ms", s * 1e3);
    else snprintf(out, n, "%.3g s", s);
}

/* a time on the axis: as many decimals as a tenth of the window (res) needs */
static void fmt_tpos(double s, double res, char *out, size_t n)
{
    double a = s < 0 ? -s : s, k;
    const char *u;
    if (a < res) a = res;
    if (a < 1e-6) { u = "ns"; k = 1e9; }
    else if (a < 1e-3) { u = "us"; k = 1e6; }
    else if (a < 1) { u = "ms"; k = 1e3; }
    else { u = "s"; k = 1; }
    int d = 0;
    for (double r = res * k; d < 6 && r < 1; r *= 10) d++;
    snprintf(out, n, "%.*f %s", d, s * k, u);
}

static void fmt_rate(uint32_t r, char *out, size_t n)
{
    if (r % 1000000 == 0) snprintf(out, n, "%u MHz", (unsigned)(r / 1000000));
    else snprintf(out, n, "%u kHz", (unsigned)(r / 1000));
}

static void fmt_count(uint32_t v, char *out, size_t n)
{
    if (v >= 1000000 && v % 1000000 == 0) snprintf(out, n, "%uM", (unsigned)(v / 1000000));
    else if (v >= 1000 && v % 1000 == 0) snprintf(out, n, "%uk", (unsigned)(v / 1000));
    else snprintf(out, n, "%u", (unsigned)v);
}

__attribute__((format(printf, 3, 4)))
static void set_status(las_t *L, uint32_t col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(L->status, sizeof L->status, fmt, ap);
    va_end(ap);
    L->status_col = col;
}

/* ------------------------------------------------------------- settings */

static int find_u32(const uint32_t *v, int n, long want, int def)
{
    for (int i = 0; i < n; i++) if ((long)v[i] == want) return i;
    return def;
}

static void load_conf(las_t *L)
{
    conf_t c = {0};
    conf_load(&c, LA_CONF);
    L->rate_i = find_u32(la_rates, la_nrates, conf_int(&c, "RATE", 1000000), 7);
    L->samp_i = find_u32(samp_opts, NSAMP, conf_int(&c, "SAMPLES", 100000), 2);
    L->trig_i = (int)conf_int(&c, "TRIGGER", 0);
    if (L->trig_i < 0 || L->trig_i > 16) L->trig_i = 0;
    L->pre = (int)conf_int(&c, "PRE", 10);
    if (L->pre < 0 || L->pre > 90) L->pre = 10;
    /* every protocol keeps its channels, also while another one is chosen */
    memset(&L->dec, 0, sizeof L->dec);
    L->dec.miso = -1;
    L->dec.uart_ch = (int)conf_int(&c, "UART_CH", 2) & 7;
    L->baud_i = find_u32(baud_opts, NBAUD, conf_int(&c, "BAUD", 115200), 7);
    L->dec.scl = (int)conf_int(&c, "SCL", 3) & 7;
    L->dec.sda = (int)conf_int(&c, "SDA", 4) & 7;
    L->dec.clk = (int)conf_int(&c, "CLK", 5) & 7;
    L->dec.mosi = (int)conf_int(&c, "MOSI", 6) & 7;
    L->dec.cs = (int)conf_int(&c, "CS", 7);
    if (L->dec.cs < -1 || L->dec.cs > 7) L->dec.cs = -1;
    L->dec.spi_mode = (int)conf_int(&c, "SPI_MODE", 0) & 3;
    L->dec.proto = (int)conf_int(&c, "PROTO", 0);
    if (L->dec.proto < 0 || L->dec.proto > 3) L->dec.proto = 0;
}

static void save_conf(las_t *L)
{
    conf_t c = {0};
    conf_load(&c, LA_CONF);         /* the lanes' and the Kingst's keys stay */
    conf_set_int(&c, "RATE", la_rates[L->rate_i]);
    conf_set_int(&c, "SAMPLES", samp_opts[L->samp_i]);
    conf_set_int(&c, "TRIGGER", L->trig_i);
    conf_set_int(&c, "PRE", L->pre);
    conf_set_int(&c, "PROTO", L->dec.proto);
    conf_set_int(&c, "UART_CH", L->dec.uart_ch);
    conf_set_int(&c, "BAUD", baud_opts[L->baud_i]);
    conf_set_int(&c, "SCL", L->dec.scl);
    conf_set_int(&c, "SDA", L->dec.sda);
    conf_set_int(&c, "CLK", L->dec.clk);
    conf_set_int(&c, "MOSI", L->dec.mosi);
    conf_set_int(&c, "CS", L->dec.cs);
    conf_set_int(&c, "SPI_MODE", L->dec.spi_mode);
    conf_save(&c, LA_CONF, "# dsomod la screen settings (Decode > Logic Analyzer)\n");
}

/* the items shown: the protocol's own ones only */
static int items(las_t *L, int *id)
{
    int n = 0;
    id[n++] = I_RATE; id[n++] = I_SAMP; id[n++] = I_TRIG; id[n++] = I_PRE; id[n++] = I_DEC;
    int extra = L->dec.proto == LA_DEC_UART ? 2 : L->dec.proto == LA_DEC_I2C ? 2 :
                L->dec.proto == LA_DEC_SPI ? 4 : 0;
    for (int i = 0; i < extra; i++) id[n++] = I_P1 + i;
    id[n++] = I_RUN; id[n++] = I_SAVE; id[n++] = I_ZOOM; id[n++] = I_POS; id[n++] = I_EXIT;
    return n;
}

static void item_text(las_t *L, int id, const char **label, char *v, size_t vn)
{
    static const char *const uart_l[] = { "UART RX", "Baud" };
    static const char *const i2c_l[] = { "SCL", "SDA" };
    static const char *const spi_l[] = { "CLK", "MOSI", "CS", "Mode" };
    v[0] = 0;
    switch (id) {
    case I_RATE: *label = "Rate"; fmt_rate(la_rates[L->rate_i], v, vn); break;
    case I_SAMP: {
        char c[16], t[16];
        *label = "Samples";
        fmt_count(samp_opts[L->samp_i], c, sizeof c);
        fmt_time((double)samp_opts[L->samp_i] / la_rates[L->rate_i], t, sizeof t);
        snprintf(v, vn, "%s, %s", c, t);
        break;
    }
    case I_TRIG:
        *label = "Trigger";
        if (!L->trig_i) snprintf(v, vn, "none");
        else snprintf(v, vn, "D%d %s", (L->trig_i - 1) / 2, (L->trig_i - 1) % 2 ? "fall" : "rise");
        break;
    case I_PRE: *label = "Pre-trigger"; snprintf(v, vn, "%d%%", L->pre); break;
    case I_DEC: *label = "Decode"; snprintf(v, vn, "%s", proto_name[L->dec.proto]); break;
    case I_P1: case I_P2: case I_P3: case I_P4: {
        int k = id - I_P1;
        if (L->dec.proto == LA_DEC_UART) {
            *label = uart_l[k];
            if (k == 0) snprintf(v, vn, "D%d", L->dec.uart_ch);
            else snprintf(v, vn, "%u", (unsigned)baud_opts[L->baud_i]);
        } else if (L->dec.proto == LA_DEC_I2C) {
            *label = i2c_l[k];
            snprintf(v, vn, "D%d", k ? L->dec.sda : L->dec.scl);
        } else {
            *label = spi_l[k];
            if (k == 0) snprintf(v, vn, "D%d", L->dec.clk);
            else if (k == 1) snprintf(v, vn, "D%d", L->dec.mosi);
            else if (k == 2) { if (L->dec.cs < 0) snprintf(v, vn, "none"); else snprintf(v, vn, "D%d", L->dec.cs); }
            else snprintf(v, vn, "%d", L->dec.spi_mode);
        }
        break;
    }
    case I_RUN:  *label = "Capture"; snprintf(v, vn, "%s", L->dev[0] ? "" : "no analyzer"); break;
    case I_SAVE: *label = "Save to USB"; snprintf(v, vn, "%s", L->buf ? ".sr" : ""); break;
    case I_ZOOM: *label = "Zoom"; snprintf(v, vn, "x%g", L->zoom); break;
    case I_POS: {
        *label = "Position";
        uint32_t n = L->buf ? L->res.n : 1;
        snprintf(v, vn, "%d%%", (int)(100.0 * L->pos / n + 0.5));
        break;
    }
    case I_EXIT: *label = "Exit"; snprintf(v, vn, "to the scope"); break;
    }
}

static int wrap(int v, int d, int n) { return ((v + d) % n + n) % n; }

static void redecode(las_t *L)
{
    L->nann = 0;
    L->dec.baud = baud_opts[L->baud_i];
    if (!L->buf || L->dec.proto == LA_DEC_OFF) return;
    if (!L->ann) L->ann = calloc(MAX_ANN, sizeof *L->ann);
    if (!L->ann) return;
    char err[160];
    int k = la_decode(&L->dec, L->buf, L->res.n, L->rate, L->ann, MAX_ANN, err, sizeof err);
    if (k < 0) set_status(L, C_WARN, "%s", err);
    else if (k >= MAX_ANN) set_status(L, C_WARN, "%s", "Only the first 20000 decoded items are shown");
    L->nann = k < 0 ? 0 : k;
}

static void clamp_view(las_t *L)
{
    double n = L->buf ? L->res.n : 1;
    if (L->zoom < 1) L->zoom = 1;
    if (L->zoom > n / 16) L->zoom = n / 16 >= 1 ? (double)(uint32_t)(n / 16) : 1;
    double w = n / L->zoom;
    if (L->pos > n - w) L->pos = n - w;
    if (L->pos < 0) L->pos = 0;
}

static void zoom_by(las_t *L, double f)
{
    double n = L->buf ? L->res.n : 1, w = n / L->zoom, mid = L->pos + w / 2;
    L->zoom *= f;
    clamp_view(L);
    L->pos = mid - n / L->zoom / 2;
    clamp_view(L);
}

static void adjust(las_t *L, int id, int d)
{
    int dec_changed = 0;
    switch (id) {
    case I_RATE: L->rate_i = wrap(L->rate_i, d, la_nrates); break;
    case I_SAMP: {
        int i = wrap(L->samp_i, d, NSAMP);
        if (samp_opts[i] > (uint32_t)la_max_samples()) i = d > 0 ? 0 : L->samp_i;
        L->samp_i = i;
        break;
    }
    case I_TRIG: L->trig_i = wrap(L->trig_i, d, 17); break;
    case I_PRE: L->pre = wrap(L->pre / 10, d, 10) * 10; break;
    case I_DEC: L->dec.proto = wrap(L->dec.proto, d, 4); dec_changed = 1; break;
    case I_P1: case I_P2: case I_P3: case I_P4: {
        int k = id - I_P1;
        dec_changed = 1;
        if (L->dec.proto == LA_DEC_UART) {
            if (k == 0) L->dec.uart_ch = wrap(L->dec.uart_ch, d, 8);
            else L->baud_i = wrap(L->baud_i, d, NBAUD);
        } else if (L->dec.proto == LA_DEC_I2C) {
            if (k == 0) L->dec.scl = wrap(L->dec.scl, d, 8);
            else L->dec.sda = wrap(L->dec.sda, d, 8);
        } else if (k == 0) L->dec.clk = wrap(L->dec.clk, d, 8);
        else if (k == 1) L->dec.mosi = wrap(L->dec.mosi, d, 8);
        else if (k == 2) L->dec.cs = wrap(L->dec.cs + 1, d, 9) - 1;     /* none, D0..D7 */
        else L->dec.spi_mode = wrap(L->dec.spi_mode, d, 4);
        break;
    }
    case I_ZOOM: zoom_by(L, d > 0 ? 2.0 : 0.5); break;
    case I_POS: {
        double n = L->buf ? L->res.n : 1;
        L->pos += d * n / L->zoom / 10;
        clamp_view(L);
        break;
    }
    }
    if (dec_changed) {
        set_status(L, C_DIM, "%s", "");
        redecode(L);
    }
}

/* ------------------------------------------------------------- drawing */

#define PANEL_W 250
#define ROW_H   20

static void draw_traces(las_t *L, int x0, int y0, int x1, int y1)
{
    fb_t *f = &L->u.fb;
    int lx = x0, wx = x0 + 30, pw = x1 - wx;
    int th = y1 - y0 - FONT_H - 6, rh = th / 8;
    for (int c = 0; c < 8; c++) {
        int ry = y0 + c * rh;
        fb_fill(f, wx, ry + rh - 1, pw, 1, 0x1c242e);
        char lab[4] = { 'D', (char)('0' + c), 0 };
        fb_text(f, lx, ry + (rh - FONT_H) / 2, lab, ch_col[c], 1);
    }
    if (!L->buf) {
        fb_text(f, wx + 10, y0 + th / 2 - FONT_H, "No capture yet: choose Capture", C_DIM, 1);
        return;
    }
    clamp_view(L);
    double n = L->res.n, w = n / L->zoom, s0 = L->pos;
    for (int c = 0; c < 8; c++) {
        int ry = y0 + c * rh, hi = ry + 4, lo = ry + rh * 55 / 100, prev = -1;
        for (int x = 0; x < pw; x++) {
            uint32_t a = (uint32_t)(s0 + w * x / pw), b = (uint32_t)(s0 + w * (x + 1) / pw);
            if (b <= a) b = a + 1;
            if (b > L->res.n) b = L->res.n;
            if (a >= L->res.n) break;
            uint8_t o = 0, an = 0xff;
            for (uint32_t i = a; i < b; i++) { o |= L->buf[i]; an &= L->buf[i]; }
            int lv = (an >> c & 1) ? 1 : (o >> c & 1) ? 2 : 0;    /* 2: both in this column */
            if (lv == 2 || (prev >= 0 && prev != lv)) fb_fill(f, wx + x, hi, 1, lo - hi + 1, ch_col[c]);
            else fb_fill(f, wx + x, lv ? hi : lo, 1, 1, ch_col[c]);
            prev = lv;
        }
    }
    /* decoded bytes on their channel; START/STOP markers on top */
    for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < L->nann; i++) {
        la_ann_t *a = &L->ann[i];
        int mark = a->kind == LA_ANN_START || a->kind == LA_ANN_STOP;
        if (mark != pass || a->e < s0 || a->s > s0 + w) continue;
        int xa = (int)((a->s - s0) * pw / w), xb = (int)((a->e - s0) * pw / w);
        if (xa < 0) xa = 0;
        if (xb > pw - 1) xb = pw - 1;
        int ry = y0 + a->row * rh, by = ry + rh * 60 / 100, bh = rh - (by - ry) - 2;
        uint32_t col = a->kind == LA_ANN_ERROR ? 0x8b1e1e : a->kind == LA_ANN_ADDR ? 0x1e5b8b :
                       a->kind == LA_ANN_DATA ? 0x1e6b4b : 0x6b5b1e;
        int tw = (int)strlen(a->text) * FONT_W;
        if (mark) {
            fb_fill(f, wx + xa, by, 1, bh, 0xf2c230);
            if (xa + FONT_W + 2 < pw) fb_text(f, wx + xa + 2, by + (bh - FONT_H) / 2, a->text, 0xf2c230, 1);
            continue;
        }
        if (xb - xa >= 3) xb--;              /* a gap between neighbours */
        fb_fill(f, wx + xa, by, xb - xa + 1, bh, col);
        if (xb - xa >= tw + 2)
            fb_text(f, wx + (xa + xb - tw) / 2, by + (bh - FONT_H) / 2, a->text, C_SEL_FG, 1);
    }
    /* trigger and time scale */
    char t0[24], t1[24], tw[24], line[96];
    double tz = L->res.triggered ? L->res.trig : 0;
    if (L->res.triggered && L->res.trig >= s0 && L->res.trig <= s0 + w) {
        int xt = (int)((L->res.trig - s0) * pw / w);
        for (int y = y0; y < y0 + th; y += 6) fb_fill(f, wx + xt, y, 1, 3, C_WARN);
    }
    fmt_tpos((s0 - tz) / L->rate, w / L->rate / 10, t0, sizeof t0);
    fmt_tpos((s0 + w - tz) / L->rate, w / L->rate / 10, t1, sizeof t1);
    fmt_time(w / L->rate, tw, sizeof tw);
    int ty = y0 + th + 4;
    fb_text(f, wx, ty, t0, C_DIM, 1);
    fb_text(f, x1 - (int)strlen(t1) * FONT_W, ty, t1, C_DIM, 1);
    snprintf(line, sizeof line, "%s shown%s", tw, L->res.triggered ? ", T = trigger" : "");
    fb_text(f, wx + (pw - (int)strlen(line) * FONT_W) / 2, ty, line, C_TEXT, 1);
}

static void draw(las_t *L)
{
    ui_t *u = &L->u;
    fb_t *f = &u->fb;
    ui_frame(u, "Logic Analyzer", ui_has_panel(u)
             ? "V0: select  H-POS: change  V0 push: OK  T/DIV: zoom  LEVEL: move  RUN: capture  MENU: exit"
             : "UP/DOWN: select  LEFT/RIGHT: change  OK: run  BACK: exit");
    int y0 = ui_body_y(u) - 8, y1 = f->h - FONT_H - 16;
    fb_fill(f, 0, y0 - 4, PANEL_W, y1 - y0 + 4, C_PANEL);
    int id[16], n = items(L, id);
    int y = y0;
    for (int i = 0; i < n; i++, y += ROW_H) {
        const char *label = "";
        char v[48];
        item_text(L, id[i], &label, v, sizeof v);
        int s = i == L->sel;
        if (s) fb_fill(f, 2, y - 3, PANEL_W - 4, ROW_H, C_SEL_BG);
        fb_text(f, 8, y, label, s ? C_SEL_FG : C_TEXT, 1);
        int adj = id[i] != I_RUN && id[i] != I_SAVE && id[i] != I_EXIT;
        char vb[56];
        snprintf(vb, sizeof vb, adj && s ? "<%s>" : "%s", v);
        fb_text(f, PANEL_W - 8 - (int)strlen(vb) * FONT_W, y, vb, s ? C_SEL_FG : C_CYAN, 1);
    }
    /* analyzer and status lines, wrapped to the panel */
    y += 8;
    const char *txt[2] = { L->dev[0] ? L->dev : "No logic analyzer on the front USB port", L->status };
    uint32_t cols[2] = { L->dev[0] ? C_DIM : C_WARN, L->status_col ? L->status_col : C_TEXT };
    int per = (PANEL_W - 16) / FONT_W;
    for (int t = 0; t < 2; t++) {
        const char *p = txt[t];
        while (*p && y < y1 - FONT_H) {
            int len = (int)strlen(p), k = len > per ? per : len;
            if (len > per) { int b = k; while (b > per / 2 && p[b] != ' ') b--; if (p[b] == ' ') k = b; }
            char line[64];
            snprintf(line, sizeof line, "%.*s", k, p);
            fb_text(f, 8, y, line, cols[t], 1);
            y += FONT_H + 2;
            p += k;
            while (*p == ' ') p++;
        }
    }
    if (L->buf) {
        char info[64], r[16], c[16];
        fmt_rate(L->rate, r, sizeof r);
        fmt_count(L->res.n, c, sizeof c);
        snprintf(info, sizeof info, "%s at %s, %d decoded", c, r, L->nann);
        if (y < y1 - FONT_H) fb_text(f, 8, y, info, C_DIM, 1);
    }
    draw_traces(L, PANEL_W + 10, y0, f->w - 8, y1);
    fb_flush(f);
}

/* ------------------------------------------------------------- actions */

static void scan(las_t *L)
{
    la_dev_t d;
    L->last_scan = now_s();
    if (la_find(&d, 1) < 1) { L->dev[0] = 0; return; }
    snprintf(L->dev, sizeof L->dev, "%s on %s, %s%s", d.name, d.port,
             d.speed >= 480 ? "high speed" : "full speed", d.lafw ? "" : ", no firmware yet");
}

static int progress(void *ctx, int phase, uint64_t got)
{
    las_t *L = ctx;
    char m[96];
    if (phase == LA_PH_FIRMWARE) snprintf(m, sizeof m, "Loading the analyzer's firmware...");
    else if (phase == LA_PH_WAIT) snprintf(m, sizeof m, "Waiting for the trigger, %llu samples seen. MENU: cancel",
                                          (unsigned long long)got);
    else snprintf(m, sizeof m, "Capturing: %llu of %u samples. MENU: cancel",
                  (unsigned long long)got, (unsigned)samp_opts[L->samp_i]);
    set_status(L, C_WARN, "%s", m);
    draw(L);
    return input_wait(&L->u.in, 0, NULL) == K_BACK || g_stop;
}

/* la_kingst_import's: a KingstVIS download takes a while */
static void import_tell(void *ctx, const char *what, int percent)
{
    las_t *L = ctx;
    set_status(L, C_WARN, "KingstVIS on the USB stick: %s, %d %%. Leave the stick in", what, percent);
    draw(L);
}

/* Kingst's files from a stick that has just come: into /etc/dsomod/kingst
 * (one USB port: the stick goes before the analyzer comes) */
static void kingst_stick(las_t *L)
{
    static int was;
    char m[4096] = "", km[200] = "";
    int now = read_file("/proc/mounts", m, sizeof m) >= 0 && strstr(m, " " USB_ROOT " ");
    if (now && !was) {
        if (la_kingst_import(import_tell, L, km, sizeof km) > 0)
            set_status(L, C_OK, "%s.%s", km, la_kingst_plugged() ? "" : " Now plug in the Kingst analyzer");
        else if (km[0]) set_status(L, C_WARN, "%s", km);
    }
    was = now;
    /* said once for each time it is plugged in, not only after Capture */
    static int said;
    int need = la_kingst_plugged() && la_kingst_missing();
    if (need && !said && !km[0])
        set_status(L, C_WARN, "%s", "Needs Kingst's own files, once: put KingstVIS for Linux on a USB stick "
                   "and plug that in here instead of the analyzer");
    said = need;
}

static void capture(las_t *L)
{
    la_cfg_t c = { .rate = la_rates[L->rate_i], .samples = samp_opts[L->samp_i],
                   .pre_pct = L->pre, .timeout_s = 0 };
    scan(L);
    if (!L->dev[0]) {
        set_status(L, C_WARN, "%s", "Supported: Cypress FX2 analyzers with fx2lafw (8 channel "
                   "\"Saleae Logic\" and USBee AX clones, bare FX2 boards); Kingst LA1010 (experimental)");
        return;
    }
    if (L->trig_i) {
        uint8_t b = (uint8_t)(1u << ((L->trig_i - 1) / 2));
        if ((L->trig_i - 1) % 2) c.trig.fall = b; else c.trig.rise = b;
    }
    /* the last capture stays until this one succeeds, if memory allows */
    uint8_t *buf = c.samples <= (uint32_t)la_max_samples() ? malloc(c.samples) : NULL;
    if (!buf && L->buf) {
        free(L->buf);
        L->buf = NULL;
        L->nann = 0;
        buf = c.samples <= (uint32_t)la_max_samples() ? malloc(c.samples) : NULL;
    }
    if (!buf) { set_status(L, C_ERR, "%s", "Not enough free memory for this many samples"); return; }
    char err[160];
    la_res_t r;
    int rc = la_capture(&c, buf, &r, progress, L, err, sizeof err);
    scan(L);
    if (rc) {
        free(buf);
        if (err[0] >= 'a' && err[0] <= 'z') err[0] -= 'a' - 'A';
        set_status(L, rc > 0 || !strcmp(err, "Cancelled") ? C_WARN : C_ERR, "%s%s", err,
                   L->buf ? ". The last capture is kept." : "");
        return;
    }
    free(L->buf);
    L->buf = buf;
    L->res = r;
    L->rate = r.rate ? r.rate : c.rate;
    L->zoom = 1;
    L->pos = 0;
    if (r.rate && r.rate != c.rate) {
        char a[16], b[16];
        fmt_rate(c.rate, a, sizeof a);
        fmt_rate(r.rate, b, sizeof b);
        set_status(L, C_OK, "Captured%s at %s: %s is not possible on this analyzer",
                   r.triggered ? " (triggered)" : "", b, a);
    } else set_status(L, C_OK, "%s", r.triggered ? "Captured (triggered)" : "Captured");
    redecode(L);
    klog("la screen: %u samples at %u Hz", (unsigned)r.n, (unsigned)L->rate);
}

static void save_usb(las_t *L)
{
    char path[96], err[160];
    if (!L->buf) { set_status(L, C_WARN, "%s", "Nothing to save: capture first"); return; }
    if (la_usb_name(path, sizeof path)) { set_status(L, C_ERR, "%s", "No USB stick (or no free name on it)"); return; }
    set_status(L, C_WARN, "Saving %s ...", path + strlen(USB_ROOT) + 1);
    draw(L);
    if (la_save(path, L->buf, &L->res, L->rate, err, sizeof err)) set_status(L, C_ERR, "%s", err);
    else set_status(L, C_OK, "Saved %s (sigrok / PulseView)", path + strlen(USB_ROOT) + 1);
}

int la_screen(void)
{
    static las_t L;
    ui_t *u = &L.u;
    conf_load(&u->cf, MAIN_CONF);
    load_conf(&L);
    L.zoom = 1;
    theme_lanes_t tl;
    theme_lanes_load(&tl);
    if (tl.keyed) memcpy(ch_col, tl.trace, sizeof ch_col);
    /* the lanes in phoenix's wave area use the analyzer too: off while
     * this screen is open, on again after it */
    int lanes = lanes_running();
    if (lanes) lanes_stop(1);
    if (la_lock() < 0) {
        fprintf(stderr, "the analyzer is in use (dsomod la capture)\n");
        klog("la screen: the analyzer is in use");
        if (lanes) lanes_start();
        return 1;
    }
    phoenix_stop();
    if (fb_open(&u->fb, getenv("DSOMOD_FB") ? getenv("DSOMOD_FB") : "/dev/fb0")) {
        perror("fb0");
        phoenix_start();
        return 1;
    }
    if (input_open(&u->in, &u->cf)) {
        fprintf(stderr, "no input devices\n");
        fb_close(&u->fb);
        phoenix_start();
        return 1;
    }
    input_grab(&u->in, 1);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    ui_frame(u, "Logic Analyzer", NULL);
    fb_text(&u->fb, 20, ui_body_y(u), "release the key...", C_DIM, ui_scale(u));
    fb_flush(&u->fb);
    input_settle(&u->in, 15000);
    klog("la screen opened");
    scan(&L);
    set_status(&L, C_DIM, "%s", "The USB host speed limits the rate: a too high rate stops the capture");
    kingst_stick(&L);

    while (!g_stop) {
        int id[16], n = items(&L, id);
        if (L.sel >= n) L.sel = n - 1;
        draw(&L);
        int raw = 0, k = input_wait(&u->in, 1000, &raw);
        int panel = u->in.last_panel;
        if (k == K_NONE) {
            if (now_s() - L.last_scan > 2) { scan(&L); kingst_stick(&L); }
            continue;
        }
        if (k == K_OTHER && panel) {
            if (raw == PK_RUN || raw == PK_SINGLE) capture(&L);
            else if (raw == PK_TBASE_UP) zoom_by(&L, 2.0);
            else if (raw == PK_TBASE_DN) zoom_by(&L, 0.5);
            else if (raw == PK_LEVEL_UP) adjust(&L, I_POS, 1);
            else if (raw == PK_LEVEL_DN) adjust(&L, I_POS, -1);
            continue;
        }
        switch (k) {
        case K_UP:    L.sel = (L.sel + n - 1) % n; break;
        case K_DOWN:  L.sel = (L.sel + 1) % n; break;
        case K_LEFT:  adjust(&L, id[L.sel], -1); break;
        case K_RIGHT: adjust(&L, id[L.sel], 1); break;
        case K_OK:
            if (id[L.sel] == I_RUN) capture(&L);
            else if (id[L.sel] == I_SAVE) save_usb(&L);
            else if (id[L.sel] == I_EXIT) g_stop = 1;
            else adjust(&L, id[L.sel], 1);
            break;
        case K_BACK: g_stop = 1; break;
        }
    }
    save_conf(&L);
    fb_fill(&u->fb, 0, 0, u->fb.w, u->fb.h, 0);
    fb_text(&u->fb, 20, 20, "Back to the scope...", C_TEXT, ui_scale(u));
    fb_flush(&u->fb);
    input_close(&u->in);
    fb_close(&u->fb);
    free(L.buf);
    free(L.ann);
    klog("la screen closed");
    phoenix_start();
    la_unlock();
    if (lanes) { fflush(stdout); lanes_start(); }
    return 0;
}
