/* top.c - dsomod top: what runs on the scope, how much of the processor and
 * the memory it takes, and a way to end it. For the Terminal (the scope's
 * screen, the web page) and SSH. docs/TERMINAL.md
 *
 *   dsomod top [-d SECONDS]          live; h shows the keys
 *   dsomod top -b [-n TIMES]         plain text, for a file or a pipe
 *
 * Everything comes from /proc. CPU % is a part of the whole processor over
 * the last interval, memory is what a process has in RAM (RSS; pages that
 * several share count for each). Kernel threads are left out until "a".
 */
#include "dsomod.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>

#define MAXP 1024
#ifndef TOP_PROC
#define TOP_PROC "/proc"                                /* tests/term/top_test.c has its own */
#endif
typedef struct {
    int pid, ppid, nice, kthread, uid;
    char state, name[20], cmd[160];
    unsigned long ticks;                /* processor time, 1/100 s */
    long rss;                           /* KB */
    int cpu;                            /* 1/10 % */
} proc_t;

static proc_t g_p[MAXP], g_old[MAXP];
static int g_n, g_nold;
static unsigned long g_cpu[5], g_cpu_old[5];            /* user + nice, system + irq, idle, iowait, all */
static long g_mt, g_mfree, g_mcache, g_mavail;          /* KB */
static int g_sort = 'c', g_all, g_w = 80, g_h = 24, g_tty;
static struct termios g_tc;
static char *g_o;                                       /* one screen */
static size_t g_on, g_oc;

static void put(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void put(const char *fmt, ...)
{
    char b[700];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof b - 1) n = sizeof b - 1;
    if (g_on + (size_t)n > g_oc) {
        size_t c = g_oc ? g_oc * 2 : 16384;
        char *o = realloc(g_o, c);
        if (!o) return;
        g_o = o; g_oc = c;
    }
    memcpy(g_o + g_on, b, (size_t)n);
    g_on += (size_t)n;
}

/* ------------------------------------------------------------------- /proc */
static long field(const char *buf, const char *key)
{
    const char *p = strstr(buf, key);
    return p ? atol(p + strlen(key)) : 0;
}

static int by_pid(const void *a, const void *b) { return ((const proc_t *)a)->pid - ((const proc_t *)b)->pid; }
static int by_key(const void *a, const void *b)
{
    const proc_t *x = a, *y = b;
    int d = 0;
    if (g_sort == 'c') d = y->cpu - x->cpu;
    if (g_sort == 'm' || (g_sort == 'c' && !d)) d = y->rss > x->rss ? 1 : y->rss < x->rss ? -1 : 0;
    if (g_sort == 't') d = y->ticks > x->ticks ? 1 : y->ticks < x->ticks ? -1 : 0;
    return d ? d : x->pid - y->pid;
}

static int one(int pid, proc_t *p)
{
    char path[200], b[1024];
    memset(p, 0, sizeof *p);
    p->pid = pid;
    snprintf(path, sizeof path, TOP_PROC "/%d/stat", pid);
    if (read_file(path, b, sizeof b) <= 0) return -1;
    char *l = strchr(b, '('), *r = strrchr(b, ')');      /* a name may hold spaces and brackets */
    if (!l || !r || r < l) return -1;
    snprintf(p->name, sizeof p->name, "%.*s", (int)(r - l - 1), l + 1);
    unsigned long ut = 0, st = 0, flags = 0;
    long nice = 0, rss = 0;
    if (sscanf(r + 1, " %c %d %*d %*d %*d %*d %lu %*u %*u %*u %*u %lu %lu %*d %*d %*d %ld %*d %*d %*u %*u %ld",
               &p->state, &p->ppid, &flags, &ut, &st, &nice, &rss) < 7) return -1;
    p->ticks = ut + st;
    p->nice = (int)nice;
    p->rss = rss * (sysconf(_SC_PAGESIZE) / 1024);
    p->kthread = (flags & 0x00200000) != 0;               /* PF_KTHREAD */
    struct stat sb;
    snprintf(path, sizeof path, TOP_PROC "/%d", pid);
    if (!stat(path, &sb)) p->uid = (int)sb.st_uid;
    snprintf(path, sizeof path, TOP_PROC "/%d/cmdline", pid);
    FILE *f = fopen(path, "r");
    size_t n = f ? fread(p->cmd, 1, sizeof p->cmd - 1, f) : 0;
    if (f) fclose(f);
    while (n && !p->cmd[n - 1]) n--;
    for (size_t i = 0; i < n; i++) if ((unsigned char)p->cmd[i] < 0x20 || p->cmd[i] == 0x7f) p->cmd[i] = ' ';
    p->cmd[n] = 0;
    if (!n) snprintf(p->cmd, sizeof p->cmd, "[%s]", p->name);
    return 0;
}

static void sample(void)
{
    static char b[8192];
    memcpy(g_old, g_p, (size_t)g_n * sizeof *g_p);
    g_nold = g_n;
    qsort(g_old, (size_t)g_nold, sizeof *g_old, by_pid);
    memcpy(g_cpu_old, g_cpu, sizeof g_cpu_old);
    unsigned long v[8] = { 0 };
    if (read_file(TOP_PROC "/stat", b, sizeof b) > 0)
        sscanf(b, "cpu %lu %lu %lu %lu %lu %lu %lu %lu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
    g_cpu[0] = v[0] + v[1]; g_cpu[1] = v[2] + v[5] + v[6] + v[7]; g_cpu[2] = v[3]; g_cpu[3] = v[4];
    g_cpu[4] = g_cpu[0] + g_cpu[1] + g_cpu[2] + g_cpu[3];
    if (read_file(TOP_PROC "/meminfo", b, sizeof b) > 0) {
        g_mt = field(b, "MemTotal:"); g_mfree = field(b, "MemFree:");
        g_mcache = field(b, "Buffers:") + field(b, "\nCached:") + field(b, "SReclaimable:");
        g_mavail = strstr(b, "MemAvailable:") ? field(b, "MemAvailable:") : g_mfree + g_mcache;
    }
    g_n = 0;
    DIR *d = opendir(TOP_PROC);
    struct dirent *e;
    long all = (long)(g_cpu[4] - g_cpu_old[4]);
    while (d && (e = readdir(d)) && g_n < MAXP) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        proc_t *p = &g_p[g_n];
        if (one(atoi(e->d_name), p)) continue;
        const proc_t *o = bsearch(p, g_old, (size_t)g_nold, sizeof *g_old, by_pid);
        if (o && all > 0 && p->ticks >= o->ticks) p->cpu = (int)((p->ticks - o->ticks) * 1000 / (unsigned long)all);
        g_n++;
    }
    if (d) closedir(d);
}

/* ----------------------------------------------------------------- showing */
static int shown(proc_t **l)                             /* the list in its order */
{
    qsort(g_p, (size_t)g_n, sizeof *g_p, by_key);
    int n = 0;
    for (int i = 0; i < g_n; i++) if (g_all || !g_p[i].kthread) l[n++] = &g_p[i];
    return n;
}

/* a bar of coloured spaces (block letters show seams in a browser); parts in 1/1000 of the whole */
static void meter(const char *name, int w, const int *part, const char *const *col, int n, const char *text)
{
    put("  \033[1;36m%-4s\033[0m", name);
    int at = 0, sum = 0;
    for (int k = 0; k < n; k++) {
        sum += part[k];
        int to = (sum * w + 500) / 1000;
        if (to > w) to = w;
        put("\033[%sm", col[k]);
        for (; at < to; at++) put(" ");
    }
    put("\033[100m");
    for (; at < w; at++) put(" ");
    put("\033[0m %s\033[K\r\n", text);
}

static void line(const proc_t *p, int sel, int w)
{
    char t[24], who[12];
    unsigned long s = p->ticks / 100;
    if (s >= 3600) snprintf(t, sizeof t, "%luh%02lum", s / 3600, s / 60 % 60);
    else snprintf(t, sizeof t, "%lu:%02lu", s / 60, s % 60);
    if (p->uid == 0) snprintf(who, sizeof who, "root"); else snprintf(who, sizeof who, "%d", p->uid);
    int room = w - 41;
    if (sel) put("\033[7m");
    else if (p->kthread) put("\033[90m");
    put("%6d %-6.6s %c ", p->pid, who, p->state);
    if (!sel && p->cpu >= 200) put("\033[1;31m"); else if (!sel && p->cpu >= 50) put("\033[33m");
    put("%5d.%d", p->cpu / 10, p->cpu % 10);
    if (!sel && !p->kthread) put("\033[0m");
    put(" %5ld.%ld %7s  ", p->rss / 1024, p->rss % 1024 * 10 / 1024, t);
    /* cut between characters, not inside one */
    int n = (int)strlen(p->cmd);
    if (n > room) { n = room; while (n > 0 && (p->cmd[n] & 0xc0) == 0x80) n--; }
    put("%.*s", n > 0 ? n : 0, p->cmd);
    if (sel) put("%*s", room > n ? room - n : 0, "");
    put("\033[0m%s\r\n", sel || n >= room ? "" : "\033[K");   /* after a full line it would take the last letter */
}

/* sel_pid: the chosen process; 0 = none chosen, the mark stays on the first row */
static void draw(int sel_pid, int *first, const char *msg, int secs)
{
    static proc_t *l[MAXP];
    struct winsize ws;
    if (!ioctl(1, TIOCGWINSZ, &ws) && ws.ws_col > 0 && ws.ws_row > 0) { g_w = ws.ws_col; g_h = ws.ws_row; }
    int n = shown(l), sel = 0, run = 0;
    for (int i = 0; i < n; i++) if (l[i]->pid == sel_pid) sel = i;
    for (int i = 0; i < g_n; i++) run += g_p[i].state == 'R';
    int rows = g_h - 7;                                  /* six lines above the list, the keys below */
    if (rows < 1) rows = 1;
    if (sel < *first) *first = sel;
    if (sel >= *first + rows) *first = sel - rows + 1;
    if (*first > n - rows) *first = n - rows > 0 ? n - rows : 0;

    char load[64] = "", up[64] = "", t[96];
    read_file(TOP_PROC "/loadavg", load, sizeof load);
    read_file(TOP_PROC "/uptime", up, sizeof up);
    char *sp = load;
    for (int k = 0; *sp && k < 3; sp++) if (*sp == ' ' && ++k == 3) break;
    *sp = 0;
    long u = atol(up), all = (long)(g_cpu[4] - g_cpu_old[4]);
    if (all < 1) all = 1;
    g_on = 0;
    put("\033[H");
    put("\033[K\r\n");
    int cp[2] = { (int)((g_cpu[0] - g_cpu_old[0]) * 1000 / (unsigned long)all), (int)((g_cpu[1] - g_cpu_old[1]) * 1000 / (unsigned long)all) };
    static const char *const CC[2] = { "42", "41" };
    int bw = g_w - 44;
    if (bw < 10) bw = 10;
    if (bw > 60) bw = 60;
    snprintf(t, sizeof t, "%d.%d %%  \033[32muser\033[0m %d \033[31msystem\033[0m %d", (cp[0] + cp[1]) / 10, (cp[0] + cp[1]) % 10, cp[0] / 10, cp[1] / 10);
    meter("CPU", bw, cp, CC, 2, t);
    if (g_mt > 0) {
        long used = g_mt - g_mavail, cache = g_mavail - g_mfree;
        int mp[2] = { (int)(used * 1000LL / g_mt), cache > 0 ? (int)(cache * 1000LL / g_mt) : 0 };
        static const char *const MC[2] = { "42", "44" };
        snprintf(t, sizeof t, "%ld.%ld of %ld MB  \033[34mcache\033[0m %ld", used / 1024, used % 1024 * 10 / 1024, g_mt / 1024, cache / 1024);
        meter("Mem", bw, mp, MC, 2, t);
    }
    put("  %d processes, %d running   load %s   up %ldh %02ldm\033[K\r\n\033[K\r\n", g_n, run, load, u / 3600, u / 60 % 60);
#define HEAD(k) (g_sort == k ? "\033[97;44m" : ""), (g_sort == k ? "\033[30;46m" : "")
    put("\033[30;46m  %s PID%s USER   S   %s CPU%%%s  %sRAM MB%s   %s TIME%s  COMMAND", HEAD('p'), HEAD('c'), HEAD('m'), HEAD('t'));
    for (int i = 48; i < g_w; i++) put(" ");             /* COMMAND starts in column 41 */
    put("\033[0m\r\n");
    for (int i = 0; i < rows; i++) {
        if (*first + i < n) line(l[*first + i], *first + i == sel, g_w);
        else put("\033[K\r\n");
    }
    if (msg && msg[0]) put("\033[1;33m%.*s\033[0m\033[K", g_w - 1, msg);
    else {
        snprintf(t, sizeof t, "every %d s", secs);
        put("\033[7m q \033[0m quit  \033[7m k \033[0m end  \033[7m c m t p \033[0m order  \033[7m a \033[0m %s  \033[7m + - \033[0m %s\033[K",
            g_all ? "hide kernel" : "all", t);
    }
    for (size_t o = 0; o < g_on; ) {
        ssize_t k = write(1, g_o + o, g_on - o);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        o += (size_t)k;
    }
}

static void batch(int times, int secs)
{
    static proc_t *l[MAXP];
    for (int r = 0; r < times; r++) {
        if (r) { sleep((unsigned)secs); sample(); }
        int n = shown(l);
        long all = (long)(g_cpu[4] - g_cpu_old[4]), idle = (long)(g_cpu[2] - g_cpu_old[2] + g_cpu[3] - g_cpu_old[3]);
        printf("cpu %ld%%, memory %ld of %ld MB, %d processes\n%6s %-6s S %6s %7s %7s  COMMAND\n", all > 0 ? 100 - idle * 100 / all : 0,
               (g_mt - g_mavail) / 1024, g_mt / 1024, g_n, "PID", "USER", "CPU%", "RAM MB", "TIME");
        for (int i = 0; i < n; i++)
            printf("%6d %-6d %c %4d.%d %5ld.%ld %4lu:%02lu  %s\n", l[i]->pid, l[i]->uid, l[i]->state, l[i]->cpu / 10, l[i]->cpu % 10,
                   l[i]->rss / 1024, l[i]->rss % 1024 * 10 / 1024, l[i]->ticks / 6000, l[i]->ticks / 100 % 60, l[i]->cmd);
        fflush(stdout);
    }
}

/* -------------------------------------------------------------------- keys */
static volatile sig_atomic_t g_quit, g_resize;
static void on_sig(int s) { if (s == SIGWINCH) g_resize = 1; else g_quit = s; }

static void tty(int on)
{
    static const char IN[] = "\033[?1049h\033[?25l\033[?7l\033[2J", OUT[] = "\033[?7h\033[?25h\033[?1049l";
    if (on) {
        struct termios t;
        if (tcgetattr(0, &g_tc)) return;
        t = g_tc;
        t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
        t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
        tcsetattr(0, TCSANOW, &t);
        g_tty = 1;
        if (write(1, IN, sizeof IN - 1) < 0) {}
    } else if (g_tty) {
        if (write(1, OUT, sizeof OUT - 1) < 0) {}
        tcsetattr(0, TCSANOW, &g_tc);
        g_tty = 0;
    }
}

/* one key: a letter, or the last letter / number of an escape sequence + 1000 */
static int key(const char **p, const char *e)
{
    int c = (unsigned char)*(*p)++;
    if (c != 27) return c;
    if (*p >= e || (**p != '[' && **p != 'O')) return 27;
    (*p)++;
    int n = 0;
    while (*p < e) {
        c = (unsigned char)*(*p)++;
        if (isdigit(c)) n = n * 10 + c - '0';
        else if (c == ';') n = 0;
        else return c == '~' ? 1000 + n : 1000 + c;
    }
    return 0;
}

int cmd_top(int argc, char **argv)
{
    int secs = 2, plain = 0, times = 1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-b")) plain = 1;
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) secs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) times = atoi(argv[++i]);
        else {
            fprintf(stderr, "usage: dsomod top [-d SECONDS]   what runs on the scope; h: the keys\n"
                            "       dsomod top -b [-n TIMES]  as plain text\n");
            return 2;
        }
    }
    if (secs < 1) secs = 1;
    if (secs > 60) secs = 60;
    sample();
    usleep(400000);                                      /* CPU % needs two looks */
    sample();
    if (plain || !isatty(0) || !isatty(1)) { batch(times < 1 ? 1 : times, secs); return 0; }

    static const char HELP[] = "c CPU  m memory  t time  p PID   arrows: choose   k: end it   a: all   q: quit";
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sig;
    sigaction(SIGINT, &sa, NULL); sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL); sigaction(SIGWINCH, &sa, NULL);
    tty(1);
    int sel = 0, first = 0, ask = 0;
    char msg[200] = "";
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    long long next = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 + secs * 1000, msg_until = 0;
    while (!g_quit) {
        draw(sel, &first, msg, secs);
        clock_gettime(CLOCK_MONOTONIC, &ts);
        long long now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
        struct pollfd pf = { 0, POLLIN, 0 };
        int r = poll(&pf, 1, next > now ? (int)(next - now) : 0);
        clock_gettime(CLOCK_MONOTONIC, &ts);
        now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
        if (msg[0] && !ask && now > msg_until) msg[0] = 0;
        if (g_resize) { g_resize = 0; if (write(1, "\033[2J", 4) < 0) {} }
        if (now >= next) { sample(); next = now + secs * 1000; }
        if (r <= 0) continue;
        char b[64];
        ssize_t n = read(0, b, sizeof b);
        if (n <= 0) break;                               /* the terminal is gone */
        for (const char *p = b, *e = b + n; p < e; ) {
            int k = key(&p, e);
            if (ask) {                                   /* "End ... ?" */
                int how = k == 'y' || k == 'Y' ? SIGTERM : k == '9' ? SIGKILL : 0;
                if (!how) msg[0] = 0;
                else if (kill(ask, how)) snprintf(msg, sizeof msg, "%d: %s", ask, strerror(errno));
                else snprintf(msg, sizeof msg, "Told %d to end%s", ask, how == SIGKILL ? " at once" : "");
                msg_until = now + 3000;
                ask = 0;
                next = now + 300;
                continue;
            }
            static proc_t *l[MAXP];
            int cnt = shown(l), at = 0, page = g_h - 8;
            for (int i = 0; i < cnt; i++) if (l[i]->pid == sel) at = i;
            switch (k) {
            case 'q': case 'Q': case 27: case 3: case 1021: g_quit = 1; break;
            case 1000 + 'A': at--; break;
            case 1000 + 'B': at++; break;
            case 1005: at -= page; break;
            case 1006: at += page; break;
            case 1000 + 'H': case 1001: sel = first = 0; continue;
            case 1000 + 'F': case 1004: at = cnt - 1; break;
            case 'c': case 'm': case 't': case 'p': g_sort = k; sel = first = 0; continue;
            case 'a': g_all = !g_all; sel = first = 0; continue;
            case '+': if (secs < 60) secs++; continue;
            case '-': if (secs > 1) secs--; continue;
            case 'h': case '?': snprintf(msg, sizeof msg, "%s", HELP); msg_until = now + 10000; continue;
            case 'k': case 1003: case 1020:
                if (at >= cnt) break;
                if (l[at]->pid == 1 || l[at]->kthread) { snprintf(msg, sizeof msg, "%s belongs to the system: it stays", l[at]->name); msg_until = now + 3000; break; }
                ask = l[at]->pid;
                snprintf(msg, sizeof msg, "End %s (%d)%s?  y: yes   9: at once   any other key: no", l[at]->name, ask,
                         !strcmp(l[at]->name, "phoenix") ? ", the scope's screen (it starts again by itself)" : ask == getpid() ? ", this list" : "");
                break;
            }
            if (at >= cnt) at = cnt - 1;
            if (at < 0) at = 0;
            if (cnt && !ask) sel = l[at]->pid;
        }
    }
    tty(0);
    free(g_o);
    return g_quit > 1 ? 128 + g_quit : 0;
}
