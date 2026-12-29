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
 *   T/DIV knob   zoom, push: all of it   LEVEL knob   move the view
 *   F1, F2       back, forward (hold: goes on)
 *   F3, F4       to the last, the next change that is not in view
 *   F5           the trigger             F6 (MODE)    the traces alone
 *   RUN/STOP, SINGLE                     capture
 * Settings: /etc/dsomod/la.conf.
 */
#include "dsomod.h"
#include "ui.h"
#include "la_view.h"
#include "ptr.h"
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <unistd.h>
#include <linux/input-event-codes.h>

#define MAX_ANN   3000            /* decoded items drawn at a time; more are a band */

/* front panel codes (emu/suniv/README.md) */
#define PK_F1       2
#define PK_F2       3
#define PK_F3       4
#define PK_F4       5
#define PK_F5       6
#define PK_F6       7
#define PK_LEVEL    32
#define PK_TBASE    36
#define PK_SINGLE   20
/* the mouse's spots: the settings are 1 + i, their < 100 + i and > 200 + i */
#define SP_TRACES   300
#define SP_LINE     301
#define PK_RUN      21
#define PK_LEVEL_UP 43
#define PK_LEVEL_DN 44
#define PK_TBASE_UP 51          /* clockwise: finer time base = zoom in */
#define PK_TBASE_DN 52

/* the buffer; 0: as much as there is room for */
static const uint32_t samp_opts[] = { 10000, 20000, 50000, 100000, 200000, 500000, 1000000,
                                      2000000, 5000000, 10000000, 20000000, 0 };
#define NSAMP ((int)(sizeof samp_opts / sizeof samp_opts[0]))
static const uint32_t baud_opts[] = { 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200,
                                      230400, 460800, 921600, 1000000 };
#define NBAUD ((int)(sizeof baud_opts / sizeof baud_opts[0]))
static const char *const proto_name[] = { "off", "UART", "I2C", "SPI" };
/* the lanes' colours; a theme's lane_colors replace them (la_screen) */
static uint32_t ch_col[8] = { 0xf2c230, 0x39c5cf, 0xff6ec7, 0x3fb950,
                              0xf0883e, 0xa371f7, 0x58a6ff, 0xd8dee9 };

enum { I_RATE, I_SAMP, I_TRIG, I_PRE, I_DEC, I_P1, I_P2, I_P3, I_P4,
       I_RUN, I_SAVE, I_ZOOM, I_POS, I_AGAIN, I_SPEED, I_EXIT };

typedef struct {
    ui_t u;
    int sel;
    int rate_i, samp_i, trig_i, pre, baud_i;   /* trig_i: 0 none, 1 + 2 * ch + fall */
    la_dec_cfg_t dec;
    uint8_t *buf;
    la_res_t res;
    uint32_t rate;
    lav_sum_t sum;                     /* the capture in short, and its decoded items (la_view.h) */
    lav_dec_t items;
    la_ann_t *ann;                     /* the items in view, read for samples ann_a .. ann_e */
    int nann, ann_more;
    uint32_t ann_a, ann_e;
    double zoom, pos;                  /* window: n / zoom samples from sample pos */
    double seen_n, seen_trig;          /* the last good capture's length and trigger, also when it is gone */
    double was_zoom, was_pos;          /* before all of it was shown (T/DIV push) */
    int wide;                          /* 1: no settings, the traces have the whole width */
    char status[160];
    uint32_t status_col;
    char dev[96];
    double last_scan;
    int busy;
    int wx, ww;                        /* where the traces are on the LCD */
    double drag;                       /* the mouse: the sample it holds */
    uint32_t want;                     /* the capture that runs: so many samples */
    int again;                         /* la.conf's AGAIN: start again when samples were lost */
    int sy, sy1;                       /* the panel's device and status lines: from there, to there */
    double told;                       /* when progress() last wrote there */
    uint64_t got;                      /* samples at the last look, and which try this is */
    int tryn;
    uint32_t testing;                  /* > 0: the speed test is at this rate */
    double test_secs;
    char test_note[48];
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
    if (v >= 1000000) snprintf(out, n, "%.3gM", v / 1e6);
    else if (v >= 100000 || (v >= 1000 && v % 1000 == 0)) snprintf(out, n, "%uk", (unsigned)(v / 1000));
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

/* the buffer in samples as it is set now: never more than there is room for */
static uint32_t buffer_len(const las_t *L)
{
    uint32_t want = samp_opts[L->samp_i], room = la_room(L->buf ? L->res.n : 0);
    if (want && want <= room) return want;
    return room > 200000 ? room / 100000 * 100000 : room / 1000 * 1000;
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
    L->samp_i = find_u32(samp_opts, NSAMP, conf_int(&c, "SAMPLES", 100000), 3);
    L->trig_i = (int)conf_int(&c, "TRIGGER", 0);
    if (L->trig_i < 0 || L->trig_i > 16) L->trig_i = 0;
    L->pre = (int)conf_int(&c, "PRE", 10);
    if (L->pre < 0 || L->pre > 90) L->pre = 10;
    la_opt_t o;
    la_options(&o);
    L->again = o.again;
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
    conf_set_int(&c, "AGAIN", L->again);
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
    id[n++] = I_RUN; id[n++] = I_SAVE; id[n++] = I_ZOOM; id[n++] = I_POS;
    id[n++] = I_AGAIN; id[n++] = I_SPEED; id[n++] = I_EXIT;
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
        uint32_t len = L->busy ? L->want : buffer_len(L);
        *label = "Buffer";
        fmt_count(len, c, sizeof c);
        fmt_time((double)len / la_rates[L->rate_i], t, sizeof t);
        snprintf(v, vn, "%s%s, %s", samp_opts[L->samp_i] == len ? "" : "max ", c, t);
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
    case I_RUN:  *label = L->busy ? "Stop here" : "Capture"; snprintf(v, vn, "%s", L->dev[0] ? "" : "no analyzer"); break;
    case I_SAVE: *label = "Save to USB"; snprintf(v, vn, "%s", L->buf ? ".sr" : ""); break;
    case I_ZOOM:
        *label = "Zoom";
        if (!L->buf) snprintf(v, vn, "-");
        else if (L->zoom < 9.95) snprintf(v, vn, "x%.2g", L->zoom);
        else snprintf(v, vn, "x%.0f", L->zoom);
        break;
    case I_POS: {
        *label = "Position";
        if (L->buf) snprintf(v, vn, "%d%%", (int)(100.0 * L->pos / L->res.n + 0.5));
        else snprintf(v, vn, "-");
        break;
    }
    case I_AGAIN:
        *label = "If too slow";
        if (L->again) snprintf(v, vn, "try %d times", L->again + 1); else snprintf(v, vn, "stop");
        break;
    case I_SPEED: *label = "Speed Test"; snprintf(v, vn, "%s", L->busy ? "" : "finds the Rate"); break;
    case I_EXIT: *label = "Exit"; snprintf(v, vn, "to the scope"); break;
    }
}

static int wrap(int v, int d, int n) { return ((v + d) % n + n) % n; }

static void draw(las_t *L);
static void speed_test(las_t *L);
static void save_conf(las_t *L);

/* la_view.c's, between two pieces of a capture: MENU ends it */
static int decode_tell(void *ctx, uint32_t at)
{
    static double last;
    las_t *L = ctx;
    double t = now_s();
    if (t - last < 0.7) return 0;
    last = t;
    char was[sizeof L->status];
    uint32_t col = L->status_col;
    memcpy(was, L->status, sizeof was);
    set_status(L, C_WARN, "Decoding: %d %%. MENU: stop", (int)(100.0 * at / L->res.n));
    draw(L);
    int stop = input_wait(&L->u.in, 0, NULL) == K_BACK || g_stop;
    memcpy(L->status, was, sizeof was);
    L->status_col = col;
    return stop;
}

static void redecode(las_t *L)
{
    L->items.n = L->items.total = 0;
    L->nann = 0;
    L->ann_a = 1; L->ann_e = 0;
    L->dec.baud = baud_opts[L->baud_i];
    if (!L->buf || L->dec.proto == LA_DEC_OFF) return;
    char err[160];
    int r = lav_decode(&L->items, &L->dec, L->buf, L->res.n, L->rate, &L->sum, decode_tell, L, err, sizeof err);
    L->ann_a = 1; L->ann_e = 0;                  /* (decode_tell() drew with what there was) */
    if (r < 0) set_status(L, C_WARN, "%s", err);
    else if (r) set_status(L, C_WARN, "%s", "Not all of it is decoded");
}

/* the decoded items in the window */
static void read_items(las_t *L, uint32_t a, uint32_t e)
{
    if (a == L->ann_a && e == L->ann_e) return;
    L->nann = L->ann_more = 0;
    if (!L->items.total) return;
    if (!L->ann) L->ann = calloc(MAX_ANN, sizeof *L->ann);
    if (!L->ann) return;
    L->nann = lav_items(&L->items, &L->dec, L->buf, L->res.n, L->rate, &L->sum, a, e, L->ann, MAX_ANN, &L->ann_more);
    L->ann_a = a; L->ann_e = e;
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

/* what is at this part of the window stays there */
static void zoom_at(las_t *L, double f, double part)
{
    double n = L->buf ? L->res.n : 1, at = L->pos + part * n / L->zoom;
    L->zoom *= f;
    clamp_view(L);
    L->pos = at - part * n / L->zoom;
    clamp_view(L);
    set_status(L, C_DIM, "%s", "");
}
static void zoom_by(las_t *L, double f) { zoom_at(L, f, 0.5); }

/* ------------------------------------------------- along the capture */
static int nothing_to_move(las_t *L)
{
    if (!L->buf) { set_status(L, C_WARN, "%s", "No capture yet: RUN/STOP starts one"); return 1; }
    if (L->zoom <= 1) {
        set_status(L, C_WARN, "All of the capture is in view: turn %s to zoom in", input_mouse_there(&L->u.in) ? "T/DIV or the wheel" : "T/DIV");
        return 1;
    }
    set_status(L, C_DIM, "%s", "");
    return 0;
}

/* by a part of the window */
static void move_by(las_t *L, double part)
{
    if (nothing_to_move(L)) return;
    double was = L->pos;
    L->pos += part * L->res.n / L->zoom;
    clamp_view(L);
    if (L->pos == was) set_status(L, C_DIM, "%s", part > 0 ? "This is the end of the capture" : "This is the start of the capture");
}

/* sample at, seen at this part of the window */
static void look_at(las_t *L, double at, double part)
{
    L->pos = at - part * L->res.n / L->zoom;
    clamp_view(L);
}

/* The next change that is not in view yet, or the last one before the window:
 * quiet stretches are jumped over. With a decoder its own channels count. */
static void jump(las_t *L, int dir)
{
    if (nothing_to_move(L)) return;
    double w = L->res.n / L->zoom, e = L->pos + w;
    uint8_t mask = lav_dec_mask(&L->dec);
    if (!mask) mask = 0xff;
    long at = dir > 0 ? (e >= L->res.n ? -1 : lav_next(&L->sum, L->buf, L->res.n, (uint32_t)e, mask))
                      : lav_prev(&L->sum, L->buf, L->res.n, (uint32_t)L->pos, mask);
    if (at < 0) {
        set_status(L, C_DIM, "Nothing changes %s%s", dir > 0 ? "after this" : "before this", mask == 0xff ? "" : " on the decoder's channels");
        return;
    }
    look_at(L, at, dir > 0 ? 0.1 : 0.9);
}

static void to_trigger(las_t *L)
{
    if (nothing_to_move(L)) return;
    if (L->res.triggered) look_at(L, L->res.trig, 0.5);
    else look_at(L, 0, 0);
}

/* all of it, and back */
static void all_or_back(las_t *L)
{
    double z = L->zoom, p = L->pos;
    if (z > 1) { L->zoom = 1; L->pos = 0; L->was_zoom = z; L->was_pos = p; }
    else if (L->was_zoom > 1) { L->zoom = L->was_zoom; L->pos = L->was_pos; clamp_view(L); }
    set_status(L, C_DIM, "%s", "");
}

static void adjust(las_t *L, int id, int d);
static void save_usb(las_t *L);
/* the mouse in one of the spots */
static void clicked(las_t *L, const int *id, int n)
{
    const input_t *in = &L->u.in;
    int at = in->hit, down = in->ptype == PTR_DOWN, i = at >= 200 ? at - 200 : at >= 100 ? at - 100 : at - 1;
    if (at == SP_TRACES) {
        double part = (double)(in->px - L->wx) / L->ww, w = L->res.n / L->zoom;
        if (in->ptype == PTR_WHEEL) for (int k = abs(in->pwheel); k > 0; k--) zoom_at(L, in->pwheel > 0 ? 2 : 0.5, part);
        else if (down && in->ptwice) all_or_back(L);
        else if (down) L->drag = L->pos + part * w;
        else if (in->ptype == PTR_MOVE && L->zoom > 1) { L->pos = L->drag - part * w; clamp_view(L); }
    } else if (at == SP_LINE) {                              /* what is clicked comes to the middle */
        if (in->ptype == PTR_WHEEL) move_by(L, in->pwheel > 0 ? -0.1 : 0.1);
        else if ((down || in->ptype == PTR_MOVE) && !(down && nothing_to_move(L)))
            look_at(L, (double)(in->px - L->wx) / L->ww * L->res.n, 0.5);
    } else if (i >= 0 && i < n) {
        if (in->ptype == PTR_WHEEL) { L->sel = i; adjust(L, id[i], in->pwheel > 0 ? 1 : -1); return; }
        if (!down) return;
        L->sel = i;
        if (at >= 100) adjust(L, id[i], at >= 200 ? 1 : -1);
        else if (id[i] == I_SAVE) save_usb(L);
        else if (id[i] == I_SPEED) speed_test(L);
        else if (id[i] == I_EXIT) g_stop = 1;
    }
}

static void adjust(las_t *L, int id, int d)
{
    int dec_changed = 0;
    switch (id) {
    case I_RATE: L->rate_i = wrap(L->rate_i, d, la_nrates); break;
    case I_SAMP: {
        uint32_t room = la_room(L->buf ? L->res.n : 0);
        do L->samp_i = wrap(L->samp_i, d, NSAMP); while (samp_opts[L->samp_i] > room);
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
    case I_AGAIN: L->again = wrap(L->again, d, 6); save_conf(L); break;     /* (la_capture_again() reads the file) */
    case I_ZOOM: zoom_by(L, d > 0 ? 2.0 : 0.5); break;
    case I_POS: move_by(L, d / 10.0); break;
    }
    if (dec_changed) {
        set_status(L, C_DIM, "%s", "");
        redecode(L);
    }
}

/* ------------------------------------------------------------- drawing */

#define PANEL_W 250
#define ROW_H   20
#define KEYS_W  72                      /* what F1 .. F5 do, beside the keys */
#define LINE_H  16                      /* the bar with the whole capture */

static void chevron(fb_t *f, int x, int y, int dir, uint32_t c)
{
    int xy[] = { (x - 4 * dir) * 16, (y - 8) * 16, (x + 4 * dir) * 16, y * 16, (x - 4 * dir) * 16, (y + 8) * 16 };
    fb_poly(f, xy, 3, 44, c, 256);
}

static void draw_keys(las_t *L)
{
    static const int mid[5] = { 82, 158, 241, 324, 407 };      /* the keys beside the LCD */
    const char *const name[5] = { "Back", "Forward", "Previous", "Next", L->buf && !L->res.triggered ? "Start" : "Trigger" };
    const uitheme_t *t = ui_theme();
    fb_t *f = &L->u.fb;
    int x = f->w - KEYS_W - 4, live = L->buf && L->zoom > 1;
    uint32_t bg = ui_mix(t->c[TC_PANEL_HI], t->c[TC_PANEL], 100);
    uint32_t c = ui_readable(live ? t->c[TC_TEXT] : t->c[TC_TEXT_DIM], bg), ic = live ? ui_readable(t->c[TC_ACCENT], bg) : c;
    for (int i = 0; i < 5; i++) {
        int y = mid[i] - 27, cx = x + KEYS_W / 2, iy = y + 19;
        fb_rrect(f, x, y, KEYS_W, 54, t->radius > 10 ? 10 : t->radius, t->c[TC_PANEL_HI], t->c[TC_PANEL], 256);
        fb_rrect_line(f, x, y, KEYS_W, 54, t->radius > 10 ? 10 : t->radius, t->c[TC_GRID], 256);
        if (i < 2) chevron(f, cx, iy, i ? 1 : -1, ic);
        else if (i < 4) { chevron(f, cx, iy, i == 3 ? 1 : -1, ic); fb_fill(f, cx + (i == 3 ? 8 : -10), iy - 9, 3, 18, ic); }
        else fb_atext(f, DFACE_UI18, cx - fb_atext_w(DFACE_UI18, L->buf && !L->res.triggered ? "0" : "T") / 2, iy + 6, L->buf && !L->res.triggered ? "0" : "T", ic);
        fb_atext(f, DFACE_UI14, cx - fb_atext_w(DFACE_UI14, name[i]) / 2, y + 45, name[i], c);
        input_spot_key(&L->u.in, x, y, KEYS_W + 4, 54, K_OTHER, PK_F1 + i);
    }
}

/* the whole capture: where something happens, the trigger, and which part of
 * it is in view */
static void draw_line(las_t *L, int x, int y, int w)
{
    const uitheme_t *t = ui_theme();
    fb_t *f = &L->u.fb;
    double n = L->res.n;
    uint8_t mask = lav_dec_mask(&L->dec);
    if (!mask) mask = 0xff;
    fb_fill(f, x, y, w, LINE_H, t->c[TC_PANEL]);
    int a = (int)(L->pos / n * w), b = (int)((L->pos + n / L->zoom) / n * w + 0.999);
    if (b - a < 3) { a = a > w - 3 ? w - 3 : a; b = a + 3; }
    if (L->zoom > 1) fb_fill(f, x + a, y, b - a, LINE_H, ui_mix(t->c[TC_PANEL], t->c[TC_ACCENT], 110));
    for (int i = 0; i < w; i++) {
        uint32_t s = (uint32_t)(n * i / w), e = (uint32_t)(n * (i + 1) / w);
        uint8_t hi, lo;
        if (s) s--;                                  /* (an edge between two columns) */
        if (e > L->res.n) e = L->res.n;
        if (e <= s + 1) e = s + 2 > L->res.n ? L->res.n : s + 2;
        lav_levels(&L->sum, L->buf, s, e, &hi, &lo);
        int on = hi & lo & mask, in = i >= a && i < b && L->zoom > 1;
        fb_fill(f, x + i, on ? y + 4 : y + LINE_H / 2, 1, on ? LINE_H - 8 : 1, in ? t->c[TC_TEXT] : t->c[TC_TEXT_DIM]);
    }
    if (L->res.triggered) fb_fill(f, x + (int)(L->res.trig / n * (w - 1)), y, 2, LINE_H, C_WARN);
    if (L->zoom > 1) fb_rect(f, x + a, y, b - a, LINE_H, t->c[TC_ACCENT]);
}

static void draw_traces(las_t *L, int x0, int y0, int x1, int y1)
{
    fb_t *f = &L->u.fb;
    int lx = x0, wx = x0 + 30, pw = x1 - wx;
    int th = y1 - y0 - FONT_H - 6 - LINE_H - 4, rh = th / 8;
    for (int c = 0; c < 8; c++) {
        int ry = y0 + c * rh;
        fb_fill(f, wx, ry + rh - 1, pw, 1, 0x1c242e);
        char lab[4] = { 'D', (char)('0' + c), 0 };
        fb_text(f, lx, ry + (rh - FONT_H) / 2, lab, ch_col[c], 1);
    }
    if (!L->buf) {
        fb_text(f, wx + 10, y0 + th / 2 - FONT_H, L->busy ? "" : "No capture yet: RUN/STOP starts one", C_DIM, 1);
        return;
    }
    clamp_view(L);
    L->wx = wx; L->ww = pw;
    input_spot(&L->u.in, wx, y0, pw, th, SP_TRACES);
    double n = L->res.n, w = n / L->zoom, s0 = L->pos;
    int prev[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    for (int x = 0; x < pw; x++) {
        uint32_t a = (uint32_t)(s0 + w * x / pw), b = (uint32_t)(s0 + w * (x + 1) / pw);
        if (b <= a) b = a + 1;
        if (b > L->res.n) b = L->res.n;
        if (a >= L->res.n) break;
        uint8_t one, zero;
        lav_levels(&L->sum, L->buf, a, b, &one, &zero);
        for (int c = 0; c < 8; c++) {
            int ry = y0 + c * rh, hi = ry + 4, lo = ry + rh * 55 / 100;
            int lv = !(zero >> c & 1) ? 1 : (one >> c & 1) ? 2 : 0;    /* 2: both in this column */
            if (lv == 2 || (prev[c] >= 0 && prev[c] != lv)) fb_fill(f, wx + x, hi, 1, lo - hi + 1, ch_col[c]);
            else fb_fill(f, wx + x, lv ? hi : lo, 1, 1, ch_col[c]);
            prev[c] = lv;
        }
    }
    read_items(L, (uint32_t)s0, (uint32_t)(s0 + w));
    if (L->ann_more) {                           /* too many to read: where they are */
        int row = L->nann ? L->ann[0].row : 0, by = y0 + row * rh + rh * 60 / 100, bh = rh * 40 / 100 - 2;
        for (uint32_t k = 0; k < L->items.n; k++) {
            const lav_cp_t *q = &L->items.cp[k];
            if (q->e < s0 || q->s > s0 + w) continue;
            int xa = q->s < s0 ? 0 : (int)((q->s - s0) * pw / w), xb = q->e > s0 + w ? pw - 1 : (int)((q->e - s0) * pw / w);
            if (xb > pw - 1) xb = pw - 1;
            fb_fill(f, wx + xa, by, xb - xa + 1, bh, 0x1e6b4b);
        }
        const char *m = "zoom in to read";
        fb_text(f, wx + (pw - (int)strlen(m) * FONT_W) / 2, by + (bh - FONT_H) / 2, m, C_SEL_FG, 1);
    }
    /* decoded bytes on their channel; START/STOP markers on top */
    for (int pass = 0; pass < 2 && !L->ann_more; pass++)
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
    fmt_tpos((s0 - tz) / L->rate, w / L->rate / 100, t0, sizeof t0);
    fmt_tpos((s0 + w - tz) / L->rate, w / L->rate / 100, t1, sizeof t1);
    fmt_time(w / L->rate, tw, sizeof tw);
    int ty = y0 + th + 4;
    fb_text(f, wx, ty, t0, C_DIM, 1);
    fb_text(f, x1 - (int)strlen(t1) * FONT_W, ty, t1, C_DIM, 1);
    snprintf(line, sizeof line, "%s shown%s", tw, L->res.triggered ? ", T = trigger" : "");
    fb_text(f, wx + (pw - (int)strlen(line) * FONT_W) / 2, ty, line, C_TEXT, 1);
    draw_line(L, wx, ty + FONT_H + 4, pw);
    if (input_mouse_there(&L->u.in)) {           /* F6 for the mouse: the settings away, and back */
        int by = ty + FONT_H + 1, bh = LINE_H + 6;
        fb_rrect(f, lx, by, 24, bh, 4, ui_theme()->c[TC_PANEL_HI], ui_theme()->c[TC_PANEL], 256);
        fb_rrect_line(f, lx, by, 24, bh, 4, ui_theme()->c[TC_GRID], 256);
        chevron(f, lx + 12, by + bh / 2, L->wide ? 1 : -1, ui_readable(ui_theme()->c[TC_ACCENT], ui_theme()->c[TC_PANEL]));
        input_spot_key(&L->u.in, lx - 4, by - 4, 32, bh + 8, K_OTHER, PK_F6);
    }
    input_spot(&L->u.in, wx, ty + FONT_H, pw, LINE_H + 12, SP_LINE);
}

/* "20M at 4 MHz, 5 s" and "322546 decoded" ("" without a decoder) */
static void what_captured(const las_t *L, char a[64], char b[64])
{
    char r[16], c[16], t[16];
    fmt_rate(L->rate, r, sizeof r);
    fmt_count(L->res.n, c, sizeof c);
    fmt_time((double)L->res.n / L->rate, t, sizeof t);
    snprintf(a, 64, "%s at %s, %s", c, r, t);
    b[0] = 0;
    if (L->dec.proto != LA_DEC_OFF) snprintf(b, 64, "%u decoded", (unsigned)L->items.total);
}

/* analyzer and status lines, wrapped to the panel */
static void draw_status(las_t *L)
{
    fb_t *f = &L->u.fb;
    int y = L->sy + 4, y1 = L->sy1;
    const char *txt[2] = { L->dev[0] ? L->dev : "No logic analyzer on the front USB port", L->status };
    uint32_t cols[2] = { L->dev[0] ? C_DIM : C_WARN, L->status_col ? L->status_col : C_TEXT };
    int per = (PANEL_W - 16) / FONT_W;
    /* with a decoder's rows above there is not always room for both: the status first, then */
    int first = (int)(strlen(txt[0]) / per + strlen(txt[1]) / per + 3) * (FONT_H + 2) > y1 - y;
    for (int t = 0; t < 2; t++) {
        const char *p = txt[t ^ first];
        while (*p && y < y1 - FONT_H) {
            int len = (int)strlen(p), k = len > per ? per : len;
            if (len > per) { int b = k; while (b > per / 2 && p[b] != ' ') b--; if (p[b] == ' ') k = b; }
            char line[64];
            snprintf(line, sizeof line, "%.*s", k, p);
            fb_text(f, 8, y, line, cols[t ^ first], 1);
            y += FONT_H + 2;
            p += k;
            while (*p == ' ') p++;
        }
    }
    if (L->buf) {
        char info[2][64];
        what_captured(L, info[0], info[1]);
        for (int i = 0; i < 2 && y < y1 - FONT_H; i++, y += FONT_H + 2) fb_text(f, 8, y, info[i], C_DIM, 1);
    }
}

/* the wide view's status, in the title bar: what was behind it is kept, for the next one */
#define WS_X 246
#define WS_Y 10
#define WS_W 430
#define WS_H 28
static uint32_t ws_back[WS_W * WS_H];

static void wide_status(las_t *L, const char *s, int again)
{
    fb_t *f = &L->u.fb;
    if (f->w < WS_X + WS_W || f->h < WS_Y + WS_H) return;
    for (int y = 0; y < WS_H; y++) {
        uint32_t *p = f->back + (size_t)(WS_Y + y) * f->w + WS_X;
        if (again) memcpy(p, ws_back + y * WS_W, WS_W * 4); else memcpy(ws_back + y * WS_W, p, WS_W * 4);
    }
    char one[100];
    int face = fb_atext_w(DFACE_UI15, s) > 420 ? DFACE_UI12 : DFACE_UI15;
    snprintf(one, sizeof one, "%.99s", s);
    while (strlen(one) > 4 && fb_atext_w(face, one) > 420) one[strlen(one) - 1] = 0;
    fb_atext(f, face, WS_X, 29, one, ui_readable(L->status[0] && L->status_col ? L->status_col : C_DIM, ui_theme()->c[TC_SCREEN]));
}

/* While samples come the USB port must be read again soon, and the whole
 * screen takes long to draw: then only the status, on the screen that draw()
 * has made before. */
static void draw_busy(las_t *L)
{
    fb_t *f = &L->u.fb;
    if (L->wide) {
        wide_status(L, L->status, 1);
        fb_flush_part(f, WS_X, WS_Y, WS_W, WS_H);
        return;
    }
    fb_fill(f, 0, L->sy, PANEL_W, L->sy1 - L->sy, C_PANEL);
    draw_status(L);
    fb_flush_part(f, 0, L->sy, PANEL_W, L->sy1 - L->sy);
}

static void draw(las_t *L)
{
    ui_t *u = &L->u;
    fb_t *f = &u->fb;
    ui_frame(u, "Logic Analyzer", ui_has_panel(u)
             ? L->wide ? "V0, H-POS, LEVEL: move   T/DIV: zoom, push: all   RUN: capture   F6: settings   MENU: exit"
                       : "V0: select  H-POS: change  V0 push: OK  T/DIV: zoom  LEVEL: move  RUN: capture  F6: wide  MENU: exit"
             : "UP/DOWN: select  LEFT/RIGHT: change  OK: run  PgUp/PgDn: move  BACK: exit");
    int y0 = ui_body_y(u) - 8, y1 = f->h - FONT_H - 16, xr = f->w - KEYS_W - 12;
    draw_keys(L);
    if (L->wide) {                               /* the status goes into the title bar */
        char info[2][64], cap[140];
        const char *s = L->status[0] ? L->status : L->dev[0] ? L->dev : "No logic analyzer on the front USB port";
        if (L->buf && !L->status[0]) {
            what_captured(L, info[0], info[1]);
            snprintf(cap, sizeof cap, "%s%s%s", info[0], info[1][0] ? ", " : "", info[1]);
            s = cap;
        }
        wide_status(L, s, 0);
        draw_traces(L, 8, y0, xr, y1);
        fb_flush(f);
        return;
    }
    fb_fill(f, 0, y0 - 4, PANEL_W, y1 - y0 + 4, C_PANEL);
    int id[16], n = items(L, id);
    int y = y0, rh = n > 13 ? FONT_H + 2 : ROW_H;    /* a decoder's rows need the room */
    for (int i = 0; i < n; i++, y += rh) {
        const char *label = "";
        char v[48];
        item_text(L, id[i], &label, v, sizeof v);
        int s = i == L->sel;
        if (s) fb_fill(f, 2, y - (rh - FONT_H + 1) / 2, PANEL_W - 4, rh, C_SEL_BG);
        fb_text(f, 8, y, label, s ? C_SEL_FG : C_TEXT, 1);
        int adj = id[i] != I_RUN && id[i] != I_SAVE && id[i] != I_SPEED && id[i] != I_EXIT;
        if (id[i] == I_RUN) input_spot_key(&u->in, 0, y - 3, PANEL_W, rh, K_OTHER, PK_RUN);    /* (also ends a capture) */
        else input_spot(&u->in, 0, y - 3, PANEL_W, rh, 1 + i);
        if (adj) {
            int vw = ((int)strlen(v) + 4) * FONT_W;
            input_spot(&u->in, PANEL_W - vw, y - 3, vw / 2, rh, 100 + i);
            input_spot(&u->in, PANEL_W - vw + vw / 2, y - 3, vw - vw / 2, rh, 200 + i);
        }
        char vb[56];
        snprintf(vb, sizeof vb, adj && s ? "<%s>" : "%s", v);
        fb_text(f, PANEL_W - 8 - (int)strlen(vb) * FONT_W, y, vb, s ? C_SEL_FG : C_CYAN, 1);
    }
    L->sy = y + 4;
    L->sy1 = y1;
    draw_status(L);
    draw_traces(L, PANEL_W + 10, y0, xr, y1);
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
    char m[120], r[16];
    double rate = L->testing ? L->testing : la_rates[L->rate_i], pre = !L->testing && L->trig_i ? (double)L->want * L->pre / 100 : 0;
    double t = now_s();
    if (phase == LA_PH_CAPTURE) {                /* from the beginning: samples were lost, once more ("If too slow") */
        if (got < L->got) L->tryn++;
        L->got = got;
    }
    if (t - L->told > 0.45 || phase == LA_PH_FIRMWARE) {
        L->told = t;
        if (phase == LA_PH_FIRMWARE) snprintf(m, sizeof m, "Loading the analyzer's firmware...");
        else if (phase == LA_PH_MEMORY) snprintf(m, sizeof m, "Making room for the samples...");
        else if (L->testing) {
            fmt_rate(L->testing, r, sizeof r);
            snprintf(m, sizeof m, "Speed test: %s, %d %%, %.0f s left%s. MENU: cancel", r, (int)(100.0 * (double)got / rate / L->test_secs),
                     ceil(L->test_secs - (double)got / rate), L->test_note);
        }
        else if (phase == LA_PH_WAIT && (double)got < pre)           /* a trigger does not count before they are there */
            snprintf(m, sizeof m, "Samples before the trigger: %d %%, %.0f s left. MENU: cancel",
                     (int)(100.0 * (double)got / pre), ceil((pre - (double)got) / rate));
        else if (phase == LA_PH_WAIT) snprintf(m, sizeof m, "Waiting for the trigger, %.1f s so far. MENU: cancel",
                                              ((double)got - pre) / rate);
        else {
            char n[48] = "";
            if (L->tryn > 1) snprintf(n, sizeof n, " again (%d of %d)", L->tryn, L->again + 1);
            snprintf(m, sizeof m, "Capturing%s: %d %%, %.0f s left. RUN/STOP: that is enough, MENU: cancel", n,
                     (int)(100.0 * (double)got / L->want), ceil((L->want - (double)got) / rate));
        }
        set_status(L, C_WARN, "%s", m);
        draw_busy(L);
    }
    int raw = 0, k = input_wait(&L->u.in, 0, &raw);
    if (k == K_OTHER && !L->testing && (raw == PK_RUN || raw == PK_SINGLE) && ui_has_panel(&L->u)) return LA_ENOUGH;
    return k == K_BACK || g_stop;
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
            set_status(L, C_OK, "%s.%s", km, la_plugged() == LA_KINGST ? "" : " Now plug in the Kingst analyzer");
        else if (km[0]) set_status(L, C_WARN, "%s", km);
    }
    was = now;
    /* said once for each time it is plugged in, not only after Capture */
    static int said;
    int need = la_plugged() == LA_KINGST && la_kingst_missing();
    if (need && !said && !km[0])
        set_status(L, C_WARN, "%s", "Needs Kingst's own files, once: put KingstVIS for Linux on a USB stick "
                   "and plug that in here instead of the analyzer");
    said = need;
}

static void forget(las_t *L)
{
    free(L->buf);
    L->buf = NULL;
    lav_sum_free(&L->sum);
    L->items.n = L->items.total = 0;
    L->nann = 0;
    L->ann_a = 1; L->ann_e = 0;
}

/* memory for *n samples. The last capture stays until the new one is there, if both fit */
static uint8_t *take_buffer(las_t *L, uint32_t *n)
{
    uint8_t *buf = *n <= la_room(0) ? malloc(*n) : NULL;
    if (!buf && L->buf) {
        forget(L);
        if (!samp_opts[L->samp_i]) L->want = *n = buffer_len(L);
        buf = *n <= la_room(0) + 100000 ? malloc(*n) : NULL;
    }
    if (!buf) set_status(L, C_ERR, "%s", "Not enough free memory for this many samples");
    return buf;
}

/* why samples were lost, and what helps */
static const char *too_slow(const la_res_t *r)
{
    return r->late ? "The scope was busy too long: a smaller Buffer or a lower Rate helps" :
                     "USB is too slow for this Rate: Speed Test finds one that works";
}

static void speed_tell(void *ctx, uint32_t rate, double secs)
{
    las_t *L = ctx;
    char a[16];
    if (L->testing) { fmt_rate(L->testing, a, sizeof a); snprintf(L->test_note, sizeof L->test_note, " (%s: too fast)", a); }
    L->testing = rate;
    L->test_secs = secs;
    L->told = 0;
}

/* the highest rate that loses nothing for as long as the Buffer lasts, 20 s at most; it becomes the Rate */
static void speed_test(las_t *L)
{
    scan(L);
    if (!L->dev[0]) { set_status(L, C_WARN, "%s", "Speed Test needs a logic analyzer on the front USB port"); return; }
    uint32_t n = L->want = buffer_len(L);
    uint8_t *buf = take_buffer(L, &n);
    if (!buf) return;
    la_speed_t s;
    char err[160] = "", a[16], b[16], t[16];
    L->busy = 1;
    L->test_note[0] = 0;
    L->testing = 0;
    set_status(L, C_WARN, "%s", "Speed test...");
    draw(L);
    int rc = la_speed(buf, n, 20, &s, speed_tell, progress, L, err, sizeof err);
    L->busy = 0;
    L->testing = 0;
    free(buf);
    scan(L);
    if (rc) {
        if (err[0] >= 'a' && err[0] <= 'z') err[0] -= 'a' - 'A';
        set_status(L, strcmp(err, "Cancelled") ? C_ERR : C_WARN, "Speed test: %s", err);
        return;
    }
    if (!s.ok) { set_status(L, C_ERR, "%s", "Speed test: samples were lost at every rate. Try a smaller Buffer, and the analyzer without a hub"); return; }
    for (int i = 0; i < la_nrates; i++) if (la_rates[i] == s.ok) L->rate_i = i;
    fmt_rate(s.ok, a, sizeof a);
    fmt_time(s.secs, t, sizeof t);
    b[0] = 0;
    if (s.bad) fmt_rate(s.bad, b, sizeof b);
    save_conf(L);
    set_status(L, C_OK, "Rate is now %s: nothing lost in %s%s%s%s%s", a, t, b[0] ? ", but at " : "", b, b[0] ? " samples were" : "",
               s.used > s.held / 2 ? ". It was close: one lower is safer" : "");
}

static void capture(las_t *L)
{
    la_cfg_t c = { .rate = la_rates[L->rate_i], .samples = buffer_len(L), .pre_pct = L->pre, .timeout_s = 0 };
    L->want = c.samples;
    scan(L);
    if (!L->dev[0]) {
        const char *h = la_hint();
        set_status(L, C_WARN, "%s", h ? h : "Supported: FX2 analyzers with fx2lafw (8 channel \"Saleae Logic\" and USBee AX clones, "
                   "FX2 boards); Kingst LA1010, Sipeed SLogic8 U2 (experimental)");
        return;
    }
    if (L->trig_i) {
        uint8_t b = (uint8_t)(1u << ((L->trig_i - 1) / 2));
        if ((L->trig_i - 1) % 2) c.trig.fall = b; else c.trig.rise = b;
    }
    uint8_t *buf = take_buffer(L, &c.samples);
    if (!buf) return;
    char err[160];
    la_res_t r;
    L->busy = 1;
    L->told = 0;
    L->got = 0;
    L->tryn = 1;
    set_status(L, C_WARN, "%s", "Starting...");
    draw(L);                                     /* all of it once; progress() writes the status only */
    int rc = la_capture_again(&c, buf, &r, progress, L, err, sizeof err), cut = rc < 0 && r.stopped && r.n > 1000;
    L->busy = 0;
    klog("la screen: %.0f of %.0f ms reserve used, %d tries%s", r.used_ms, r.held_ms, r.tries, rc < 0 && r.stopped ? ", samples lost" : "");
    scan(L);
    if (rc && !cut) {
        free(buf);
        if (err[0] >= 'a' && err[0] <= 'z') err[0] -= 'a' - 'A';
        if (r.stopped) snprintf(err, sizeof err, "%s", too_slow(&r));
        set_status(L, rc > 0 || !strcmp(err, "Cancelled") ? C_WARN : C_ERR, "%s%s", err,
                   L->buf ? ". The last capture is kept." : "");
        return;
    }
    /* looked at closely before: the same stretch of time again, as far from
     * the trigger */
    double span = L->zoom > 1 && L->rate ? L->seen_n / L->zoom / L->rate : 0;
    double from = span > 0 ? (L->pos - L->seen_trig) / L->rate : 0;
    forget(L);
    L->buf = buf;
    L->res = r;
    L->rate = r.rate ? r.rate : c.rate;
    L->seen_n = r.n;
    L->seen_trig = r.triggered ? r.trig : 0;
    L->zoom = span > 0 ? r.n / (span * L->rate) : 1;
    L->pos = span > 0 ? L->seen_trig + from * L->rate : 0;
    if (lav_sum_make(&L->sum, L->buf, r.n)) memset(&L->sum, 0, sizeof L->sum);   /* (slower without it) */
    clamp_view(L);
    if (cut) {                                   /* what came before the analyzer stopped is worth a look */
        char t[16];
        fmt_time((double)r.n / L->rate, t, sizeof t);
        set_status(L, C_WARN, r.gap ? "Samples are missing after the first %s. %s" : "The analyzer stopped after %s. %s", t, too_slow(&r));
    } else if (r.rate && r.rate != c.rate) {
        char a[16], b[16];
        fmt_rate(c.rate, a, sizeof a);
        fmt_rate(r.rate, b, sizeof b);
        set_status(L, C_OK, "Captured%s at %s: %s is not possible on this analyzer",
                   r.triggered ? " (triggered)" : "", b, a);
    } else if (r.tries > 1) set_status(L, C_OK, "Captured, whole at try %d", r.tries);
    else set_status(L, C_OK, "%s", r.triggered ? "Captured (triggered)" : "Captured");
    redecode(L);
    klog("la screen: %u samples at %u Hz", (unsigned)r.n, (unsigned)L->rate);
}

static las_t *saving;
static int save_tell(int percent)
{
    char was[sizeof saving->status];
    snprintf(was, sizeof was, "%s", saving->status);
    set_status(saving, C_WARN, "%s %d %%. MENU: stop", was, percent);
    draw(saving);
    int stop = input_wait(&saving->u.in, 0, NULL) == K_BACK || g_stop;
    set_status(saving, C_WARN, "%s", was);
    return stop;
}

static void save_usb(las_t *L)
{
    char path[96], err[160];
    if (!L->buf) { set_status(L, C_WARN, "%s", "Nothing to save: capture first"); return; }
    if (la_usb_name(path, sizeof path)) { set_status(L, C_ERR, "%s", "No USB stick (or no free name on it)"); return; }
    set_status(L, C_WARN, "Saving %s ...", path + strlen(USB_ROOT) + 1);
    draw(L);
    saving = L; la_save_tell = save_tell;
    int bad = la_save(path, L->buf, &L->res, L->rate, err, sizeof err);
    la_save_tell = NULL;
    if (bad) {
        if (err[0] >= 'a' && err[0] <= 'z') err[0] -= 'a' - 'A';
        set_status(L, C_ERR, "%s", err);
    } else set_status(L, C_OK, "Saved %s (sigrok / PulseView)", path + strlen(USB_ROOT) + 1);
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
    input_mouse(&u->in);
    u->in.rep_lo = PK_F1; u->in.rep_hi = PK_F2;
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    ui_frame(u, "Logic Analyzer", NULL);
    fb_text(&u->fb, 20, ui_body_y(u), "release the key...", C_DIM, ui_scale(u));
    fb_flush(&u->fb);
    input_settle(&u->in, 15000);
    klog("la screen opened");
    scan(&L);
    set_status(&L, C_DIM, "%s", "Speed Test finds the highest Rate this analyzer works with here");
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
        if (k == K_PTR) { clicked(&L, id, n); continue; }
        if (k == K_OTHER && panel) {
            int same = u->in.held ? u->in.reps : 0;              /* F1 or F2 held: faster after a while */
            switch (raw) {
            case PK_RUN: case PK_SINGLE: capture(&L); break;
            case PK_TBASE_UP: zoom_by(&L, 2.0); break;
            case PK_TBASE_DN: zoom_by(&L, 0.5); break;
            case PK_TBASE: all_or_back(&L); break;
            case PK_LEVEL_UP: move_by(&L, 0.1); break;
            case PK_LEVEL_DN: move_by(&L, -0.1); break;
            case PK_F1: move_by(&L, same > 12 ? -1 : -0.5); break;
            case PK_F2: move_by(&L, same > 12 ? 1 : 0.5); break;
            case PK_F3: jump(&L, -1); break;
            case PK_F4: jump(&L, 1); break;
            case PK_F5: case PK_LEVEL: to_trigger(&L); break;
            case PK_F6: L.wide = !L.wide; break;
            }
            continue;
        }
        if (k == K_OTHER) {                                      /* a USB keyboard */
            if (raw == KEY_PAGEUP) move_by(&L, -0.5);
            else if (raw == KEY_PAGEDOWN) move_by(&L, 0.5);
            else if (raw == KEY_HOME) to_trigger(&L);
            continue;
        }
        if (L.wide && k != K_BACK) {                             /* no settings there: every knob moves */
            if (k == K_OK) L.wide = 0;
            else move_by(&L, k == K_LEFT || k == K_UP ? -0.1 : 0.1);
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
            else if (id[L.sel] == I_SPEED) speed_test(&L);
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
    forget(&L);
    lav_dec_free(&L.items);
    free(L.ann);
    klog("la screen closed");
    phoenix_start();
    la_unlock();
    if (lanes) { fflush(stdout); lanes_start(); }
    return 0;
}
