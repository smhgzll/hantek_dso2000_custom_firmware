/* logger.c - Measure > Logger: the measurements on the screen, as rows of a
 * CSV file on the USB stick, while phoenix runs.
 *
 *   dsomod logger start         in the background (Measure > Logger On)
 *   dsomod logger stop          (Measure > Logger Off)
 *   dsomod logger status
 *   dsomod logger every N       seconds between rows: 1 2 5 10 30 60
 *                               (Measure > Log Every; /etc/dsomod/logger.conf)
 *   dsomod logger run           in the foreground (console): rows also on stdout
 *
 * The measurements are the ones phoenix shows: those ticked in Measure >
 * Type, in their order (Statistics shows the first). Their values come from
 * pscpi.c "#MEAS", the frame phoenix computed them from, in the unit
 * :MEASure:CHANnel<n>:ITEM? answers in (V, s, Hz, %; phoenix answers 0, not
 * "*****", for a frequency it cannot measure). Rows are written while the
 * scope runs (:RUNning? ON). phoenix measures a stopped record again and
 * again, so once it stops (STOP, a Single capture done) one more row has the
 * last values, then none until it runs again; a frame that does not come
 * (Normal trigger, nothing triggers) gives no row either.
 * Columns: local time, seconds since the logger started, one per measurement;
 * an empty cell: no value (NaN, or phoenix's "no value" mark). When the ticked
 * measurements change, the logger goes on in a new file. Files:
 * /mnt/udisk/dsomod_log_NNN.csv. While it runs, the overlay (ovl.c) shows the
 * file and the row count at the top right of the wave area.
 *
 * /tmp/dsomod-logger.state (RUNNING, PID, FILE, ROWS, EVERY, ERROR) is what
 * the Measure menu's Logger item shows.
 */
#include "dsomod.h"
#include "overlay.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LOG_CONF   CONF_DIR "/logger.conf"
#define LOG_STATE  "/tmp/dsomod-logger.state"
#define LOG_LOCK   "/tmp/dsomod-logger.lock"
#define MEAS_CH    5
#define MEAS_ITEMS 32
#define MEAS_SLOTS 32
#define MEAS_BLOCK (1 + 4 + 8 * MEAS_ITEMS)

static const int EVERY[] = { 1, 2, 5, 10, 30, 60 };

/* phoenix's names on the screen and the unit of each item, by item number
 * (the order of :MEASure:CHANnel<n>:ITEM? names) */
static const char *const ITEM_NAME[MEAS_ITEMS] = {
    "Freq", "Period", "Avg", "Vmax", "Vmin", "PKPk", "Vtop", "Vmid", "Vbase", "Vamp",
    "RMS", "OverShoot", "PreShoot", "PrdRms", "PrdAvg", "RiseTime", "FallTime",
    "+Width", "-Width", "+Duty", "-Duty", "FRR", "FFF", "FOV", "FPRE", "BWidth",
    "FRF", "FFR", "LRR", "LRF", "LFR", "LFF",
};
static const char *const ITEM_UNIT[MEAS_ITEMS] = {
    "Hz", "s", "V", "V", "V", "V", "V", "V", "V", "V", "V", "%", "%", "V", "V",
    "s", "s", "s", "s", "%", "%", "s", "s", "%", "%", "s", "s", "s", "s", "s", "s", "s",
};
static const char *const CH_NAME[MEAS_CH] = { "CH1", "CH2", "CH3", "CH4", "MATH" };

typedef struct { int n; uint8_t ch[MEAS_SLOTS], item[MEAS_SLOTS]; } slots_t;

static volatile sig_atomic_t g_stop;
static void on_signal(int s) { (void)s; g_stop = 1; }

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void nap_ms(long ms)
{
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000L };
    while (nanosleep(&t, &t) && errno == EINTR && !g_stop) {}
}

static int logger_every(void)
{
    conf_t c = {0};
    conf_load(&c, LOG_CONF);
    long v = conf_int(&c, "EVERY", 1);
    for (size_t i = 0; i < sizeof EVERY / sizeof *EVERY; i++) if (EVERY[i] == v) return (int)v;
    return 1;
}

/* ------------------------------------------------------------- state */
typedef struct { int running, pid, every; long rows; char file[96], error[96]; } lstate_t;

static void state_write(const lstate_t *s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", LOG_STATE, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# dsomod logger (logger.c)\nRUNNING=%d\nPID=%d\nEVERY=%d\nFILE=%s\nROWS=%ld\nERROR=%s\n",
            s->running, s->pid, s->every, s->file, s->rows, s->error);
    if (fclose(f) || rename(tmp, LOG_STATE)) unlink(tmp);
}

static int state_read(lstate_t *s)
{
    memset(s, 0, sizeof *s);
    conf_t c = {0};
    if (conf_load(&c, LOG_STATE)) return -1;
    s->running = (int)conf_int(&c, "RUNNING", 0);
    s->pid = (int)conf_int(&c, "PID", 0);
    s->every = (int)conf_int(&c, "EVERY", 0);
    s->rows = conf_int(&c, "ROWS", 0);
    snprintf(s->file, sizeof s->file, "%s", conf_get(&c, "FILE", ""));
    snprintf(s->error, sizeof s->error, "%s", conf_get(&c, "ERROR", ""));
    return 0;
}

/* is the logger running? (its lock is held) */
static int logger_alive(void)
{
    int fd = open(LOG_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

/* Is the stick still there? A pulled stick stays mounted while a file on it
 * is open (phoenix's umount fails: busy), and writes go on into the page
 * cache, so look at the device: /proc/mounts names it, sysfs has it while
 * the kernel does. */
static int stick_present(void)
{
    char m[4096], *p, dev[64];
    if (read_file("/proc/mounts", m, sizeof m) < 0 || !(p = strstr(m, " " USB_ROOT " "))) return 0;
    char *b = p;
    while (b > m && b[-1] != '\n') b--;
    size_t n = (size_t)(p - b);
    if (n >= sizeof dev) return 1;                 /* (cannot tell: assume yes) */
    memcpy(dev, b, n); dev[n] = 0;
    const char *name = strrchr(dev, '/');
    if (strncmp(dev, "/dev/", 5) || !name) return 1;
    char sys[96];
    snprintf(sys, sizeof sys, "/sys/class/block/%s", name + 1);
    return file_exists(sys);
}

static void write_failed(char *why, size_t n)
{
    snprintf(why, n, "Logger stopped: %s", stick_present() ? "USB write failed" : "USB stick removed");
}

/* ------------------------------------------------------------- #MEAS */
typedef struct {
    int status;                          /* 1 values, 0 measurements off, 2 no new frame, -1 no answer */
    double v[MEAS_CH][MEAS_ITEMS];
    uint32_t mask[MEAS_CH];
    slots_t slots;
} meas_t;

/* (no item masks asked for: the items on the screen are computed anyway,
 * and asking would keep one computed after it left the screen) */
static void meas_get(meas_t *m)
{
    char *a = NULL;
    size_t n = 0;
    memset(m, 0, sizeof *m);
    m->status = -1;
    if (scpi_call("#MEAS", 5, &a, &n, 5000)) return;
    const uint8_t *p = (const uint8_t *)a;
    m->status = n ? p[0] : -1;
    size_t at = 1 + MEAS_CH * MEAS_BLOCK;
    if (m->status == 1 && n < at + 1) m->status = -1;     /* an older nograb.so: no list */
    if (m->status == 1) {
        for (int ch = 0; ch < MEAS_CH; ch++) {
            const uint8_t *b = p + 1 + ch * MEAS_BLOCK;
            m->mask[ch] = b[0] ? (b[1] | b[2] << 8 | b[3] << 16 | (uint32_t)b[4] << 24) : 0;
            for (int i = 0; i < MEAS_ITEMS; i++) memcpy(&m->v[ch][i], b + 5 + 8 * i, 8);
        }
        int k = p[at];
        for (int i = 0; i < k && i < MEAS_SLOTS && at + 2 + 2 * (size_t)i < n; i++) {
            m->slots.ch[m->slots.n] = p[at + 1 + 2 * i];
            m->slots.item[m->slots.n] = p[at + 2 + 2 * i];
            if (m->slots.ch[m->slots.n] < MEAS_CH && m->slots.item[m->slots.n] < MEAS_ITEMS) m->slots.n++;
        }
    }
    free(a);
}

/* ------------------------------------------------------------- the file */
static int next_name(char *path, size_t n)
{
    for (int i = 1; i < 1000; i++) {
        snprintf(path, n, USB_ROOT "/dsomod_log_%03d.csv", i);
        if (!file_exists(path)) return 0;
    }
    return -1;
}

/* is the scope acquiring? 1 yes, 0 stopped, -1 no answer */
static int running(void)
{
    char *a = NULL;
    size_t n = 0;
    if (scpi_call(":RUNning?", 9, &a, &n, 3000)) return -1;
    int on = n >= 2 && a[0] == 'O' && a[1] == 'N';
    int off = n >= 3 && !memcmp(a, "OFF", 3);
    free(a);
    return on ? 1 : off ? 0 : -1;
}

static void header(FILE *f, const slots_t *s)
{
    fputs("time,seconds", f);
    for (int i = 0; i < s->n; i++)
        fprintf(f, ",%s %s (%s)", CH_NAME[s->ch[i]], ITEM_NAME[s->item[i]], ITEM_UNIT[s->item[i]]);
    fputs("\r\n", f);
}

static int row(FILE *f, const slots_t *s, const meas_t *m, double secs, char *line, size_t ln)
{
    char ts[32];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm);
    size_t k = (size_t)snprintf(line, ln, "%s,%.3f", ts, secs);
    for (int i = 0; i < s->n && k < ln; i++) {
        double v = m->v[s->ch[i]][s->item[i]];
        int ok = (m->mask[s->ch[i]] >> s->item[i] & 1) && v == v && v < 1e30 && v > -1e30;
        k += (size_t)(ok ? snprintf(line + k, ln - k, ",%.6g", v) : snprintf(line + k, ln - k, ","));
    }
    return f && fprintf(f, "%s\r\n", line) < 0 ? -1 : 0;
}

/* ------------------------------------------------------------- overlay */
static void show(ovl_t *o, uint32_t rgb, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
static void show(ovl_t *o, uint32_t rgb, const char *fmt, ...)
{
    if (!o) return;
    char text[OVL_COLS];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    ovl_panel_t *p = ovl_begin(o, OVL_P_MEAS);
    uint32_t seq = p->seq;
    memset(p, 0, sizeof *p);
    p->seq = seq;
    ovl_line(p, 0, rgb, "%s", text);
    p->corner = OVL_TR; p->box = OVL_BOX_DIM; p->ttl = 75; p->show = 1;
    p->style = OVL_ST_PROP;
    ovl_end(o, OVL_P_MEAS);
}

/* ------------------------------------------------------------- the loop */
static int run(int bg)
{
    int lk = open(LOG_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "logger: already running\n");
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    lstate_t st = { .running = 1, .pid = (int)getpid(), .every = logger_every() };
    state_write(&st);
    ovl_t *o = ovl_map();
    FILE *f = NULL;
    slots_t cols = {0};
    char path[96] = "", line[1024], why[96] = "";
    long t0 = now_ms(), next = t0, last_sync = t0, last_check = 0;
    int phx_gone = 0, was_running = 1;

    while (!g_stop) {
        long t = now_ms();
        if (t - last_check >= 1000) {                    /* each second, whatever the interval */
            last_check = t;
            if (!stick_present()) { snprintf(why, sizeof why, "Logger stopped: USB stick removed"); break; }
        }
        if (t < next) { nap_ms(next - t > 200 ? 200 : next - t); continue; }
        st.every = logger_every();
        next += st.every * 1000L;
        if (next <= t) next = t + st.every * 1000L;       /* fell behind: no burst */

        int run_now = running();
        meas_t m;
        if (run_now == 0 && !was_running) {
            show(o, ovl_col(OC_TEXT), "LOG %s: %ld rows, scope stopped", path[0] ? path + sizeof USB_ROOT : "-", st.rows);
            continue;
        }
        if (run_now >= 0) meas_get(&m); else m.status = -1;
        if (m.status < 0) {                              /* phoenix stopped (dsomod menu ...) */
            if (++phx_gone == 3 && !bg) fprintf(stderr, "logger: phoenix does not answer, waiting\n");
            continue;
        }
        phx_gone = 0;
        if (m.status == 0) { show(o, ovl_col(OC_WARN), "LOG: measurements are off"); continue; }
        if (m.status == 2) {
            show(o, ovl_col(OC_TEXT), "LOG %s: %ld rows, no new frame", path[0] ? path + sizeof USB_ROOT : "-", st.rows);
            continue;
        }
        if (!m.slots.n) { show(o, ovl_col(OC_WARN), "LOG: no measurement on (Measure>Type)"); continue; }
        if (!f || m.slots.n != cols.n || memcmp(m.slots.ch, cols.ch, (size_t)cols.n) ||
            memcmp(m.slots.item, cols.item, (size_t)cols.n)) {
            if (f && fclose(f)) { f = NULL; write_failed(why, sizeof why); break; }
            f = NULL;
            if (next_name(path, sizeof path)) { snprintf(why, sizeof why, "Logger stopped: no free name on the stick"); break; }
            f = fopen(path, "w");
            if (!f) { snprintf(why, sizeof why, "Logger stopped: cannot write to the stick"); break; }
            cols = m.slots;
            header(f, &cols);
            st.rows = 0;
            snprintf(st.file, sizeof st.file, "%s", path + sizeof USB_ROOT);
            if (!bg) { fprintf(stderr, "logger: %s\n", path); header(stdout, &cols); }
        }
        if (row(f, &cols, &m, (t - t0) / 1000.0, line, sizeof line) || fflush(f)) {
            write_failed(why, sizeof why);
            break;
        }
        if (!bg) { puts(line); fflush(stdout); }
        st.rows++;
        was_running = run_now;
        if (t - last_sync >= 10000) {
            if (fsync(fileno(f))) { write_failed(why, sizeof why); break; }
            last_sync = t;
        }
        state_write(&st);
        show(o, ovl_col(OC_ERR), "LOG %s: %ld rows, every %d s", st.file, st.rows, st.every);
    }
    if (f) {
        fflush(f); fsync(fileno(f));
        if (fclose(f) && !why[0]) write_failed(why, sizeof why);
    }
    sync();
    if (o) ovl_hide(o, OVL_P_MEAS);
    st.running = 0;
    snprintf(st.error, sizeof st.error, "%s", why);
    state_write(&st);
    if (why[0]) {
        char msg[256];
        snprintf(msg, sizeof msg, "%s (%ld row%s%s%s)", why, st.rows, st.rows == 1 ? "" : "s",
                 st.file[0] ? " in " : "", st.file);
        if (bg) toast_post(msg); else fprintf(stderr, "logger: %s\n", msg);
    }
    close(lk);
    return why[0] ? 1 : 0;
}

/* ------------------------------------------------------------- commands */
/* the menu item shows RUNNING: right it after a logger that died */
static void state_fix(void)
{
    lstate_t s;
    if (!state_read(&s) && s.running && !logger_alive()) { s.running = 0; state_write(&s); }
}

int logger_start(void)
{
    lstate_t s;
    if (logger_alive()) {
        state_read(&s);
        printf("Logger is on: %s, %ld rows\n", s.file[0] ? s.file : "no file yet", s.rows);
        return 0;
    }
    state_fix();
    if (!stick_present()) { puts("Logger: no USB stick"); return 1; }
    if (!scpi_available()) { puts("Logger: phoenix's SCPI hook is not running"); return 1; }
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { puts("Logger: cannot start"); return 1; }
    if (p == 0) {
        setsid();
        if (fork() == 0) {               /* (no zombie under a long-lived caller) */
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "logger", "run", "--bg", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    for (int i = 0; i < 30 && (!logger_alive() || state_read(&s) || !s.running); i++) nap_ms(50);
    if (!logger_alive()) {
        state_read(&s);
        printf("%s\n", s.error[0] ? s.error : "Logger: did not start");
        return 1;
    }
    printf("Logger on: a row every %d s to the USB stick\n", logger_every());
    return 0;
}

int logger_stop(void)
{
    lstate_t s;
    if (!logger_alive()) { state_fix(); puts("Logger is off"); return 0; }
    state_read(&s);
    if (s.pid > 1) kill(s.pid, SIGTERM);
    for (int i = 0; i < 40 && logger_alive(); i++) nap_ms(50);
    if (logger_alive()) { puts("Logger: did not stop"); return 1; }
    state_read(&s);
    if (s.file[0]) printf("Logger off: %ld row%s in %s\n", s.rows, s.rows == 1 ? "" : "s", s.file);
    else puts("Logger off: no rows written");
    return 0;
}

int logger_set_every(const char *v)
{
    int e = atoi(v ? v : "");
    size_t i;
    for (i = 0; i < sizeof EVERY / sizeof *EVERY; i++) if (EVERY[i] == e) break;
    if (i == sizeof EVERY / sizeof *EVERY) { puts("usage: dsomod logger every 1|2|5|10|30|60"); return 2; }
    conf_t c = {0};
    conf_load(&c, LOG_CONF);
    conf_set_int(&c, "EVERY", e);
    if (conf_save(&c, LOG_CONF, "# dsomod logger (Measure > Log Every), seconds between rows\n")) {
        puts("Logger: cannot save the setting");
        return 1;
    }
    printf("Logger: a row every %d s%s\n", e, logger_alive() ? " from the next row" : "");
    return 0;
}

int cmd_logger(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "start")) return logger_start();
    if (!strcmp(c, "stop")) return logger_stop();
    if (!strcmp(c, "every")) return logger_set_every(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "run")) return run(argc > 2 && !strcmp(argv[2], "--bg"));
    if (!strcmp(c, "status")) {
        lstate_t s;
        int alive = logger_alive();
        state_read(&s);
        printf("logger: %s, a row every %d s\n", alive ? "on" : "off", logger_every());
        if (s.file[0]) printf("file: " USB_ROOT "/%s, %ld rows%s\n", s.file, s.rows, alive ? "" : " (last run)");
        if (!alive && s.error[0]) printf("last stop: %s\n", s.error);
        return 0;
    }
    fprintf(stderr, "usage: dsomod logger start | stop | status | every N | run\n");
    return 2;
}
