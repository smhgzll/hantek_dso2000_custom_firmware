/* harm.c - Math > Harmonics: THD, THD+N and the harmonics 2..10 of CH1 or
 * CH2, measured on phoenix's record and shown live in a box at the top left
 * of the wave area (overlay panel OVL_P_HARM). The analysis is in dsp.c.
 *
 *   dsomod harmonics ch1|ch2   show them (starts the background job)
 *   dsomod harmonics off
 *   dsomod harmonics status    the last result
 *   dsomod harmonics run [-c 1|2] [-n COUNT]
 *                              in the foreground, the result on stdout
 *
 * Every 2 s the job asks phoenix for the memory depth, reads the record as
 * Quick Fetch reads it (wave.c) and analyses the chosen channel. Records of
 * more than 40K points are not read (8M points are 16 MB, and phoenix's UI
 * waits while its SCPI thread hands a record over).
 *
 * The menu's command only writes SOURCE to /tmp/dsomod-harm.state (what the
 * item shows) and pokes the job with SIGUSR1: it must not use SCPI or wait
 * for the job (NATIVE_UI_INTEGRATION.md). The job reads SOURCE each round,
 * switches channel, or ends at SOURCE=0 and takes its box away.
 */
#include "dsomod.h"
#include "overlay.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define HARM_STATE  "/tmp/dsomod-harm.state"   /* SOURCE: written by the commands */
#define HARM_LAST   "/tmp/dsomod-harm.last"    /* the job's last result */
#define HARM_LOCK   "/tmp/dsomod-harm.lock"
#define MAX_POINTS  40000
#define NLINES      6

/* the box's colours: the display theme's (ovl_col_or), these with THEME=stock */
#define C_TEXT  ovl_col_or(OC_TITLE, 0xd8dee9u)
#define C_THD   ovl_col_or(OC_S1, 0x39c5cfu)
#define C_HARM  ovl_col_or(OC_TEXT2, 0xb8c4d0u)
#define C_INFO  ovl_col_or(OC_DIM, 0x8a96a3u)
#define C_WARN  ovl_col_or(OC_WARN, 0xf2c94cu)
#define C_BAD   ovl_col_or(OC_ERR, 0xff5a5au)

static volatile sig_atomic_t g_term, g_kick;
static void on_term(int s) { (void)s; g_term = 1; }
static void on_kick(int s) { (void)s; g_kick = 1; }

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void nap_ms(long ms)                  /* ends early on a signal */
{
    long end = now_ms() + ms;
    while (!g_term && !g_kick) {
        long left = end - now_ms();
        if (left <= 0) break;
        struct timespec t = { 0, (left > 100 ? 100 : left) * 1000000L };
        nanosleep(&t, NULL);
    }
}

/* ------------------------------------------------------------- state */
static int source(void)                      /* 0 off, 1 CH1, 2 CH2 */
{
    conf_t c = {0};
    if (conf_load(&c, HARM_STATE)) return 0;
    long s = conf_int(&c, "SOURCE", 0);
    return s == 1 || s == 2 ? (int)s : 0;
}

static int set_source(int s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", HARM_STATE, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "# dsomod harmonics (harm.c): 0 off, 1 CH1, 2 CH2\nSOURCE=%d\n", s);
    if (fclose(f) || rename(tmp, HARM_STATE)) { unlink(tmp); return -1; }
    return 0;
}

static int job_alive(void)
{
    int fd = open(HARM_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

int harm_busy(void) { return job_alive(); }

static int job_pid(void)
{
    conf_t c = {0};
    if (conf_load(&c, HARM_LAST)) return 0;
    return (int)conf_int(&c, "PID", 0);
}

/* ------------------------------------------------------------- one round */
typedef struct { uint32_t rgb[NLINES]; char text[NLINES][OVL_COLS]; int n; } lines_t;

static void add(lines_t *L, uint32_t rgb, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void add(lines_t *L, uint32_t rgb, const char *fmt, ...)
{
    if (L->n >= NLINES) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(L->text[L->n], OVL_COLS, fmt, ap);
    va_end(ap);
    L->rgb[L->n++] = rgb;
}

static void put0(lines_t *L, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put0(lines_t *L, const char *fmt, ...)    /* line 0 again */
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(L->text[0], OVL_COLS, fmt, ap);
    va_end(ap);
}

static void fmt_freq(char *b, size_t n, double f)     /* 5 digits */
{
    const char *u = "Hz";
    if (f >= 1e6) { f /= 1e6; u = "MHz"; } else if (f >= 1e3) { f /= 1e3; u = "kHz"; }
    snprintf(b, n, f >= 100 ? "%.2f %s" : f >= 10 ? "%.3f %s" : "%.4f %s", f, u);
}

static void fmt_pct(char *b, size_t n, double r)
{
    double p = 100 * r;
    snprintf(b, n, p >= 10 ? "%.1f" : p >= 1 ? "%.2f" : "%.3f", p);
}

/* reads and analyses; fills the lines; *h valid when HARM_OK is returned */
static int round_once(int src, lines_t *L, harm_t *h, int *points)
{
    char a[32], err[160] = "";
    memset(L, 0, sizeof *L);
    *points = 0;
    add(L, C_TEXT, "CH%d harmonics", src);
    char *ans = NULL;
    size_t len = 0;
    int rc = scpi_call(":ACQuire:POINts?", 16, &ans, &len, 5000);
    if (rc || !ans) { free(ans); add(L, C_INFO, "phoenix does not answer"); return -1; }
    snprintf(a, sizeof a, "%.*s", (int)(len < sizeof a - 1 ? len : sizeof a - 1), ans);
    free(ans);
    *points = atoi(a);
    if (*points > MAX_POINTS) {
        add(L, C_WARN, "memory %dK: too long, use 4K or 40K", *points / 1000);
        add(L, C_INFO, "(Acquire > Memory Depth)");
        return -1;
    }
    rec_t r;
    if (wave_record(&r, err, sizeof err)) { add(L, C_INFO, "%.44s", err); return -1; }
    if (!r.x[src - 1]) { wave_record_free(&r); add(L, C_WARN, "CH%d is off", src); return -1; }
    double vdiv = r.vdiv[src - 1];
    harm_analyze(r.x[src - 1], r.n, r.fs, h);
    *points = r.n;
    double fs = r.fs;
    wave_record_free(&r);

    char f0[24];
    if (h->err == HARM_NOSIG) {
        add(L, C_WARN, h->pp < 16 ? "signal under 0.64 div: use a smaller V/div" : "no periodic signal");
        return -1;
    }
    fmt_freq(f0, sizeof f0, h->f0);
    if (h->err == HARM_FEW) {
        put0(L, "CH%d harmonics  f0 %s", src, f0);
        add(L, C_WARN, "%.1f periods in the record, needs %.0f:", h->periods, HARM_MIN_PERIODS);
        add(L, C_WARN, "turn the time base slower");
        return -1;
    }
    put0(L, "CH%d harmonics  f0 %s  %.4g Vrms", src, f0, h->a1 * vdiv / 25 / sqrt(2));
    char thd[16], thdn[16];
    fmt_pct(thd, sizeof thd, h->thd);
    fmt_pct(thdn, sizeof thdn, h->thdn);
    if (h->kmax < 2) add(L, C_THD, "THD -   THD+N %s %%", thdn);
    else if (h->thd < 2 * h->thd_floor) {
        char fl[16];
        fmt_pct(fl, sizeof fl, 2 * h->thd_floor);
        add(L, C_THD, "THD < %s %%   THD+N %s %%", fl, thdn);
    } else add(L, C_THD, "THD %s %%  %.1f dB   THD+N %s %%", thd, 20 * log10(h->thd), thdn);
    /* the harmonics, three to a line; "<" = within 6 dB of the noise floor */
    for (int k0 = 2; k0 <= h->kmax && k0 <= HARM_MAX; k0 += 3) {
        char l[OVL_COLS] = "", c[20];
        for (int k = k0; k < k0 + 3 && k <= h->kmax; k++) {
            if (h->below[k]) snprintf(c, sizeof c, "<%.0f", h->floor_dbc + 6);
            else snprintf(c, sizeof c, "%.1f", h->dbc[k]);
            size_t u = strlen(l);
            snprintf(l + u, sizeof l - u, "%sH%-2d%6s", k == k0 ? "" : "   ", k, c);
        }
        if (k0 == 2) strncat(l, " dBc", sizeof l - strlen(l) - 1);
        add(L, C_HARM, "%s", l);
    }
    if (h->clipped) add(L, C_BAD, "clipped: wrong values, larger V/div");
    else if (h->kmax < HARM_MAX) {
        char fsx[24];
        fmt_freq(fsx, sizeof fsx, fs / 2);
        add(L, C_WARN, "H%d+ over fs/2 (%s): faster time base", h->kmax + 1, fsx);
    } else add(L, C_INFO, "%.0f periods, %d points, noise %.0f dBc", h->periods, *points, h->floor_dbc);
    return 0;
}

static void draw(ovl_t *o, const lines_t *L)
{
    if (!o) return;
    ovl_panel_t *p = ovl_begin(o, OVL_P_HARM);
    uint32_t seq = p->seq;
    memset(p, 0, sizeof *p);
    p->seq = seq;
    for (int i = 0; i < L->n; i++) ovl_line(p, i, L->rgb[i], "%s", L->text[i]);
    p->corner = OVL_TL; p->box = OVL_BOX_DIM; p->ttl = 30; p->show = 1;
    p->style = OVL_ST_TITLE;                     /* the harmonics' columns: fixed width */
    ovl_end(o, OVL_P_HARM);
}

static void write_last(int src, const lines_t *L, const harm_t *h, int ok, int points)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", HARM_LAST, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# dsomod harmonics: the last result (harm.c)\nPID=%d\nSOURCE=%d\nTIME=%ld\nOK=%d\nPOINTS=%d\n",
            (int)getpid(), src, (long)time(NULL), ok, points);
    if (ok) {
        fprintf(f, "F0=%.6g\nTHD=%.6g\nTHDN=%.6g\nFLOOR_DBC=%.1f\nKMAX=%d\n", h->f0, h->thd, h->thdn, h->floor_dbc, h->kmax);
        for (int k = 2; k <= h->kmax; k++) fprintf(f, "H%d=%s%.2f\n", k, h->below[k] ? "<" : "", h->dbc[k]);
    }
    for (int i = 0; i < L->n; i++) fprintf(f, "LINE%d=%s\n", i, L->text[i]);
    if (fclose(f) || rename(tmp, HARM_LAST)) unlink(tmp);
}

/* ------------------------------------------------------------- the job */
static int job(int fixed, int count, int bg)
{
    int lk = open(HARM_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "harmonics: the background job runs; dsomod harmonics off first\n");
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_kick;
    sigaction(SIGUSR1, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    ovl_t *o = ovl_map();
    if (bg) view_wait(VIEW_HARM, VIEW_WAIT_MS);
    for (;;) {
        for (int i = 0; !g_term && (count <= 0 || i < count); i++) {
            int src = bg ? source() : fixed;
            if (!src) break;
            g_kick = 0;
            lines_t L;
            harm_t h;
            int points, ok = !round_once(src, &L, &h, &points);
            if (g_term) break;
            if (g_kick) continue;                /* (a source change cut a call short) */
            if (bg && source() != src) continue;
            draw(o, &L);
            write_last(src, &L, &h, ok, points);
            if (!bg) {
                for (int k = 0; k < L.n; k++) puts(L.text[k]);
                puts("");
                fflush(stdout);
            }
            /* phoenix pauses its acquisition while it hands over the record
             * (the status label shows STOP); every 2 s leaves it alone most
             * of the time */
            if (count <= 0 || i + 1 < count) nap_ms(ok ? 2000 : 3000);
        }
        if (o) ovl_hide(o, OVL_P_HARM);
        if (g_term || !bg) break;
        /* turned off: unless it was turned on again in the meantime */
        flock(lk, LOCK_UN);
        if (!source() || flock(lk, LOCK_EX | LOCK_NB)) break;
    }
    close(lk);
    return 0;
}

static int start_job(void)
{
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "harmonics", "run", "--bg", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    return 0;
}

void harm_close(void)
{
    if (!source()) return;
    set_source(0);
    ovl_t *o = ovl_map();
    if (o) ovl_hide(o, OVL_P_HARM);
    int pid = job_pid();
    if (pid > 1 && job_alive()) kill(pid, SIGUSR1);
}

/* Math > Harmonics: 0 off, 1 CH1, 2 CH2. Returns at once (menu command). */
int harm_switch(const char *v)
{
    int s = v && (v[0] == '0' || v[0] == '1' || v[0] == '2') && !v[1] ? v[0] - '0' : -1;
    if (s < 0) { puts("usage: dsomod native harmonics 0|1|2"); return 2; }
    if (set_source(s)) { puts("Harmonics: cannot write " HARM_STATE); return 1; }
    int alive = job_alive(), pid = job_pid();
    if (!s) {
        ovl_t *o = ovl_map();
        if (o) ovl_hide(o, OVL_P_HARM);
        if (alive && pid > 1) kill(pid, SIGUSR1);
        puts("Harmonics off");
        return 0;
    }
    view_take(VIEW_HARM);
    if (alive) { if (pid > 1) kill(pid, SIGUSR1); }
    else if (!scpi_available()) { set_source(0); puts("Harmonics: phoenix's SCPI hook is not running"); return 1; }
    else if (start_job()) { set_source(0); puts("Harmonics: cannot start"); return 1; }
    printf("Harmonics of CH%d: top left of the wave area\n", s);
    return 0;
}

int cmd_harmonics(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "ch1") || !strcmp(c, "1")) return harm_switch("1");
    if (!strcmp(c, "ch2") || !strcmp(c, "2")) return harm_switch("2");
    if (!strcmp(c, "off") || !strcmp(c, "0")) return harm_switch("0");
    if (!strcmp(c, "status")) {
        int s = source();
        printf("harmonics: %s%s\n", s ? (s == 1 ? "CH1" : "CH2") : "off", job_alive() ? " (job running)" : "");
        conf_t l = {0};
        if (!conf_load(&l, HARM_LAST)) {
            char k[8];
            for (int i = 0; i < NLINES; i++) {
                snprintf(k, sizeof k, "LINE%d", i);
                const char *t = conf_get(&l, k, NULL);
                if (t) printf("  %s\n", t);
            }
        }
        return 0;
    }
    if (!strcmp(c, "run")) {
        int src = 1, count = 0, bg = 0;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--bg")) bg = 1;
            else if (!strcmp(argv[i], "-c") && i + 1 < argc) src = atoi(argv[++i]);
            else if (!strcmp(argv[i], "-n") && i + 1 < argc) count = atoi(argv[++i]);
            else { fprintf(stderr, "harmonics run: unknown %s\n", argv[i]); return 2; }
        }
        if (src != 1 && src != 2) { fprintf(stderr, "harmonics run: -c 1 or 2\n"); return 2; }
        return job(src, bg ? 0 : count, bg);
    }
    fprintf(stderr, "usage: dsomod harmonics ch1 | ch2 | off | status | run [-c 1|2] [-n COUNT]\n");
    return 2;
}
