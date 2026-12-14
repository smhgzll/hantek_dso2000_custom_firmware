/* seg.c - Acquire > Segments (experimental feature SEGMENTS,
 * docs/EXPERIMENTAL.md#segmented-memory): N triggered records, one after
 * the other, each kept with the time it came.
 *
 *   dsomod segments start N     capture N (2..1000) in the background
 *   dsomod segments stop        end a capture (what was captured stays)
 *   dsomod segments status
 *   dsomod segments save        copy them to the USB stick
 *   dsomod segments run N       in the foreground
 *   dsomod segments jitter [1|2] [--fall] [--at SAMPLE] [-v]
 *                               the horizontal jitter of the captured
 *                               segments (jitter.c): where the trace
 *                               crosses its middle level near the trigger
 *                               point, to a fraction of a sample
 *
 * dsomod cannot reach a segmented memory in the FPGA (its capture is not
 * known beyond what phoenix does), so this is the software stand-in: the
 * job sets the trigger to Normal and, for each segment, presses Single (an
 * injected key, as the web page's keys: phoenix's SCPI :SINGle and
 * :TRIGger:SWEep SINGle do not stop the acquisition), waits until phoenix
 * has stopped, and reads the record as Quick Fetch does (wave.c). The scope
 * does not capture between two segments (dead time: the read and the
 * re-arm, about a second; the times show it). A segment is phoenix's own
 * record file (the Quick Save format: workspace/tools/dsomod_wave.py) in
 * SEG_DIR/NNN.bin; SEG_DIR/index has a line per segment:
 *   N,unix time in ms,bytes,CH1 min V,CH1 max V,CH2 min V,CH2 max V
 * Records of more than 40K points are refused, and the segments stop at
 * SEG_MAX_BYTES (RAM). At the end the trigger sweep and the run state go
 * back, and with a USB stick in, the segments are copied to
 * /mnt/udisk/dsomod_seg_NNN/. The web page shows them (GET /api/seg,
 * /api/wave?seg=N). The overlay's SEG panel shows the progress.
 *
 * The menu's command only starts the job or signals it (no SCPI there).
 */
#include "dsomod.h"
#include "instr.h"
#include "jitter.h"
#include "overlay.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SEG_LOCK      "/tmp/dsomod-seg.lock"
#define SEG_MAX_BYTES (4L << 20)
#define SEG_MAX_PTS   40000

static volatile sig_atomic_t g_stop;
static void on_stop(int s) { (void)s; g_stop = 1; }

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static long long wall_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void nap_ms(long ms)
{
    long long end = now_ms() + ms;
    while (!g_stop) {
        long long left = end - now_ms();
        if (left <= 0) break;
        struct timespec t = { 0, (left > 100 ? 100 : left) * 1000000L };
        nanosleep(&t, NULL);
    }
}

/* a pause that a stop does not cut short (settings going back) */
static void pause_ms(long ms)
{
    struct timespec t = { ms / 1000, ms % 1000 * 1000000L };
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

static int ask(const char *cmd, char *out, size_t n)    /* trimmed answer; 0 ok */
{
    char *a = NULL;
    size_t len = 0;
    out[0] = 0;
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 5000);
    if (rc) return rc;
    while (len && (a[len - 1] == '\n' || a[len - 1] == '\r' || a[len - 1] == ' ')) len--;
    if (len >= n) len = n - 1;
    if (a) memcpy(out, a, len);
    out[len] = 0;
    free(a);
    return len ? 0 : SCPI_FAIL;
}

static int setf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int setf(const char *fmt, ...)
{
    char cmd[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    char *a = NULL;
    size_t len = 0;
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 5000);
    free(a);
    return rc;
}

/* ------------------------------------------------------------- state */
typedef struct { int shown, pid, want, count, running; char error[96]; } sstate_t;

static void state_write(const sstate_t *s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", SEG_STATE, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# dsomod segments (seg.c)\nSHOWN=%d\nPID=%d\nWANT=%d\nCOUNT=%d\nRUNNING=%d\nERROR=%s\n",
            s->shown, s->pid, s->want, s->count, s->running, s->error);
    if (fclose(f) || rename(tmp, SEG_STATE)) unlink(tmp);
}

static void state_read(sstate_t *s)
{
    memset(s, 0, sizeof *s);
    conf_t c = {0};
    if (conf_load(&c, SEG_STATE)) return;
    s->shown = (int)conf_int(&c, "SHOWN", 0);
    s->pid = (int)conf_int(&c, "PID", 0);
    s->want = (int)conf_int(&c, "WANT", 0);
    s->count = (int)conf_int(&c, "COUNT", 0);
    s->running = (int)conf_int(&c, "RUNNING", 0);
    snprintf(s->error, sizeof s->error, "%s", conf_get(&c, "ERROR", ""));
}

static int seg_alive(void)
{
    int fd = open(SEG_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

int seg_busy(void) { return seg_alive(); }

/* ------------------------------------------------------------- overlay */
static void show(ovl_t *o, uint32_t rgb, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void show(ovl_t *o, uint32_t rgb, const char *fmt, ...)
{
    if (!o) return;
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
    p->corner = OVL_TC; p->box = OVL_BOX_DIM; p->ttl = 20; p->show = 1;   /* the right side is under phoenix's menu */
    ovl_end(o, OVL_P_SEG);
}

/* ------------------------------------------------------------- files */
static void clear_dir(void)
{
    mkdir(SEG_DIR, 0755);
    DIR *d = opendir(SEG_DIR);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[300];
        snprintf(p, sizeof p, "%s/%s", SEG_DIR, e->d_name);
        unlink(p);
    }
    if (d) closedir(d);
}

static int write_file(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t w = fwrite(p, 1, n, f);
    return fclose(f) || w != n ? -1 : 0;
}

/* copies SEG_DIR to /mnt/udisk/dsomod_seg_NNN/ (and index as times.csv);
 * the folder's name in out; 0 ok */
static int save_usb(char *out, size_t on)
{
    if (!usb_mounted()) { snprintf(out, on, "no USB stick"); return -1; }
    char dir[96];
    int i;
    for (i = 1; i < 1000; i++) {
        snprintf(dir, sizeof dir, USB_ROOT "/dsomod_seg_%03d", i);
        if (!file_exists(dir)) break;
    }
    if (i >= 1000 || mkdir(dir, 0755)) { snprintf(out, on, "cannot make a folder on the stick"); return -1; }
    DIR *d = opendir(SEG_DIR);
    struct dirent *e;
    int bad = 0, n = 0;
    while (d && (e = readdir(d)) && !bad) {
        if (e->d_name[0] == '.') continue;
        char src[300], dst[400];
        snprintf(src, sizeof src, "%s/%s", SEG_DIR, e->d_name);
        snprintf(dst, sizeof dst, "%s/%s", dir, strcmp(e->d_name, "index") ? e->d_name : "times.csv");
        FILE *a = fopen(src, "rb"), *b = a ? fopen(dst, "wb") : NULL;
        if (!a || !b) bad = 1;
        else {
            if (!strcmp(e->d_name, "index"))
                fputs("segment,unix time (ms),bytes,CH1 min (V),CH1 max (V),CH2 min (V),CH2 max (V)\r\n", b);
            char buf[8192];
            size_t k;
            while ((k = fread(buf, 1, sizeof buf, a)) > 0) if (fwrite(buf, 1, k, b) != k) { bad = 1; break; }
            n++;
        }
        if (a) fclose(a);
        if (b && fclose(b)) bad = 1;
    }
    if (d) closedir(d);
    sync();
    snprintf(out, on, "%s", dir + sizeof USB_ROOT);
    if (!bad && n) plugin_event("saved", dir);
    return bad || !n ? -1 : 0;
}

/* ------------------------------------------------------------- the job */
/* RUNning? as 1 (ON), 0 (OFF), -1 no answer */
static int running(void)
{
    char a[16];
    if (ask(":RUNning?", a, sizeof a)) return -1;
    return !strncmp(a, "ON", 2);
}

/* Single, then wait for phoenix to stop (instr.c, which also presses again
 * when phoenix drops the press). 0: stopped, -1: no answer or stopped by the
 * user, -2: no key device, -3: phoenix did not take Single */
static int single_shot(void)
{
    return ins_single(&g_stop);
}

static void minmax(const char *buf, size_t len, double v[4])
{
    wave_hdr_t w;
    char err[80];
    for (int k = 0; k < 4; k++) v[k] = 0;
    if (wave_parse(buf, len, &w, err, sizeof err)) return;
    for (int ch = 0; ch < 2; ch++) {
        if (!w.on[ch]) continue;
        int lo = 127, hi = -128;
        for (size_t i = 0; i < w.n; i++) { int x = wave_at(&w, ch, i); if (x < lo) lo = x; if (x > hi) hi = x; }
        v[2 * ch] = (lo - w.off[ch]) * w.vdiv[ch] / 25;
        v[2 * ch + 1] = (hi - w.off[ch]) * w.vdiv[ch] / 25;
    }
}

static int job(int want, int bg)
{
    int lk = open(SEG_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "segments: a capture runs; dsomod segments stop first\n");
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
    sstate_t st = { .shown = want, .pid = (int)getpid(), .want = want, .running = 1 };
    state_write(&st);
    char sweep[24] = "", run[16] = "", pts[24] = "", err[160] = "";
    const char *who = bg ? view_wait(VIEW_SEG, VIEW_WAIT_MS) : NULL;
    if (who) snprintf(st.error, sizeof st.error, "%s is still closing", who);
    else if (ask(":TRIGger:SWEep?", sweep, sizeof sweep) || ask(":RUNning?", run, sizeof run) || ask(":ACQuire:POINts?", pts, sizeof pts))
        snprintf(st.error, sizeof st.error, "phoenix does not answer");
    else if (atol(pts) > SEG_MAX_PTS)
        snprintf(st.error, sizeof st.error, "memory %ldK: use 4K or 40K", atol(pts) / 1000);
    if (st.error[0]) {
        st.running = 0; st.shown = 0; state_write(&st);
        menu_sync();
        show(o, 0xff5a5a, "Segments: %s", st.error);
        if (bg) toast_post("Segments: see the message in the wave area"); else fprintf(stderr, "segments: %s\n", st.error);
        close(lk);
        return 1;
    }
    clear_dir();
    ins_sweep("NORMal");               /* waits until phoenix applied it (instr.h) */
    FILE *idx = fopen(SEG_DIR "/index", "w");
    long total = 0;
    long long first = 0, prev = 0, gap_sum = 0;
    show(o, 0xd8dee9, "Segments 0/%d: waiting for a trigger", want);
    while (!g_stop && st.count < want) {
        int r = single_shot();
        if (r) {
            if (!g_stop) snprintf(st.error, sizeof st.error, r == -2 ? "cannot press Single" : r == -3 ? "phoenix does not take Single" : "phoenix does not answer");
            break;
        }
        long long t = wall_ms();
        char *buf;
        size_t len;
        /* a stop waits for the read: one cut short leaves phoenix half way
         * through the record (wave.c then has to skip the rest) */
        sigset_t ss, old;
        sigemptyset(&ss); sigaddset(&ss, SIGTERM); sigaddset(&ss, SIGINT); sigaddset(&ss, SIGHUP);
        sigprocmask(SIG_BLOCK, &ss, &old);
        int bad = wave_fetch_mem(&buf, &len, err, sizeof err);
        sigprocmask(SIG_SETMASK, &old, NULL);
        if (bad) {
            if (!g_stop) snprintf(st.error, sizeof st.error, "%.90s", err);   /* (a stop cuts the read short) */
            break;
        }
        if (total + (long)len > SEG_MAX_BYTES) { free(buf); snprintf(st.error, sizeof st.error, "full (%ld KB)", SEG_MAX_BYTES >> 10); break; }
        char p[96];
        snprintf(p, sizeof p, SEG_DIR "/%03d.bin", st.count + 1);
        if (write_file(p, buf, len)) { free(buf); snprintf(st.error, sizeof st.error, "cannot write %.80s", p); break; }
        double v[4];
        minmax(buf, len, v);
        free(buf);
        total += (long)len;
        st.count++;
        if (idx) { fprintf(idx, "%d,%lld,%zu,%.4g,%.4g,%.4g,%.4g\n", st.count, t, len, v[0], v[1], v[2], v[3]); fflush(idx); }
        if (st.count == 1) first = t; else gap_sum += t - prev;
        prev = t;
        state_write(&st);
        if (st.count > 1)
            show(o, 0xd8dee9, "Segments %d/%d  +%.1f s  every %.2f s", st.count, want, (t - first) / 1000.0, gap_sum / 1000.0 / (st.count - 1));
        else show(o, 0xd8dee9, "Segments 1/%d", want);
        if (!bg) { printf("%d\t%lld\t%zu\n", st.count, t - first, len); fflush(stdout); }
    }
    if (idx) fclose(idx);
    /* A stop that came while Single was being pressed: phoenix may take the
     * key after the settings went back (it then stays in Normal, stopped).
     * Let it land and the record come, then set them, and check. */
    if (g_stop) {
        pause_ms(400);
        for (int i = 0; i < 15 && running() == 1; i++) pause_ms(100);
    }
    for (int tries = 0; tries < 3; tries++) {
        char a[24] = "";
        setf(":TRIGger:SWEep %s", sweep);
        if (!strncmp(run, "ON", 2)) setf(":RUNning ON");
        if (!ask(":TRIGger:SWEep?", a, sizeof a) && !strcmp(a, sweep) && (strncmp(run, "ON", 2) || running() == 1)) break;
        pause_ms(300);
    }
    st.running = 0;
    st.shown = 0;                                /* (the item: Off, nothing runs) */
    state_write(&st);
    menu_sync();
    char where[96] = "", msg[160];
    int saved = st.count && !save_usb(where, sizeof where);
    if (st.error[0]) snprintf(msg, sizeof msg, "Segments: %d, stopped: %s", st.count, st.error);
    else snprintf(msg, sizeof msg, "Segments: %d captured%s%s", st.count, saved ? ", in " : "", saved ? where : "");
    show(o, st.error[0] ? 0xf2c94c : 0x7fd17f, "%.47s", msg);
    if (bg) toast_post(msg); else fprintf(stderr, "%s\n", msg);
    close(lk);
    return st.error[0] ? 1 : 0;
}

/* ------------------------------------------------------------- commands */
void seg_close(void)
{
    sstate_t s;
    state_read(&s);
    if (seg_alive()) { if (s.pid > 1) kill(s.pid, SIGTERM); }
    else if (!s.shown) return;
    s.shown = 0;
    state_write(&s);
    ovl_t *o = ovl_map();
    if (o) ovl_hide(o, OVL_P_SEG);
}

static int start(int want)
{
    if (seg_alive()) { puts("Segments: a capture runs"); return 0; }
    if (trig_busy()) { puts("Segments: a qualified capture runs (Trigger > Qualify)"); return 1; }
    if (!scpi_available()) { puts("Segments: phoenix's SCPI hook is not running"); return 1; }
    view_take(VIEW_SEG);
    char self[256] = "/usr/bin/dsomod", n[16];
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k > 0) self[k] = 0;
    snprintf(n, sizeof n, "%d", want);
    sstate_t s = { .shown = want, .want = want, .running = 1 };
    state_write(&s);
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { s.shown = s.running = 0; state_write(&s); puts("Segments: cannot start"); return 1; }
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "segments", "run", n, "--bg", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    printf("Segments: %d records, one per trigger\n", want);
    return 0;
}

static int stop(int wait)
{
    sstate_t s;
    state_read(&s);
    if (!seg_alive()) {
        s.shown = 0; s.running = 0; state_write(&s);
        ovl_t *o = ovl_map();
        if (o) ovl_hide(o, OVL_P_SEG);
        printf("Segments off (%d kept)\n", s.count);
        return 0;
    }
    if (s.pid > 1) kill(s.pid, SIGTERM);
    s.shown = 0;
    state_write(&s);
    if (!wait) { puts("Segments: stopping"); return 0; }
    for (int i = 0; i < 200 && seg_alive(); i++) nap_ms(50);
    puts(seg_alive() ? "Segments: did not stop" : "Segments: stopped");
    return 0;
}

/* the Acquire > Segments item: a choice while a capture runs stops it
 * (phoenix's item steps through its choices, and the state file would put
 * it back on the count at once: Off could never be reached) */
/* ------------------------------------------------------------- jitter */
static char *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *b = NULL;
    size_t n = 0, cap = 0;
    for (;;) {
        if (n == cap) {
            cap = cap ? cap * 2 : 65536;
            char *nb = realloc(b, cap);
            if (!nb) { free(b); fclose(f); return NULL; }
            b = nb;
        }
        size_t r = fread(b + n, 1, cap - n, f);
        if (!r) break;
        n += r;
    }
    fclose(f);
    *len = n;
    return b;
}

/* The level is the middle of the first record's lowest and highest sample,
 * used for all; the place asked for is the record's middle, where phoenix
 * puts the trigger with the horizontal position at 0. Records with another
 * length or rate, or with no crossing, are skipped. */
static int jitter(int argc, char **argv)
{
    int ch = 0, fall = 0, verbose = 0;
    double at = -1;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "1") || !strcmp(argv[i], "2")) ch = argv[i][0] - '1';
        else if (!strcmp(argv[i], "--fall")) fall = 1;
        else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "--at") && i + 1 < argc) at = atof(argv[++i]);
        else { fprintf(stderr, "usage: dsomod segments jitter [1|2] [--fall] [--at SAMPLE] [-v]\n"); return 2; }
    }
    if (seg_alive()) { fprintf(stderr, "segments: a capture runs\n"); return 1; }
    FILE *idx = fopen(SEG_DIR "/index", "r");
    if (!idx) { fprintf(stderr, "segments jitter: no segments; capture some first, e.g. dsomod segments run 50\n"); return 1; }
    double *t = NULL, level = 0, fs = 0, vdiv = 0;
    int nt = 0, cap = 0, skipped = 0, span = 0, have = 0, off = 0;
    size_t n0 = 0;
    char line[160];
    while (fgets(line, sizeof line, idx)) {
        int k = atoi(line);
        if (k < 1) continue;
        char p[96], err[80];
        snprintf(p, sizeof p, SEG_DIR "/%03d.bin", k);
        size_t len = 0;
        char *buf = read_all(p, &len);
        wave_hdr_t w;
        int8_t *x = NULL;
        if (!buf || wave_parse(buf, len, &w, err, sizeof err) || !w.on[ch] || !(x = malloc(w.n))) {
            free(buf); skipped++; continue;
        }
        for (size_t i = 0; i < w.n; i++) x[i] = wave_at(&w, ch, i);
        if (!have) {
            jit_level(x, w.n, &level, &span);
            fs = w.fs; n0 = w.n; vdiv = w.vdiv[ch]; off = w.off[ch]; have = 1;
            if (at < 0) at = w.n / 2.0;
        }
        double c = 0;
        int ok = w.n == n0 && w.fs == fs && span >= 8 && !jit_cross(x, w.n, level, at, fall, w.n / 2.0, &c);
        free(x);
        free(buf);
        if (!ok) { skipped++; continue; }
        if (nt == cap) {
            int nc = cap ? cap * 2 : 64;
            double *nb = realloc(t, (size_t)nc * sizeof *t);
            if (!nb) break;
            t = nb; cap = nc;
        }
        t[nt++] = c;
        if (verbose) printf("%d\t%.3f\n", k, c);
    }
    fclose(idx);
    if (!have) { fprintf(stderr, "segments jitter: no segment with CH%d on\n", ch + 1); free(t); return 1; }
    if (span < 8) { fprintf(stderr, "segments jitter: CH%d spans %d codes; at least 8 are needed\n", ch + 1, span); free(t); return 1; }
    if (nt < 2) { fprintf(stderr, "segments jitter: %d record(s) with a crossing; at least 2 are needed\n", nt); free(t); return 1; }
    double m, sd, pp, ns = 1e9 / fs;
    jit_stats(t, nt, &m, &sd, &pp);
    printf("jitter CH%d: %d records", ch + 1, nt);
    if (skipped) printf(" (%d skipped)", skipped);
    printf(", %s edge through %.3g V (code %.1f), the one nearest sample %.1f of %zu\n",
           fall ? "falling" : "rising", (level - off) * vdiv / 25, level, at, n0);
    printf("  %.4g Sa/s: one sample is %.4g ns\n", fs, ns);
    printf("  spread: %.2f samples peak to peak, %.2f rms (%.3g ns, %.3g ns)\n", pp, sd, pp * ns, sd * ns);
    printf("  mean place: sample %.2f, %+.2f from the place asked for\n", m, m - at);
    printf("  (a trigger placed to the whole sample on a steady signal spreads over one sample: about 0.29 rms)\n");
    free(t);
    return 0;
}

int seg_switch(const char *v)
{
    int n = v ? atoi(v) : -1;
    if ((v && !strcmp(v, "0")) || seg_alive()) return stop(0);
    if (n < 2 || n > 1000) { puts("usage: dsomod native segments 0|2..1000"); return 2; }
    return start(n);
}

int cmd_segments(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "start")) return seg_switch(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "stop")) return stop(1);
    if (!strcmp(c, "status")) {
        sstate_t s;
        state_read(&s);
        printf("segments: %d of %d%s%s%s\n", s.count, s.want, seg_alive() ? " (capturing)" : "",
               s.error[0] ? ", stopped: " : "", s.error);
        return 0;
    }
    if (!strcmp(c, "save")) {
        if (seg_alive()) { fprintf(stderr, "segments: a capture runs\n"); return 1; }
        char where[96];
        if (save_usb(where, sizeof where)) { fprintf(stderr, "segments: %s\n", where); return 1; }
        printf("segments: in %s/%s\n", USB_ROOT, where);
        return 0;
    }
    if (!strcmp(c, "run") && argc > 2) {
        int n = atoi(argv[2]), bg = argc > 3 && !strcmp(argv[3], "--bg");
        if (n < 1 || n > 1000) { fprintf(stderr, "segments run: 1..1000\n"); return 2; }
        return job(n, bg);
    }
    if (!strcmp(c, "jitter")) return jitter(argc - 2, argv + 2);
    fprintf(stderr, "usage: dsomod segments start N | stop | status | save | run N | jitter [1|2] [--fall] [--at SAMPLE] [-v]\n");
    return 2;
}
