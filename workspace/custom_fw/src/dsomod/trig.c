/* trig.c - trigger additions (docs/TRIGGER.md)
 *
 *   dsomod trig pattern [1|2 CODE]   the pattern trigger's code of a channel:
 *                                    X (any), H, L, R (rising edge), F
 *                                    (falling edge), D (either edge)
 *   dsomod trig qualify zin|zout|m5|m20|off   a qualified capture (below)
 *   dsomod trig qualify run MODE     the same in the foreground
 *   dsomod trig vdiv [stock|band|volts]   the edge level when the V/div
 *                                    changes (nograb.so ptrig.c, below)
 *   dsomod trig sens [normal|high|low|auto]    the band around the edge level
 *   dsomod trig autolevel [on|off]   the level goes to the signal's middle
 *                                    when nothing triggers (both: ptrig.c)
 *   dsomod trig status
 *   dsomod trig menu-pattern 1|2 CODE, dsomod trig menu-qualify MODE
 *                                    what the native menu items run
 *
 * Pattern codes. phoenix's Trigger > Pattern menu offers 0 and 1 per
 * channel, but its :TRIGger:PATTern:PATTern command takes all six codes of
 * the FPGA's 3-bit field, and phoenix writes them to the FPGA (register 0x1c,
 * 3 bits per channel; seen in the emulator's FPGA log) and its Pattern item
 * draws them. Whether the FPGA's pattern trigger acts on R, F and D is not
 * known: phoenix hides them, and they were never tried on a scope.
 *
 * Qualified capture (software): the scope captures with the trigger as set
 * (sweep Normal), dsomod tests the capture and keeps it only if it passes;
 * otherwise it captures again. It stops at the first capture that passes and
 * leaves the scope stopped on it. Tests:
 *   zin   the trace of the cursors' source enters the box of phoenix's
 *         manual cursors (AX..BX in time, AY..BY in volts), where they
 *         are drawn on the screen (instr.h: phoenix's readout of the X
 *         cursors has the other sign)
 *   zout  it does not enter the box
 *   m5, m20  one of the measurements on the screen (Measure > Type) is more
 *         than 5 % / 20 % away from its value in the first capture
 * Each try is a Single press, a wait for phoenix to stop and the test (the
 * zone tests read the whole record, as Quick Fetch does); the scope does not
 * capture meanwhile. Dead time: about a second per try (docs/TRIGGER.md).
 * /tmp/dsomod-qual.state: SHOWN (the item), PID, TRIES, FOUND, MSG.
 *
 * On V/div (VDIV= in /etc/dsomod/trigger.conf, Trigger > Edge > On V/div):
 * what nograb.so's ptrig.c does when the source channel's V/div changes.
 * band (default): the band around the level is written for the new step,
 * as phoenix's level knob would; volts: also, on the V/div knob, the level
 * asked for is remembered, so a level phoenix had to keep on the screen at
 * one step comes back at the next; stock: nothing. ptrig.c reads the file
 * at each change, so it applies at once.
 *
 * Sensitivity (SENS=) and Auto Level (AUTOLEVEL=): the same file, read by
 * ptrig.c once a second.
 *
 * Menu commands do no SCPI (they run on phoenix's UI thread): they write the
 * state file and start a detached dsomod for the rest.
 */
#include "instr.h"
#include "overlay.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <unistd.h>

#define PAT_STATE  "/tmp/dsomod-pattern.state"
#define QUAL_STATE "/tmp/dsomod-qual.state"
#define QUAL_LOCK  "/tmp/dsomod-qual.lock"
#define TRIG_CONF  "/etc/dsomod/trigger.conf"
#define QUAL_MAX_PTS 40000               /* the zone tests read the record */

static const char PAT_CODES[] = "XHLRFD";
static const char *const PAT_NAME[] = { "any", "high", "low", "rising edge", "falling edge", "either edge" };

static volatile sig_atomic_t g_stop;
static void on_stop(int s) { (void)s; g_stop = 1; }

/* ------------------------------------------------------------- pattern */
static int pat_index(const char *v)
{
    if (!v || !v[0] || v[1]) return -1;
    const char *p = strchr(PAT_CODES, toupper((unsigned char)v[0]));
    return p && *p ? (int)(p - PAT_CODES) : -1;
}

/* phoenix's codes of CH1 and CH2 ("H,R") */
static int pat_get(char codes[2])
{
    char a[32];
    if (ins_ask(":TRIGger:PATTern:PATTern?", a, sizeof a)) return -1;
    char *c = strchr(a, ',');
    if (!c || pat_index((char[]){ a[0], 0 }) < 0 || pat_index((char[]){ c[1], 0 }) < 0) return -1;
    codes[0] = a[0];
    codes[1] = c[1];
    return 0;
}

static void pat_state(const char codes[2])
{
    ins_state(PAT_STATE, "# dsomod trig pattern (trig.c)\nPAT1=%c\nPAT2=%c\n", codes[0], codes[1]);
}

/* set channel ch (0, 1) to code; 0 ok. The answer is read back. */
static int pat_set(int ch, char code, char out[2], char *err, size_t en)
{
    char c[2];
    if (pat_get(c)) { snprintf(err, en, "phoenix does not answer"); return -1; }
    c[ch] = code;
    if (ins_set(":TRIGger:PATTern:PATTern %c,%c", c[0], c[1])) { snprintf(err, en, "phoenix does not answer"); return -1; }
    if (pat_get(out)) { snprintf(err, en, "phoenix does not answer"); return -1; }
    pat_state(out);
    if (out[ch] != code) { snprintf(err, en, "phoenix kept CH%d %c", ch + 1, out[ch]); return -1; }
    return 0;
}

static int pattern_cmd(int argc, char **argv)
{
    char c[2], err[80];
    if (argc < 4) {
        if (pat_get(c)) { fprintf(stderr, "trig pattern: phoenix does not answer\n"); return 1; }
        pat_state(c);
        printf("CH1 %c (%s), CH2 %c (%s)\n", c[0], PAT_NAME[pat_index((char[]){ c[0], 0 })],
               c[1], PAT_NAME[pat_index((char[]){ c[1], 0 })]);
        return 0;
    }
    int ch = atoi(argv[2]) - 1, k = pat_index(argv[3]);
    int bg = argc > 4 && !strcmp(argv[4], "--bg");
    if ((ch != 0 && ch != 1) || k < 0) { fprintf(stderr, "usage: dsomod trig pattern 1|2 X|H|L|R|F|D\n"); return 2; }
    if (pat_set(ch, PAT_CODES[k], c, err, sizeof err)) {
        if (bg) { char m[120]; snprintf(m, sizeof m, "Pattern: %s", err); toast_post(m); }
        else fprintf(stderr, "trig pattern: %s\n", err);
        return 1;
    }
    if (!bg) printf("CH1 %c, CH2 %c\n", c[0], c[1]);
    return 0;
}

/* Trigger > Pattern > CH1 Code / CH2 Code: "?" is the "--" choice (not
 * known yet: the item shows what dsomod last set or read) */
static int menu_pattern(const char *chs, const char *v)
{
    int ch = chs ? atoi(chs) - 1 : -1, k = pat_index(v);
    conf_t s = {0};
    conf_load(&s, PAT_STATE);
    char c[2] = { conf_get(&s, "PAT1", "?")[0], conf_get(&s, "PAT2", "?")[0] };
    if (ch != 0 && ch != 1) { puts("usage: dsomod trig menu-pattern 1|2 CODE"); return 2; }
    if (k < 0) {
        /* "--": read phoenix's codes in the background, so the items show them */
        const char *const a[] = { "dsomod", "trig", "pattern", (char *)NULL };
        ins_detach(a);
        puts("Pattern: reading phoenix's codes");
        return 0;
    }
    c[ch] = PAT_CODES[k];
    pat_state(c);
    char n[4] = { (char)('1' + ch), 0 }, code[2] = { PAT_CODES[k], 0 };
    const char *const a[] = { "dsomod", "trig", "pattern", n, code, "--bg", (char *)NULL };
    if (ins_detach(a)) { puts("Pattern: cannot start dsomod"); return 1; }
    printf("Pattern CH%d: %c (%s)\n", ch + 1, PAT_CODES[k], PAT_NAME[k]);
    return 0;
}

/* ------------------------------------------------------------- qualify */
typedef struct { const char *id, *label; } qmode_t;
static const qmode_t QMODES[] = {
    { "zin",  "zone in" }, { "zout", "zone out" }, { "m5", "meas 5%" }, { "m20", "meas 20%" },
};

static const qmode_t *qmode(const char *v)
{
    for (size_t i = 0; v && i < sizeof QMODES / sizeof QMODES[0]; i++)
        if (!strcmp(v, QMODES[i].id)) return &QMODES[i];
    return NULL;
}

int trig_busy(void)
{
    int fd = open(QUAL_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

typedef struct { char shown[8]; int pid, tries, found; char msg[96]; } qstate_t;

static void qstate_write(const qstate_t *q)
{
    ins_state(QUAL_STATE, "# dsomod trig qualify (trig.c)\nSHOWN=%s\nPID=%d\nTRIES=%d\nFOUND=%d\nMSG=%s\n",
              q->shown, q->pid, q->tries, q->found, q->msg);
}

static void qstate_read(qstate_t *q)
{
    memset(q, 0, sizeof *q);
    snprintf(q->shown, sizeof q->shown, "0");
    conf_t c = {0};
    if (conf_load(&c, QUAL_STATE)) return;
    snprintf(q->shown, sizeof q->shown, "%s", conf_get(&c, "SHOWN", "0"));
    q->pid = (int)conf_int(&c, "PID", 0);
    q->tries = (int)conf_int(&c, "TRIES", 0);
    q->found = (int)conf_int(&c, "FOUND", 0);
    snprintf(q->msg, sizeof q->msg, "%s", conf_get(&c, "MSG", ""));
}

static void show(ovl_t *o, uint32_t rgb, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void show(ovl_t *o, uint32_t rgb, const char *fmt, ...)
{
    if (!o) return;
    /* the Segments panel: a qualified capture and Segments never run together */
    ovl_panel_t *p = ovl_begin(o, OVL_P_SEG);
    uint32_t seq = p->seq;
    memset(p, 0, sizeof *p);
    p->seq = seq;
    char m[OVL_COLS];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    ovl_line(p, 0, rgb, "%s", m);
    p->corner = OVL_TC; p->box = OVL_BOX_DIM; p->ttl = 20; p->show = 1;
    ovl_end(o, OVL_P_SEG);
}

/* -- zone: does the trace of channel ch enter the box? */
typedef struct { double t0, t1, v0, v1; int ch; } zone_t;

static int zone_hit(const wave_hdr_t *w, const zone_t *z)
{
    double prev = NAN;
    for (size_t i = 0; i < w->n; i++) {
        double t = ins_time(w, (double)i);
        if (t < z->t0) continue;
        if (t > z->t1) break;
        double v = ins_volts(w, z->ch, wave_at(w, z->ch, i));
        if (v >= z->v0 && v <= z->v1) return 1;
        /* the line between two samples crosses the box */
        if (!isnan(prev) && ((prev < z->v0 && v > z->v1) || (prev > z->v1 && v < z->v0))) return 1;
        prev = v;
    }
    return 0;
}

/* -- measurements: pscpi.c "#MEAS" (format there, read as logger.c does) */
#define MEAS_CH    5
#define MEAS_ITEMS 32
#define MEAS_SLOTS 32
#define MEAS_BLOCK (1 + 4 + 8 * MEAS_ITEMS)
static const char *const ITEM_NAME[MEAS_ITEMS] = {
    "Freq", "Period", "Avg", "Vmax", "Vmin", "PKPk", "Vtop", "Vmid", "Vbase", "Vamp",
    "RMS", "OverShoot", "PreShoot", "PrdRms", "PrdAvg", "RiseTime", "FallTime",
    "+Width", "-Width", "+Duty", "-Duty", "FRR", "FFF", "FOV", "FPRE", "BWidth",
    "FRF", "FFR", "LRR", "LRF", "LFR", "LFF",
};
static const char *const CH_NAME[MEAS_CH] = { "CH1", "CH2", "CH3", "CH4", "MATH" };
typedef struct { int n; uint8_t ch[MEAS_SLOTS], item[MEAS_SLOTS]; double v[MEAS_SLOTS]; } shown_t;

/* the measurements on the screen: 1 values, 0 none ticked, -1 no answer */
static int meas_shown(shown_t *s)
{
    memset(s, 0, sizeof *s);
    for (int tries = 0; tries < 10 && !g_stop; tries++) {
        char *a = NULL;
        size_t n = 0;
        if (scpi_call("#MEAS", 5, &a, &n, 5000)) { free(a); return -1; }
        const uint8_t *p = (const uint8_t *)a;
        int st = n ? p[0] : -1;
        size_t at = 1 + MEAS_CH * MEAS_BLOCK;
        if (st == 1 && n > at) {
            int k = p[at];
            for (int i = 0; i < k && s->n < MEAS_SLOTS && at + 2 + 2 * (size_t)i < n; i++) {
                int ch = p[at + 1 + 2 * i], it = p[at + 2 + 2 * i];
                if (ch >= MEAS_CH || it >= MEAS_ITEMS) continue;
                s->ch[s->n] = (uint8_t)ch;
                s->item[s->n] = (uint8_t)it;
                memcpy(&s->v[s->n], p + 1 + ch * MEAS_BLOCK + 5 + 8 * it, 8);
                s->n++;
            }
            free(a);
            return s->n ? 1 : 0;
        }
        free(a);
        if (st == 0) return 0;
        ins_nap(200, &g_stop);            /* 2: no frame yet */
    }
    return -1;
}

/* the first measurement more than pct away from ref; -1 none */
static int meas_off(const shown_t *ref, const shown_t *m, double pct)
{
    for (int i = 0; i < m->n && i < ref->n; i++) {
        if (m->ch[i] != ref->ch[i] || m->item[i] != ref->item[i]) return -2;   /* the list changed */
        double r = ref->v[i], v = m->v[i];
        if (!isfinite(r) || !isfinite(v) || fabs(r) > 1e30 || fabs(v) > 1e30) continue;
        if (fabs(v - r) > pct / 100 * fabs(r) && fabs(v - r) > 1e-12) return i;
    }
    return -1;
}

static int job(const char *mode, int bg)
{
    const qmode_t *qm = qmode(mode);
    if (!qm) return 2;
    int lk = open(QUAL_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "qualify: one runs; dsomod trig qualify off first\n");
        if (lk >= 0) close(lk);
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    ovl_t *o = ovl_map();
    qstate_t q = { .pid = (int)getpid() };
    snprintf(q.shown, sizeof q.shown, "%s", qm->id);
    qstate_write(&q);

    int zone = qm->id[0] == 'z';
    double pct = zone ? 0 : atof(qm->id + 1);
    char sweep[24] = "", run[16] = "", pts[24] = "", err[160] = "";
    zone_t z = {0};
    shown_t ref, m;
    int asked = -1;
    for (int i = 0; i < 3 && asked && !g_stop; i++) {     /* one lost answer is not the end */
        if (i) ins_nap(300, &g_stop);
        asked = ins_ask(":TRIGger:SWEep?", sweep, sizeof sweep) || ins_ask(":RUNning?", run, sizeof run) ||
                ins_ask(":ACQuire:POINts?", pts, sizeof pts);
    }
    if (seg_busy()) snprintf(q.msg, sizeof q.msg, "Segments runs");
    else if (asked) snprintf(q.msg, sizeof q.msg, "phoenix does not answer");
    else if (zone) {
        ins_cursors_t c;
        if (atol(pts) > QUAL_MAX_PTS) snprintf(q.msg, sizeof q.msg, "memory %ldK: use 4K or 40K", atol(pts) / 1000);
        else if (ins_cursors(&c)) snprintf(q.msg, sizeof q.msg, "phoenix does not answer");
        else if (c.mode != 1) snprintf(q.msg, sizeof q.msg, "set Cursor > Mode Manual first");
        else {
            z.ch = c.src;
            z.t0 = fmin(c.ax, c.bx); z.t1 = fmax(c.ax, c.bx);
            z.v0 = fmin(c.ay, c.by); z.v1 = fmax(c.ay, c.by);
        }
    } else {
        int r = meas_shown(&ref);
        if (r == 0) snprintf(q.msg, sizeof q.msg, "no measurements on the screen");
        else if (r < 0) snprintf(q.msg, sizeof q.msg, "no measurements from phoenix");
    }
    if (q.msg[0]) {
        snprintf(q.shown, sizeof q.shown, "0");
        qstate_write(&q);
        show(o, 0xff5a5a, "Qualify: %s", q.msg);
        if (bg) toast_post("Qualify: see the message in the wave area"); else fprintf(stderr, "qualify: %s\n", q.msg);
        close(lk);
        return 1;
    }
    if (zone) show(o, 0xd8dee9, "Qualify %s: CH%d %.3g..%.3g s, %.3g..%.3g V", qm->label, z.ch + 1, z.t0, z.t1, z.v0, z.v1);
    else show(o, 0xd8dee9, "Qualify %s: first capture", qm->label);
    ins_verbose = !bg;
    ins_sweep("NORMal");
    long long t0 = ins_now_ms();
    int have_ref = zone;
    char found[96] = "";
    while (!g_stop) {
        int r = ins_single(&g_stop);
        if (r) {
            if (!g_stop) snprintf(q.msg, sizeof q.msg, r == -2 ? "cannot press Single" : r == -3 ? "phoenix does not take Single" : "phoenix does not answer");
            break;
        }
        q.tries++;
        if (zone) {
            char *buf;
            size_t len;
            wave_hdr_t w;
            sigset_t ss, old;
            sigemptyset(&ss); sigaddset(&ss, SIGTERM); sigaddset(&ss, SIGINT); sigaddset(&ss, SIGHUP);
            sigprocmask(SIG_BLOCK, &ss, &old);      /* a read cut short leaves phoenix half way (seg.c) */
            int bad = wave_fetch_mem(&buf, &len, err, sizeof err);
            sigprocmask(SIG_SETMASK, &old, NULL);
            if (bad) { if (!g_stop) snprintf(q.msg, sizeof q.msg, "%.90s", err); break; }
            if (wave_parse(buf, len, &w, err, sizeof err)) { free(buf); snprintf(q.msg, sizeof q.msg, "%.90s", err); break; }
            if (!w.on[z.ch]) { free(buf); snprintf(q.msg, sizeof q.msg, "CH%d is off", z.ch + 1); break; }
            int hit = zone_hit(&w, &z);
            free(buf);
            if (hit == (qm->id[1] == 'i')) { snprintf(found, sizeof found, "%s", hit ? "the trace entered the box" : "the trace missed the box"); }
        } else {
            int mr = meas_shown(&m);
            if (mr <= 0) { if (!g_stop) snprintf(q.msg, sizeof q.msg, "no measurements from phoenix"); break; }
            if (!have_ref) { ref = m; have_ref = 1; }
            else {
                int i = meas_off(&ref, &m, pct);
                if (i == -2) { snprintf(q.msg, sizeof q.msg, "the measurements on the screen changed"); break; }
                if (i >= 0)
                    snprintf(found, sizeof found, "%s %s %.4g, first %.4g", CH_NAME[m.ch[i]], ITEM_NAME[m.item[i]], m.v[i], ref.v[i]);
            }
        }
        qstate_write(&q);
        double each = (ins_now_ms() - t0) / 1000.0 / q.tries;
        if (found[0]) break;
        show(o, 0xd8dee9, "Qualify %s: %d tries, %.1f s each", qm->label, q.tries, each);
        if (!bg) { printf("%d\t%lld ms\n", q.tries, ins_now_ms() - t0); fflush(stdout); }
    }
    /* the sweep goes back; the scope stays stopped on a capture that passed,
     * otherwise it runs again if it ran before */
    if (g_stop) { ins_pause(400); for (int i = 0; i < 15 && ins_running() == 1; i++) ins_pause(100); }
    ins_set(":TRIGger:SWEep %s", sweep);
    if (!found[0] && !strncmp(run, "ON", 2)) ins_set(":RUNning ON");
    q.found = found[0] != 0;
    if (q.found) snprintf(q.msg, sizeof q.msg, "try %d: %.70s", q.tries, found);
    else if (!q.msg[0]) snprintf(q.msg, sizeof q.msg, "stopped after %d tries", q.tries);
    snprintf(q.shown, sizeof q.shown, "0");
    qstate_write(&q);
    menu_sync();
    char msg[160];
    snprintf(msg, sizeof msg, "Qualify: %s", q.msg);
    show(o, q.found ? 0x7fd17f : 0xf2c94c, "%.47s", msg);
    if (bg) toast_post(msg); else fprintf(stderr, "%s\n", msg);
    close(lk);
    return q.found ? 0 : 1;
}

static int qualify_stop(void)
{
    qstate_t q;
    qstate_read(&q);
    snprintf(q.shown, sizeof q.shown, "0");
    if (!trig_busy()) {
        qstate_write(&q);
        ovl_t *o = ovl_map();
        if (o) ovl_hide(o, OVL_P_SEG);
        puts("Qualify off");
        return 0;
    }
    if (q.pid > 1) kill(q.pid, SIGTERM);
    qstate_write(&q);
    puts("Qualify: stopping");
    return 0;
}

static int qualify_start(const char *mode)
{
    const qmode_t *qm = qmode(mode);
    if (!qm) { puts("usage: dsomod trig qualify zin|zout|m5|m20|off"); return 2; }
    if (trig_busy()) { puts("Qualify: one runs"); return 0; }
    if (seg_busy()) { puts("Qualify: Segments runs"); return 1; }
    if (!scpi_available()) { puts("Qualify: phoenix's SCPI hook is not running"); return 1; }
    qstate_t q = {0};
    snprintf(q.shown, sizeof q.shown, "%s", qm->id);
    qstate_write(&q);
    const char *const a[] = { "dsomod", "trig", "qualify", "run", qm->id, "--bg", (char *)NULL };
    if (ins_detach(a)) { snprintf(q.shown, sizeof q.shown, "0"); qstate_write(&q); puts("Qualify: cannot start"); return 1; }
    printf("Qualify %s: about 1 s per capture\n", qm->label);
    return 0;
}

/* the Trigger menus' Qualify item: any choice while one runs stops it (as
 * Segments: the item steps through its choices) */
static int menu_qualify(const char *v)
{
    if (!v || !strcmp(v, "0") || trig_busy()) return qualify_stop();
    return qualify_start(v);
}

/* the edge trigger's settings in trigger.conf, read by ptrig.c */
#define NVAL 4
typedef struct { const char *cmd, *key, *dflt, *val[NVAL], *say[NVAL]; } choice_t;
static const choice_t EDGE[] = {
    { "vdiv", "VDIV", "band", { "stock", "band", "volts" },
      { "On V/div: stock, as phoenix does it",
        "On V/div: the band follows the V/div step",
        "On V/div: band fixed, level in volts remembered" } },
    { "sens", "SENS", "normal", { "normal", "high", "low", "auto" },
      { "Sensitivity: normal, phoenix's band",
        "Sensitivity: high, half the band (small signals)",
        "Sensitivity: noise reject, twice the band",
        "Sensitivity: auto, the band past the noise on the edge" } },
    { "autolevel", "AUTOLEVEL", "off", { "off", "on", NULL },
      { "Auto Level: off", "Auto Level: on, to the signal's middle when nothing triggers", NULL } },
    { "place", "PLACE", "fine", { "fine", "stock", NULL },
      { "Trace: still at the trigger, placed between the samples", "Trace: placed as phoenix does it", NULL } },
    { "align", "ALIGN", "hardware", { "hardware", "independent", NULL },
      { "Align: hardware, both channels as captured",
        "Independent: the time between channels is not real", NULL } },
};
#define NEDGE ((int)(sizeof EDGE / sizeof EDGE[0]))

static int edge_cmd(const choice_t *e, const char *v)
{
    conf_t c = {0};
    conf_load(&c, TRIG_CONF);
    const char *cur = conf_get(&c, e->key, e->dflt);
    int given = v != NULL;
    if (!v) v = cur;
    for (int i = 0; i < NVAL && e->val[i]; i++) {
        if (strcmp(v, e->val[i])) continue;
        if (given && (strcmp(v, cur) || !conf_get(&c, e->key, NULL))) {
            conf_set(&c, e->key, e->val[i]);
            if (conf_save(&c, TRIG_CONF, "# dsomod: the edge trigger (Trigger > Edge > On V/div, "
                          "Sensitivity, Auto Level, Align; docs/TRIGGER.md, docs/TRIGGER_ENGINE.md)\n")) {
                puts("Trigger: cannot save the setting");
                return 1;
            }
        }
        puts(e->say[i]);
        return 0;
    }
    char u[96];
    int k = snprintf(u, sizeof u, "%s", e->val[0]);
    for (int i = 1; i < NVAL && e->val[i] && k > 0 && k < (int)sizeof u; i++) k += snprintf(u + k, sizeof u - (size_t)k, "|%s", e->val[i]);
    fprintf(stderr, "usage: dsomod trig %s [%s]\n", e->cmd, u);
    return 2;
}

int cmd_trig(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "pattern")) return pattern_cmd(argc, argv);
    if (!strcmp(c, "menu-pattern")) return menu_pattern(argc > 2 ? argv[2] : NULL, argc > 3 ? argv[3] : NULL);
    for (int i = 0; i < NEDGE; i++)
        if (!strcmp(c, EDGE[i].cmd)) return edge_cmd(&EDGE[i], argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "menu-qualify")) return menu_qualify(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "qualify")) {
        const char *m = argc > 2 ? argv[2] : "";
        if (!strcmp(m, "run") && argc > 3) {
            if (!qmode(argv[3])) { fprintf(stderr, "qualify run: zin|zout|m5|m20\n"); return 2; }
            return job(argv[3], argc > 4 && !strcmp(argv[4], "--bg"));
        }
        if (!strcmp(m, "off")) return qualify_stop();
        return qualify_start(m);
    }
    if (!strcmp(c, "status")) {
        qstate_t q;
        qstate_read(&q);
        printf("qualify: %s%s, %d tries%s%s\n", trig_busy() ? "running " : "", q.shown, q.tries,
               q.msg[0] ? ", " : "", q.msg);
        conf_t c = {0};
        conf_load(&c, TRIG_CONF);
        printf("on V/div: %s\nsensitivity: %s\nauto level: %s\nplace: %s\nalign: %s\n", conf_get(&c, "VDIV", "band"),
               conf_get(&c, "SENS", "normal"), conf_get(&c, "AUTOLEVEL", "off"), conf_get(&c, "PLACE", "fine"),
               conf_get(&c, "ALIGN", "hardware"));
        return 0;
    }
    fprintf(stderr, "usage: dsomod trig pattern [1|2 X|H|L|R|F|D] | qualify zin|zout|m5|m20|off | qualify run MODE | vdiv [stock|band|volts] | sens [normal|high|low|auto] | autolevel [on|off] | place [fine|stock] | align [hardware|independent] | status\n");
    return 2;
}
