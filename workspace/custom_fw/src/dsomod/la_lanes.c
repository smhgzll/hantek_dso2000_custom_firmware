/* dsomod la lanes: the FX2 analyzer's D0..D7 in phoenix's wave area, beside
 * CH1 and CH2, while phoenix keeps running.
 *
 *   dsomod la lanes 1|on           start (a background process)
 *   dsomod la lanes 0|off          stop
 *   dsomod la lanes status         what it shows
 *   dsomod la lanes set KEY VALUE  mask 0..ff | height 12..50 | place bottom|top |
 *                                  rate 20k..24M (the highest it may use) |
 *                                  trigger screen|none|TRIGGER (as la capture -t) |
 *                                  sync off|ext | ext_offset NS
 *   dsomod la lanes run            the background process itself
 *
 * The process captures again and again, each capture as long as the wave
 * area is wide at phoenix's time base, and writes per column of the wave
 * area which levels each channel had (lanes.h, /tmp/dsomod-lanes);
 * nograb.so (pla.c) draws them into phoenix's frame and tells this process
 * the time base, the horizontal position and the plot's size.
 *
 * The analyzer and the scope share no clock and no trigger: the lanes show
 * the same time scale, with the analyzer's own trigger (the Logic Analyzer
 * screen's Trigger, or "set trigger") where phoenix's trigger is, but
 * they are not time-aligned with CH1/CH2, and the screen says so. Without an
 * analyzer trigger, or when it does not come within auto time, a capture
 * is shown anyway (auto), and the status line says "auto". With a wire from
 * the analyzer's PA1 to the scope's EXT input, "set sync ext" aligns them
 * (EXT sync below).
 *
 * Settings in /etc/dsomod/la.conf (shared with the Logic Analyzer screen,
 * whose Trigger and Decode the lanes use): LANES_MASK, LANES_H, LANES_PLACE,
 * LANES_RATE, LANES_TRIG. The analyzer is locked per capture (la_lock); the
 * web page's Logic tab and "dsomod la capture" make the lanes step aside
 * (lanes_yield below); the Logic Analyzer screen stops the lanes while it
 * is open.
 */
#include "dsomod.h"
#include "lanes.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LANES_LOCK   "/tmp/dsomod-lanes.lock"
#define LANES_STATE  "/tmp/dsomod-lanes.state"    /* SHOWN=0|1 (the menu item), PID= */
#define LANES_MAX_N  1000000                      /* samples a capture */
#define LANES_MIN_MS 200                          /* between two captures */
#define DEF_RATE     1000000

static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }

static double mono(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void nap(int ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
    while (nanosleep(&t, &t) && errno == EINTR && !g_stop) ;
}

/* ------------------------------------------------------------ state */

static void state_write(int shown, int pid)
{
    char b[64];
    int n = snprintf(b, sizeof b, "SHOWN=%d\nPID=%d\n", shown, pid);
    int fd = open(LANES_STATE ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (write(fd, b, (size_t)n) != n) { close(fd); unlink(LANES_STATE ".tmp"); return; }
    close(fd);
    rename(LANES_STATE ".tmp", LANES_STATE);
}

int lanes_running(void)
{
    int fd = open(LANES_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

static int state_pid(void)
{
    conf_t c = {0};
    if (conf_load(&c, LANES_STATE)) return 0;
    return (int)conf_int(&c, "PID", 0);
}

/* ------------------------------------------------------------ sharing the analyzer */
/* The lanes capture again and again and hold the analyzer most of the time.
 * Another program's la_lock() (the web page's Logic tab, "dsomod la
 * capture") asks them to step aside: it writes "PID UNTIL" (CLOCK_MONOTONIC
 * seconds) to LANES_PAUSE and waits; the lanes cancel the capture they are
 * in and capture nothing while that process lives and UNTIL has not come.
 * la_unlock() moves UNTIL to 3 s ahead, so a web page that captures again
 * and again keeps the analyzer. */
#define LANES_PAUSE "/tmp/dsomod-lanes.pause"

static void pause_write(int pid, double secs)
{
    char b[48];
    int n = snprintf(b, sizeof b, "%d %.1f\n", pid, mono() + secs);
    int fd = open(LANES_PAUSE ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (write(fd, b, (size_t)n) != n) { close(fd); unlink(LANES_PAUSE ".tmp"); return; }
    close(fd);
    rename(LANES_PAUSE ".tmp", LANES_PAUSE);
}

int lanes_paused(void)
{
    char b[48];
    int fd = open(LANES_PAUSE, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    if (r <= 0) return 0;
    b[r] = 0;
    int pid = 0;
    double until = 0;
    if (sscanf(b, "%d %lf", &pid, &until) != 2 || pid <= 1) return 0;
    if (kill(pid, 0) && errno == ESRCH) return 0;
    return mono() < until;
}

/* la_lock() found the analyzer held. 0: the lanes stepped aside and fd now
 * holds the lock; -1: someone else has it (or this is the lanes process) */
int lanes_yield(int fd)
{
    if (state_pid() == (int)getpid() || !lanes_running()) return -1;
    pause_write((int)getpid(), 3600);
    for (int i = 0; i < 40; i++) {               /* a capture is cancelled within ~0.3 s */
        nap(100);
        if (!lockf(fd, F_TLOCK, 0)) return 0;
    }
    pause_write((int)getpid(), 0);
    return -1;
}

void lanes_resume(void)
{
    pause_write((int)getpid(), 3);
}

/* ------------------------------------------------------------ the file */

static lanes_t *map_file(void)
{
    int fd = open(LANES_PATH, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || (st.st_size != (off_t)sizeof(lanes_t) && ftruncate(fd, sizeof(lanes_t)))) {
        close(fd);
        return NULL;
    }
    void *p = mmap(NULL, sizeof(lanes_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return NULL;
    lanes_t *m = p;
    if (m->magic != LANES_MAGIC || m->size != sizeof(lanes_t)) {
        memset(m, 0, sizeof *m);
        m->size = sizeof *m;
        __sync_synchronize();
        m->magic = LANES_MAGIC;
    }
    return m;
}

static int scope_copy(const lanes_t *m, lanes_scope_t *s)
{
    for (int i = 0; i < 5; i++) {
        uint32_t q = m->scope.seq;
        if (q & 1) { nap(2); continue; }
        __sync_synchronize();
        memcpy(s, (const void *)&m->scope, sizeof *s);
        __sync_synchronize();
        if (m->scope.seq == q) return 0;
    }
    return -1;
}

static void publish(lanes_t *m, lanes_la_t *w)
{
    uint32_t q = m->la.seq | 1;
    m->la.seq = q;
    __sync_synchronize();
    w->seq = q;
    w->alive = (uint32_t)mono();
    memcpy((void *)&m->la, w, sizeof *w);
    __sync_synchronize();
    m->la.seq = q + 1;
}

__attribute__((format(printf, 3, 4)))
static void status(lanes_la_t *w, int kind, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(w->status, sizeof w->status, fmt, ap);
    va_end(ap);
    w->status_kind = (uint8_t)kind;
}

/* ------------------------------------------------------------ settings */

typedef struct {
    int mask, lane_h, place;
    uint32_t rate_max;
    la_trig_t trig;
    int trig_set;
    la_dec_cfg_t dec;
    int sync;                                    /* 1: EXT sync (PA1 wired to EXT) */
    long ext_ns;                                 /* EXT sync: sample 0 this long after the edge */
} lcfg_t;

static void rate_name(uint32_t r, char *o, size_t n)
{
    if (r >= 1000000 && r % 1000000 == 0) snprintf(o, n, "%u MSa/s", (unsigned)(r / 1000000));
    else if (r >= 1000 && r % 1000 == 0) snprintf(o, n, "%u kSa/s", (unsigned)(r / 1000));
    else snprintf(o, n, "%u Sa/s", (unsigned)r);
}

static void load_cfg(lcfg_t *k)
{
    conf_t c = {0};
    conf_load(&c, LA_CONF);
    k->mask = (int)strtol(conf_get(&c, "LANES_MASK", "ff"), NULL, 16) & 0xff;
    if (!k->mask) k->mask = 0xff;
    k->lane_h = (int)conf_int(&c, "LANES_H", 20);
    if (k->lane_h < 12 || k->lane_h > 50) k->lane_h = 20;
    k->place = !strcmp(conf_get(&c, "LANES_PLACE", "bottom"), "top") ? LN_POS_TOP : LN_POS_BOTTOM;
    k->rate_max = (uint32_t)conf_int(&c, "LANES_RATE", DEF_RATE);
    if (!la_rate_ok(k->rate_max)) k->rate_max = DEF_RATE;
    memset(&k->trig, 0, sizeof k->trig);
    const char *t = conf_get(&c, "LANES_TRIG", "screen");
    if (!strcmp(t, "screen")) {                  /* the Logic Analyzer screen's Trigger */
        int ti = (int)conf_int(&c, "TRIGGER", 0);
        if (ti > 0 && ti <= 16) {
            uint8_t b = (uint8_t)(1u << ((ti - 1) / 2));
            if ((ti - 1) % 2) k->trig.fall = b; else k->trig.rise = b;
        }
    } else if (strcmp(t, "none")) {
        la_parse_trigger(t, &k->trig);
    }
    k->trig_set = (k->trig.lvl_mask | k->trig.rise | k->trig.fall | k->trig.edge) != 0;
    la_dec_from_conf(&c, &k->dec);
    k->sync = !strcmp(conf_get(&c, "LANES_SYNC", "off"), "ext");
    k->ext_ns = conf_int(&c, "LANES_EXT_NS", 0);
    if (k->ext_ns < -1000000 || k->ext_ns > 1000000) k->ext_ns = 0;
}

/* "D7\u2193", "D2\u2191 D3=1" */
static void trig_name(const la_trig_t *t, char *o, size_t n)
{
    size_t k = 0;
    o[0] = 0;
    for (int c = 0; c < 8 && k + 8 < n; c++) {
        uint8_t b = (uint8_t)(1u << c);
        const char *s = t->rise & b ? "\xe2\x86\x91" : t->fall & b ? "\xe2\x86\x93" : t->edge & b ? "\xe2\x86\x91\xe2\x86\x93" :
                        t->lvl_mask & b ? (t->lvl_val & b ? "=1" : "=0") : NULL;
        if (s) k += (size_t)snprintf(o + k, n - k, "%sD%d%s", k ? " " : "", c, s);
    }
}

/* ------------------------------------------------------------ capturing */

typedef struct {
    lanes_t *m;
    lanes_la_t *w;
    int64_t tb, pos;
    int w_px;
    double t_alive, t_pause;
} pctx_t;

/* while a capture runs: stay alive, give up when the time base moved or
 * another program wants the analyzer */
static int progress(void *ctx, int phase, uint64_t got)
{
    pctx_t *p = ctx;
    (void)got;
    lanes_scope_t s;
    if (g_stop) return 1;
    if (!scope_copy(p->m, &s) && (s.tb_ps != p->tb || s.pos_ps != p->pos || s.plot_w != p->w_px)) return 1;
    if (mono() - p->t_pause > 0.1) {
        p->t_pause = mono();
        if (lanes_paused()) return 1;
    }
    if (phase == LA_PH_FIRMWARE) {
        status(p->w, LN_INFO, "D0\xe2\x80\x93" "D7: loading the analyzer's firmware\xe2\x80\xa6");
        publish(p->m, p->w);
    } else if (mono() - p->t_alive > 0.5) {
        p->m->la.alive = (uint32_t)mono();
        p->t_alive = mono();
    }
    return 0;
}

static long lfloor(double v) { long i = (long)v; return i - (v < (double)i); }

/* samples -> columns: sample ti sits at column xt; spp samples a column */
static void columns(lanes_la_t *w, const uint8_t *b, long n, long ti, double xt, double spp, int ncol)
{
    w->x0 = -1; w->x1 = -1;
    for (int x = 0; x < ncol && x < LANES_COLS; x++) {
        double fa = ti + (x - xt) * spp, fb = fa + spp;
        long a = lfloor(fa) + (fa > lfloor(fa)), e = lfloor(fb) + (fb > lfloor(fb));
        uint8_t hi = 0, lo = 0;
        int any = 0;
        if (e <= a) {                       /* no sample starts here: the one before holds */
            long k = lfloor(fa);
            if (k >= 0 && k < n) { hi = b[k]; lo = (uint8_t)~b[k]; any = 1; }
        } else {
            if (a < 0) a = 0;
            if (e > n) e = n;
            for (long i = a; i < e; i++) { hi |= b[i]; lo |= (uint8_t)~b[i]; any = 1; }
        }
        w->hi[x] = hi; w->lo[x] = lo;
        if (any) { if (w->x0 < 0) w->x0 = (int16_t)x; w->x1 = (int16_t)(x + 1); }
    }
    if (w->x0 < 0) w->x0 = w->x1 = 0;
}

static void annotations(lanes_la_t *w, const lcfg_t *k, const uint8_t *b, uint32_t n, uint32_t rate,
                        long ti, double xt, double spp, int ncol)
{
    static la_ann_t *ann;
    w->nann = 0;
    w->bus = k->dec.proto != LA_DEC_OFF;
    if (!w->bus) return;
    if (!ann) ann = calloc(4000, sizeof *ann);
    if (!ann) return;
    char err[160];
    int na = la_decode(&k->dec, b, n, rate, ann, 4000, err, sizeof err);
    for (int i = 0; i < na && w->nann < LANES_ANN; i++) {
        double xa = xt + (ann[i].s - ti) / spp, xb = xt + (ann[i].e - ti) / spp;
        if (xb < 0 || xa >= ncol) continue;
        lanes_ann_t *a = &w->ann[w->nann++];
        a->x0 = (int16_t)(xa < 0 ? 0 : xa);
        a->x1 = (int16_t)(xb >= ncol ? ncol - 1 : xb);
        a->row = ann[i].row;
        a->kind = ann[i].kind;
        memcpy(a->text, ann[i].text, sizeof a->text);
    }
}

/* ------------------------------------------------------------ EXT sync */
/* The analyzer's PA1 is wired to the scope's EXT trigger input, and the
 * scope triggers on EXT falling in Normal mode. fx2lafw drives PA1 low
 * just before it starts sampling (its LED), so each capture's first sample
 * is the scope's next trigger. Captures stay shorter than 120 ms: PA1 goes
 * low again 125 ms into a capture (the LED blinks). In Normal mode phoenix
 * arms the FPGA again (scope.arms, pla.c) once it has read a capture; so
 * the first arm after the analyzer started follows the scope capture its
 * PA1 edge triggered, and pla.c draws the analyzer's capture only on
 * frames built from the scope capture read before that arm. */
#define EXT_MAX_S  0.12

/* until phoenix arms the FPGA again (arms other than a0) or t_end passes:
 * the arm count (a0: none came); -1: stop, or the time base or position
 * moved */
static long wait_arm(lanes_t *m, uint32_t a0, double t_end, const lanes_scope_t *ref)
{
    while (!g_stop) {
        lanes_scope_t s;
        if (!scope_copy(m, &s)) {
            if (s.tb_ps != ref->tb_ps || s.pos_ps != ref->pos_ps || s.plot_w != ref->plot_w) return -1;
        }
        uint32_t a = m->scope.arms;
        if (a != a0) return (long)a;
        if (mono() >= t_end) return (long)a0;
        m->la.alive = (uint32_t)mono();
        nap(20);
    }
    return -1;
}

static void period_name(uint32_t rate, char *o, size_t n)
{
    double t = 1.0 / rate;
    if (t >= 1e-3) snprintf(o, n, "%.3g ms", t * 1e3);
    else if (t >= 1e-6) snprintf(o, n, "%.3g \xc2\xb5s", t * 1e6);
    else snprintf(o, n, "%.3g ns", t * 1e9);
}

static int lanes_run(void)
{
    int lk = open(LANES_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) { fprintf(stderr, "lanes: already running\n"); return 1; }
    lanes_t *m = map_file();
    if (!m) { fprintf(stderr, "lanes: cannot make %s\n", LANES_PATH); return 1; }
    struct sigaction sa = { .sa_handler = on_sig };
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    state_write(1, (int)getpid());
    klog("la lanes: on");

    static lanes_la_t w;
    memset(&w, 0, sizeof w);
    w.ttl = 5;
    w.show = 1;
    uint8_t *buf = NULL;
    size_t bufn = 0;
    uint32_t rate_cap = 0;                     /* lowered after the analyzer stopped */
    int slow = 0, good = 0;                    /* captures read too slowly / good in a row */
    char rate_note[80];
    lcfg_t k;
    double t_cfg = 0;
    double tw = 5.0, settle = 0.2;             /* EXT sync: frame wait, pause between captures */

    while (!g_stop) {
        double t0 = mono();
        if (t0 - t_cfg > 1.0) { load_cfg(&k); t_cfg = t0; }
        w.mask = (uint8_t)k.mask; w.lane_h = (uint8_t)k.lane_h; w.place = (uint8_t)k.place;
        if (!k.sync) w.align = LN_UNALIGNED;
        lanes_scope_t s;
        if (scope_copy(m, &s) || !s.ok || (uint32_t)t0 - s.alive > 3 || s.tb_ps <= 0 || s.plot_w <= 0 ||
            s.plot_w > LANES_COLS || s.px_div <= 0) {
            status(&w, LN_INFO, "D0\xe2\x80\x93" "D7: waiting for the scope's time base");
            w.ncol = 0;
            publish(m, &w);
            nap(300);
            continue;
        }
        if (s.xy) {
            status(&w, LN_INFO, "D0\xe2\x80\x93" "D7: not in XY mode");
            w.ncol = 0;
            publish(m, &w);
            nap(500);
            continue;
        }
        /* the screen: plot_w columns, px_div a division, the trigger at xt */
        double tb = s.tb_ps * 1e-12, span = tb * s.plot_w / s.px_div;
        double xt = s.plot_w / 2.0 - (double)s.pos_ps / (double)s.tb_ps * s.px_div;
        /* EXT sync: the samples start at the trigger (plus the offset set),
         * so only the part of the screen right of it is captured */
        double x_s0 = k.sync ? xt + (double)k.ext_ns * 1000.0 / (double)s.tb_ps * s.px_div : xt;
        double cap_s = span;
        int kind = la_plugged();
        if (k.sync && kind > LA_FX2) {
            /* EXT sync needs fx2lafw's PA1 pulse; the others have none */
            status(&w, LN_WARN, "D0\xe2\x80\x93" "D7 \xc2\xb7 EXT sync needs an FX2 analyzer (its PA1), not this one");
            w.ncol = 0;
            publish(m, &w);
            nap(1000);
            continue;
        }
        if (k.sync) {
            cap_s = (s.plot_w - (x_s0 > 0 ? x_s0 : 0)) / s.px_div * tb;
            if (cap_s <= 0) {
                status(&w, LN_WARN, "D0\xe2\x80\x93" "D7 \xc2\xb7 EXT sync: move the trigger onto the screen");
                w.ncol = 0;
                publish(m, &w);
                nap(500);
                continue;
            }
            if (cap_s > EXT_MAX_S) cap_s = EXT_MAX_S;
        }
        uint32_t rmax = rate_cap && rate_cap < k.rate_max ? rate_cap : k.rate_max, rate = 0;
        for (int i = la_nrates - 1; i >= 0; i--)
            if (la_rates[i] <= rmax && la_rate_fits(kind, la_rates[i]) &&
                (la_rates[i] * cap_s <= LANES_MAX_N || i == 0)) { rate = la_rates[i]; break; }
        double spp = rate * tb / s.px_div;                     /* samples a column */
        double need = k.sync ? cap_s * rate + 2 : spp * s.plot_w + 2;
        uint32_t n = need > LANES_MAX_N ? LANES_MAX_N : need < 16 ? 16 : (uint32_t)need;
        double left = xt * spp;                                /* samples left of the trigger */
        uint32_t pre = k.sync || left <= 0 ? 0 : left >= n - 1 ? n - 1 : (uint32_t)left;
        if (bufn < n) {
            free(buf);
            buf = malloc(n);
            bufn = buf ? n : 0;
            if (!buf) { status(&w, LN_ERR, "D0\xe2\x80\x93" "D7: out of memory"); publish(m, &w); nap(1000); continue; }
        }
        if (lanes_paused() || la_lock() < 0) {
            status(&w, LN_WARN, "D0\xe2\x80\x93" "D7: paused, the web page or the console has the analyzer");
            w.ncol = 0;
            publish(m, &w);
            nap(250);
            continue;
        }
        la_cfg_t c = { .rate = rate, .samples = n, .trig = k.trig, .pre_samples = pre, .timeout_s = 0, .low = 1 };
        if (k.sync) memset(&c.trig, 0, sizeof c.trig);      /* the first sample is the trigger */
        else if (k.trig_set) {
            c.auto_ms = (int)(span * 3000);
            if (c.auto_ms < 300) c.auto_ms = 300;
            if (!pre) c.pre_samples = 0, c.pre_pct = 0;
        }
        pctx_t pc = { m, &w, s.tb_ps, s.pos_ps, s.plot_w, mono(), mono() };
        la_res_t r;
        char err[160] = "";
        uint32_t f0 = m->scope.arms;               /* EXT sync: phoenix's arms before the start */
        double t_start = mono();
        int rc = la_capture(&c, buf, &r, progress, &pc, err, sizeof err);
        la_unlock();
        if (g_stop) break;
        if (rc) {
            if (!strcmp(err, "cancelled")) continue;            /* the time base moved */
            if (r.stopped || strstr(err, "no samples from the analyzer")) {
                /* read too slowly twice in a row: one rate lower (for a
                 * while: after 20 good captures the next one up is tried) */
                good = 0;
                uint32_t lower = 0;
                for (int i = 0; i < la_nrates; i++) if (la_rates[i] < rate && la_rate_fits(kind, la_rates[i])) lower = la_rates[i];
                if (++slow >= 2 && lower) {
                    slow = 0;
                    char a[16], b[16];
                    rate_name(rate, a, sizeof a); rate_name(lower, b, sizeof b);
                    snprintf(rate_note, sizeof rate_note, "%s was too fast for the USB host: %s", a, b);
                    rate_cap = lower;
                    klog("la lanes: %s", rate_note);
                }
                if (lower) continue;
            }
            if (strstr(err, "no logic analyzer (")) status(&w, LN_ERR, "D0\xe2\x80\x93" "D7: no logic analyzer on the USB port");
            else status(&w, LN_ERR, "D0\xe2\x80\x93" "D7: %.68s", err);
            w.ncol = 0;
            publish(m, &w);
            nap(1000);
            continue;
        }
        if (r.rate && r.rate != rate) {          /* the analyzer took another rate: not drawn */
            rate_cap = r.rate;
            continue;
        }
        slow = 0;
        if (rate_cap && ++good >= 20) {          /* try one rate higher again */
            good = 0;
            for (int i = 0; i < la_nrates; i++) if (la_rates[i] > rate_cap) { rate_cap = la_rates[i]; break; }
            if (rate_cap >= k.rate_max) rate_cap = 0;
        }
        char rn[16], tt[40] = "";
        rate_name(rate, rn, sizeof rn);
        if (k.sync) {
            /* phoenix arms again after it has read the capture PA1 triggered */
            long fr = wait_arm(m, f0, t_start + tw, &s);
            if (fr < 0) continue;
            if (fr == (long)f0) {
                status(&w, LN_WARN, "D0\xe2\x80\x93" "D7: no scope trigger from PA1 (Trigger: EXT, falling, Normal)");
                publish(m, &w);
                fr = wait_arm(m, f0, mono() + tw, &s);           /* a late one is still this capture's */
                if (fr < 0) continue;
                if (fr == (long)f0) {
                    settle = settle * 1.5 > 2.0 ? 2.0 : settle * 1.5;   /* the scope was not armed yet? */
                    continue;
                }
            }
            if ((uint32_t)fr != f0 + 1) {
                status(&w, LN_WARN, "D0\xe2\x80\x93" "D7: the scope triggers without PA1 (Trigger Mode: Normal)");
                publish(m, &w);
                nap(500);
                continue;
            }
            double d = mono() - t_start;
            tw = 3 * d < 1.0 ? 1.0 : 3 * d > 10.0 ? 10.0 : 3 * d;
            double base = 0.1 + 2 * span < 0.2 ? 0.2 : 0.1 + 2 * span > 2.0 ? 2.0 : 0.1 + 2 * span;
            settle = settle * 0.8 < base ? base : settle * 0.8;
            columns(&w, buf, r.n, 0, x_s0, spp, s.plot_w);
            annotations(&w, &k, buf, r.n, rate, 0, x_s0, spp, s.plot_w);
            w.ncol = (int16_t)s.plot_w;
            w.tb_ps = s.tb_ps; w.pos_ps = s.pos_ps;
            w.trig_x = (int16_t)(xt >= 0 && xt < s.plot_w ? xt : -1);
            w.rate = rate; w.nsamp = r.n;
            w.capture++;
            w.align = LN_ALIGNED;
            w.align_ns = (int32_t)k.ext_ns;
            w.arms = (uint32_t)fr;
            char per[24];
            period_name(rate, per, sizeof per);
            status(&w, LN_OK, "D0\xe2\x80\x93" "D7 \xc2\xb7 %s \xc2\xb7 EXT sync: aligned \xc2\xb1%s + fx2lafw start delay",
                   rn, per);
            publish(m, &w);
            /* the scope waits for the next PA1 edge: an arm now came without one */
            long f2 = wait_arm(m, (uint32_t)fr, mono() + settle, &s);
            if (f2 >= 0 && f2 != fr) {
                status(&w, LN_WARN, "D0\xe2\x80\x93" "D7: the scope triggers without PA1 (Trigger Mode: Normal)");
                publish(m, &w);
            }
            continue;
        }
        long ti = r.triggered ? (long)r.trig : (long)pre;
        columns(&w, buf, r.n, ti, xt, spp, s.plot_w);
        annotations(&w, &k, buf, r.n, rate, ti, xt, spp, s.plot_w);
        w.ncol = (int16_t)s.plot_w;
        w.tb_ps = s.tb_ps; w.pos_ps = s.pos_ps;
        w.trig_x = (int16_t)(xt >= 0 && xt < s.plot_w ? xt : -1);
        w.rate = rate; w.nsamp = r.n;
        w.capture++;
        w.align = LN_UNALIGNED;
        if (k.trig_set) {
            char t[40];
            trig_name(&k.trig, t, sizeof t);
            snprintf(tt, sizeof tt, r.forced ? " \xc2\xb7 auto (no %s)" : " \xc2\xb7 %s", t);
        }
        status(&w, LN_WARN, "D0\xe2\x80\x93" "D7 \xc2\xb7 %s \xc2\xb7 not time-aligned with CH1/CH2%s", rn, tt);
        publish(m, &w);
        int ms = (int)((mono() - t0) * 1000);
        if (ms < LANES_MIN_MS) nap(LANES_MIN_MS - ms);
    }
    w.show = 0;
    status(&w, LN_INFO, "D0\xe2\x80\x93" "D7: off");
    publish(m, &w);
    free(buf);
    state_write(0, 0);
    klog("la lanes: off");
    return 0;
}

/* ------------------------------------------------------------ commands */

int lanes_start(void)
{
    if (lanes_running()) { printf("D0-D7 lanes are on\n"); return 0; }
    view_take(VIEW_LANES);
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { printf("D0-D7 lanes: cannot start\n"); return 1; }
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "la", "lanes", "run", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    for (int i = 0; i < 30 && !lanes_running(); i++) nap(50);
    if (!lanes_running()) { printf("D0-D7 lanes: did not start\n"); return 1; }
    printf("D0-D7 lanes on (not time-aligned with CH1/CH2)\n");
    return 0;
}

void lanes_close(void) { if (lanes_running()) lanes_stop(1); }

int lanes_stop(int quiet)
{
    if (!lanes_running()) {
        state_write(0, 0);
        if (!quiet) printf("D0-D7 lanes are off\n");
        return 0;
    }
    int pid = state_pid();
    if (pid > 1) kill(pid, SIGTERM);
    for (int i = 0; i < 30 && lanes_running(); i++) nap(50);
    if (lanes_running() && pid > 1) {
        kill(pid, SIGKILL);
        for (int i = 0; i < 20 && lanes_running(); i++) nap(50);
        lanes_t *m = map_file();                 /* it could not say so itself */
        if (m) { m->la.show = 0; munmap(m, sizeof *m); }
        state_write(0, 0);
    }
    if (lanes_running()) { if (!quiet) printf("D0-D7 lanes: did not stop\n"); return 1; }
    if (!quiet) printf("D0-D7 lanes off\n");
    return 0;
}

static int show_status(void)
{
    int on = lanes_running();
    printf("lanes: %s\n", on ? "on" : "off");
    int fd = open(LANES_PATH, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    lanes_t m;
    ssize_t r = read(fd, &m, sizeof m);
    close(fd);
    if (r != (ssize_t)sizeof m || m.magic != LANES_MAGIC) return 0;
    printf("scope: %s, time base %.9g s/div, position %.9g s, plot %dx%d, %u frames\n",
           m.scope.ok ? "found" : "not found", m.scope.tb_ps * 1e-12, m.scope.pos_ps * 1e-12,
           m.scope.plot_w, m.scope.plot_h, (unsigned)m.scope.frames);
    if (on || m.la.show) {
        printf("status: %.*s\n", (int)sizeof m.la.status, m.la.status);
        printf("captures: %u, last %u samples at %u Sa/s, columns %d..%d, trigger column %d, %d decoded\n",
               (unsigned)m.la.capture, (unsigned)m.la.nsamp, (unsigned)m.la.rate, m.la.x0, m.la.x1,
               m.la.trig_x, m.la.nann);
        if (m.la.align == LN_ALIGNED)
            printf("EXT sync: for the scope capture before arm %u (phoenix is at arm %u), offset %d ns\n",
                   (unsigned)m.la.arms, (unsigned)m.scope.arms, (int)m.la.align_ns);
    }
    return 0;
}

static int set_key(const char *key, const char *val)
{
    conf_t c = {0};
    conf_load(&c, LA_CONF);
    if (!strcmp(key, "mask")) {
        char *e;
        long v = strtol(val, &e, 16);
        if (*e || v < 1 || v > 0xff) { fprintf(stderr, "mask: 1..ff (bit c = Dc)\n"); return 2; }
        char b[8];
        snprintf(b, sizeof b, "%02lx", v);
        conf_set(&c, "LANES_MASK", b);
    } else if (!strcmp(key, "height")) {
        int v = atoi(val);
        if (v < 12 || v > 50) { fprintf(stderr, "height: 12..50 pixels a lane\n"); return 2; }
        conf_set_int(&c, "LANES_H", v);
    } else if (!strcmp(key, "place")) {
        if (strcmp(val, "bottom") && strcmp(val, "top")) { fprintf(stderr, "place: bottom|top\n"); return 2; }
        conf_set(&c, "LANES_PLACE", val);
    } else if (!strcmp(key, "rate")) {
        char *e;
        double v = strtod(val, &e);
        if (*e == 'k' || *e == 'K') v *= 1e3; else if (*e == 'M') v *= 1e6;
        if (!la_rate_ok((uint32_t)v)) { fprintf(stderr, "rate: 20k..24M, a divisor of 48 MHz or 30 MHz\n"); return 2; }
        conf_set_int(&c, "LANES_RATE", (long)v);
    } else if (!strcmp(key, "sync")) {
        if (strcmp(val, "off") && strcmp(val, "ext")) { fprintf(stderr, "sync: off | ext (PA1 wired to EXT)\n"); return 2; }
        conf_set(&c, "LANES_SYNC", val);
    } else if (!strcmp(key, "ext_offset")) {
        char *e;
        long v = strtol(val, &e, 10);
        if (*e || v < -1000000 || v > 1000000) { fprintf(stderr, "ext_offset: -1000000..1000000 ns\n"); return 2; }
        conf_set_int(&c, "LANES_EXT_NS", v);
    } else if (!strcmp(key, "trigger")) {
        la_trig_t t;
        if (strcmp(val, "screen") && strcmp(val, "none") && la_parse_trigger(val, &t)) {
            fprintf(stderr, "trigger: screen | none | e.g. 2f or 2f,3=1\n");
            return 2;
        }
        conf_set(&c, "LANES_TRIG", val);
    } else {
        fprintf(stderr, "keys: mask, height, place, rate, trigger, sync, ext_offset\n");
        return 2;
    }
    if (conf_save(&c, LA_CONF, "# dsomod la screen settings (Decode > Logic Analyzer)\n")) {
        printf("cannot save %s\n", LA_CONF);
        return 1;
    }
    printf("lanes: %s = %s%s\n", key, val, lanes_running() ? " (in about a second)" : "");
    return 0;
}

int cmd_la_lanes(int argc, char **argv)
{
    /* argv[0] == "lanes" */
    const char *a = argc > 1 ? argv[1] : "status";
    if (!strcmp(a, "1") || !strcmp(a, "on")) return lanes_start();
    if (!strcmp(a, "0") || !strcmp(a, "off")) return lanes_stop(0);
    if (!strcmp(a, "status")) return show_status();
    if (!strcmp(a, "run")) return lanes_run();
    if (!strcmp(a, "set") && argc > 3) return set_key(argv[2], argv[3]);
    fprintf(stderr, "usage: dsomod la lanes 1|0|status | set mask|height|place|rate|trigger|sync|ext_offset VALUE\n");
    return 2;
}
