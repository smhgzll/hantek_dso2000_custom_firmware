/* make test-term: dsomod top (src/dsomod/top.c) with a made-up /proc: what it
 * reads, the order of the list, and the picture on a terminal (vt.c).
 * TEST_DIR: a directory of its own; leftovers of an earlier run are overwritten. */
#define TOP_PROC TEST_DIR "/proc"
#include "../../src/dsomod/top.c"
#include "vt.h"
#include <fcntl.h>

static int bad;
static void ok(int c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("%s  ", c ? "ok  " : "FAIL"); vprintf(fmt, ap); printf("\n");
    va_end(ap);
    bad += !c;
}

int read_file(const char *path, char *buf, size_t len)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, len - 1, f);
    fclose(f);
    buf[n] = 0;
    return (int)n;
}

static void wr(const char *name, const char *s, size_t n)
{
    char p[300];
    snprintf(p, sizeof p, "%s/%s", TOP_PROC, name);
    FILE *f = fopen(p, "w");
    if (!f) { perror(p); exit(1); }
    fwrite(s, 1, n, f);
    fclose(f);
}

static void pr(int pid, const char *name, char st, unsigned flags, unsigned long ut, unsigned long stm, long pages, const char *cmd, size_t ncmd)
{
    char b[400], p[300];
    snprintf(p, sizeof p, "%s/%d", TOP_PROC, pid);
    mkdir(p, 0755);
    snprintf(b, sizeof b, "%d (%s) %c 1 1 1 0 -1 %u 10 0 0 0 %lu %lu 5 5 20 0 1 0 1234 5000000 %ld 4294967295 1 1 0\n", pid, name, st, flags, ut, stm, pages);
    snprintf(p, sizeof p, "%d/stat", pid); wr(p, b, strlen(b));
    snprintf(p, sizeof p, "%d/cmdline", pid); wr(p, cmd, ncmd);
}

static void sys(unsigned long user, unsigned long system, unsigned long idle)
{
    char b[200];
    snprintf(b, sizeof b, "cpu  %lu 0 %lu %lu 0 0 0 0 0 0\ncpu0 1 2 3 4\n", user, system, idle);
    wr("stat", b, strlen(b));
}

static char *row(const vt_t *v, int y)
{
    static char b[4][VT_MAXC * 3 + 1];
    static int k;
    char *o = b[k = (k + 1) & 3], *p = o;
    const vtcell_t *c = vt_row(v, y);
    for (int x = 0; c && x < v->w; x++) p += vt_utf8(p, c[x].ch ? c[x].ch : ' ');
    while (p > o && p[-1] == ' ') p--;
    *p = 0;
    return o;
}

static void picture(vt_t *v, int w, int h, int sel, int *first, const char *msg)
{
    static char b[60000];
    int keep = dup(1), f = open(TEST_DIR "/out", O_RDWR | O_CREAT | O_TRUNC, 0644);
    fflush(stdout);
    dup2(f, 1);                                  /* no terminal: draw keeps g_w, g_h */
    g_w = w; g_h = h;
    draw(sel, first, msg, 2);
    dup2(keep, 1); close(keep);
    lseek(f, 0, SEEK_SET);
    ssize_t n = read(f, b, sizeof b);
    close(f);
    vt_free(v);
    vt_init(v, w, h, 50);
    vt_write(v, "\033[?7l", 5);
    vt_write(v, b, n > 0 ? (size_t)n : 0);
}

int main(void)
{
    long kb = sysconf(_SC_PAGESIZE) / 1024;
    mkdir(TEST_DIR, 0755); mkdir(TOP_PROC, 0755);
    const char *MI = "MemTotal:         119852 kB\nMemFree:           40000 kB\nMemAvailable:      70000 kB\nBuffers:            2000 kB\nCached:            28000 kB\nSwapCached:            0 kB\n";
    wr("meminfo", MI, strlen(MI));
    wr("loadavg", "0.52 0.48 0.31 2/61 777\n", 24);
    wr("uptime", "7384.12 100.00\n", 15);
    static const char PHX[] = "/dso/app/phoenix\0-qws", LONG[] = "/usr/bin/a-program-with-a-long-name --with many arguments that do not fit into eighty-eight columns\0";
    sys(1000, 500, 8500);
    pr(1, "init", 'S', 0x400100, 10, 20, 400 / kb, "init", 5);
    pr(2, "kthreadd", 'S', 0x208040, 0, 0, 0, "", 0);
    pr(120, "phoenix", 'S', 0x400100, 40000, 12345, 30720 / kb, PHX, sizeof PHX);
    pr(130, "a (b) c) d", 'R', 0x400100, 5, 5, 2048 / kb, "odd\nname\033[2J", 12);
    pr(140, "long", 'S', 0x400100, 360000, 6000, 1024 / kb, LONG, sizeof LONG);
    sample();
    ok(g_n == 5, "%d processes", g_n);
    sys(1150, 550, 8800);                        /* +150 user, +50 system, +300 idle */
    pr(120, "phoenix", 'S', 0x400100, 40100, 12395, 30720 / kb, PHX, sizeof PHX);
    pr(130, "a (b) c) d", 'R', 0x400100, 30, 5, 2048 / kb, "odd\nname\033[2J", 12);
    sample();

    static proc_t *l[MAXP];
    int n = shown(l);
    ok(n == 4, "%d without the kernel's own thread", n);
    ok(l[0]->pid == 120 && l[0]->cpu == 300, "phoenix first with %d.%d %% (150 of 500 ticks)", l[0]->cpu / 10, l[0]->cpu % 10);
    ok(l[1]->pid == 130 && l[1]->cpu == 50 && !strcmp(l[1]->name, "a (b) c) d"), "a name with brackets: \"%s\", %d.%d %%", l[1]->name, l[1]->cpu / 10, l[1]->cpu % 10);
    ok(!strcmp(l[1]->cmd, "odd name [2J"), "no control characters in a command: \"%s\"", l[1]->cmd);
    ok(!strcmp(l[0]->cmd, "/dso/app/phoenix -qws"), "the command: \"%s\"", l[0]->cmd);
    ok(l[0]->rss == 30720 && l[0]->ticks == 52495, "%ld KB, %lu ticks", l[0]->rss, l[0]->ticks);
    g_sort = 't'; shown(l); ok(l[0]->pid == 140, "by time: %d first", l[0]->pid);
    g_sort = 'p'; shown(l); ok(l[0]->pid == 1 && l[3]->pid == 140, "by PID: %d ... %d", l[0]->pid, l[3]->pid);
    g_sort = 'm'; shown(l); ok(l[0]->pid == 120 && l[1]->pid == 130, "by memory: %d, %d", l[0]->pid, l[1]->pid);
    g_sort = 'c'; g_all = 1; n = shown(l); ok(n == 5, "with the kernel's: %d", n);

    vt_t v;
    memset(&v, 0, sizeof v);
    int first = 0;
    g_all = 0;
    picture(&v, 88, 25, 0, &first, "");
    ok(strstr(row(&v, 1), "40.0 %  user 30 system 10") != NULL, "%s", row(&v, 1));
    ok(strstr(row(&v, 2), "48.6 of 117 MB  cache 29") != NULL, "%s", row(&v, 2));
    ok(strstr(row(&v, 3), "5 processes, 1 running   load 0.52 0.48 0.31   up 2h 03m") != NULL, "%s", row(&v, 3));
    ok(!strcmp(row(&v, 5), "   PID USER   S    CPU%  RAM MB    TIME  COMMAND"), "%s", row(&v, 5));
    ok(!strncmp(row(&v, 6), "   120 ", 7), "%s", row(&v, 6));
    ok(!strcmp(row(&v, 6) + 16, "   30.0    30.0    8:44  /dso/app/phoenix -qws"), "the columns under their names");
    ok(strstr(row(&v, 8), " 1h01m  /usr/bin/a-program") || strstr(row(&v, 9), " 1h01m  /usr/bin/a-program"), "an hour and more: 1h01m");
    const vtcell_t *c = vt_row(&v, 6);
    int rev = 0;
    for (int x = 0; x < 88; x++) rev += (c[x].at & VA_REV) != 0;
    ok(rev == 88, "the chosen line is marked over all %d columns", rev);
    for (int y = 7; y < 10; y++) if (strstr(row(&v, y), "a-program")) ok(strlen(row(&v, y)) == 88, "a long command ends at the edge: \"...%s\"", row(&v, y) + 70);
    ok(!strncmp(row(&v, 24), " q  quit", 8), "the keys in the last row: %s", row(&v, 24));
    picture(&v, 60, 8, 140, &first, "Hello");
    ok(strstr(row(&v, 6), "   140 ") != NULL && first > 0, "a small terminal: the list moved to the chosen one: %s", row(&v, 6));
    ok(!strcmp(row(&v, 7), "Hello"), "the message in place of the keys");
    vt_free(&v);

    const char *K = "q\033[A\033[6~\033OB\033[1;5H\033", *e = K + strlen(K);
    static const int WANT[] = { 'q', 1065, 1006, 1066, 1072, 27 };
    for (int i = 0; i < 6; i++) { int k = key(&K, e); ok(k == WANT[i], "key %d", k); }
    printf("%s\n", bad ? "FAILED" : "all passed");
    return bad != 0;
}
