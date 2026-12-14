/* bench.c - dsomod bench: what phoenix costs on this CPU with each
 * renderer, and what the spectrum analyzer's job costs
 * (docs/BENCHMARKS.md#dsomod-bench).
 *
 *   dsomod bench [SECONDS]            Renderer Stock, then dsomod, SECONDS each
 *                                     (default 20), then the setting as it was
 *   dsomod bench now [SECONDS]        as it is, nothing switched
 *   dsomod bench spectrum [SECONDS]   the spectrum analyzer off, then on (CH1)
 *
 * It reads /proc (CPU time, memory) and the files nograb.so writes every
 * 5 s (UI_STATS, WAVE_STATS, THEME_STATS). It switches through the same
 * settings as Display > Renderer and Math > Spectrum, and puts them back,
 * also on Ctrl-C. Each run prints one line of KEY=VALUE; "-" is a value
 * that was not there (a stats file older than the run, no spectrum job).
 * A shell command: it takes a minute, so it is no menu item.
 */
#include "spec.h"
#include "theme.h"
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SETTLE_S 7          /* after a switch: the repaint, a fresh stats window */

static volatile sig_atomic_t g_stop;

static void on_signal(int s) { (void)s; g_stop = 1; }

/* 1: slept it all; 0: stopped */
static int wait_s(int s)
{
    for (int i = 0; i < s * 4 && !g_stop; i++) usleep(250000);
    return !g_stop;
}

typedef struct { unsigned long long ut, st, tot, idle; int ok; } snap_t;

/* utime and stime of a process, the CPU's total and idle ticks */
static void snap(int pid, snap_t *s)
{
    char p[40], b[1024];
    memset(s, 0, sizeof *s);
    if (read_file("/proc/stat", b, sizeof b) > 0 && !strncmp(b, "cpu ", 4)) {
        unsigned long long v[8] = { 0 };
        sscanf(b + 4, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
               &v[6], &v[7]);
        for (int i = 0; i < 8; i++) s->tot += v[i];
        s->idle = v[3] + v[4];
    }
    if (pid <= 0) return;
    snprintf(p, sizeof p, "/proc/%d/stat", pid);
    if (read_file(p, b, sizeof b) <= 0) return;
    char *q = strrchr(b, ')');           /* the name may hold spaces */
    if (!q) return;
    /* after ") ": state ppid pgrp session tty tpgid flags minflt cminflt
     * majflt cmajflt utime stime */
    if (sscanf(q + 2, "%*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %llu %llu", &s->ut, &s->st) == 2) s->ok = 1;
}

/* a process's share of all CPU time between two snapshots, in % */
static double pct(unsigned long long a, unsigned long long b, const snap_t *s0, const snap_t *s1)
{
    unsigned long long d = s1->tot - s0->tot;
    return d ? 100.0 * (double)(b - a) / (double)d : 0;
}

/* VmRSS, VmHWM, VmData in KB */
static void mem(int pid, long *rss, long *hwm, long *data)
{
    char p[40], b[2048];
    *rss = *hwm = *data = -1;
    snprintf(p, sizeof p, "/proc/%d/status", pid);
    if (read_file(p, b, sizeof b) <= 0) return;
    char *q;
    if ((q = strstr(b, "VmRSS:"))) *rss = atol(q + 6);
    if ((q = strstr(b, "VmHWM:"))) *hwm = atol(q + 6);
    if ((q = strstr(b, "VmData:"))) *data = atol(q + 7);
}

/* resident KB of the nograb.so mappings and of the heap (smaps) */
static void smaps(int pid, long *shim, long *heap)
{
    char p[40], line[256];
    *shim = *heap = -1;
    snprintf(p, sizeof p, "/proc/%d/smaps", pid);
    FILE *f = fopen(p, "r");
    if (!f) return;
    int cur = 0;                         /* 1 nograb.so, 2 heap */
    *shim = *heap = 0;
    while (fgets(line, sizeof line, f)) {
        if (strchr(line, '-') && strchr(line, ':') && line[0] != ' ' &&
            ((line[0] >= '0' && line[0] <= '9') || (line[0] >= 'a' && line[0] <= 'f'))) {
            cur = strstr(line, "nograb.so") ? 1 : strstr(line, "[heap]") ? 2 : 0;
        } else if (cur && !strncmp(line, "Rss:", 4)) {
            *(cur == 1 ? shim : heap) += atol(line + 4);
        }
    }
    fclose(f);
}

/* KEY's value in a stats file written at or after t0; "-" otherwise */
static void stat_kv(const char *path, time_t t0, const char *key, char *out, size_t n)
{
    char b[512], k[40];
    struct stat sb;
    snprintf(out, n, "-");
    if (stat(path, &sb) || sb.st_mtime < t0 || read_file(path, b, sizeof b) <= 0) return;
    snprintf(k, sizeof k, "%s=", key);
    for (char *q = b; (q = strstr(q, k)); q++) {
        if (q != b && q[-1] != ' ') continue;
        q += strlen(k);
        size_t i = 0;
        while (q[i] && q[i] != ' ' && q[i] != '\n' && i + 1 < n) { out[i] = q[i]; i++; }
        out[i] = 0;
        return;
    }
}

static int job_pid(void)
{
    char b[2048];
    if (!spec_busy() || read_file(SPEC_LAST, b, sizeof b) <= 0) return 0;
    char *q = strstr(b, "PID=");
    return q && (q == b || q[-1] == '\n') ? atoi(q + 4) : 0;
}

/* settle, measure SECS, print one line; 0 ok, 1 stopped or phoenix gone */
static int run(const char *name, int secs, int spectrum)
{
    if (!wait_s(SETTLE_S)) return 1;
    int pid = phoenix_pid();
    if (!pid) { printf("run=%s phoenix is not running\n", name); return 1; }
    int job = spectrum ? job_pid() : 0;
    time_t t0 = time(NULL);
    snap_t a, b, ja, jb;
    snap(pid, &a);
    if (job) snap(job, &ja);
    if (!wait_s(secs)) return 1;
    snap(pid, &b);
    if (job) snap(job, &jb);
    if (!a.ok || !b.ok || phoenix_pid() != pid) { printf("run=%s phoenix restarted while measuring\n", name); return 1; }
    long rss, hwm, data, shim, heap;
    mem(pid, &rss, &hwm, &data);
    smaps(pid, &shim, &heap);
    char paints[16], pavg[16], pmax[16], fps[16], savg[16], eavg[16], fx[16], caps[16], cms[16], gavg[16], gmax[16];
    stat_kv(UI_STATS, t0, "paints", paints, sizeof paints);
    stat_kv(UI_STATS, t0, "paint_avg_us", pavg, sizeof pavg);
    stat_kv(UI_STATS, t0, "paint_max_us", pmax, sizeof pmax);
    stat_kv(WAVE_STATS, t0, "fps", fps, sizeof fps);
    stat_kv(WAVE_STATS, t0, "stock_avg_us", savg, sizeof savg);
    stat_kv(WAVE_STATS, t0, "engine_avg_us", eavg, sizeof eavg);
    stat_kv(THEME_STATS, t0, "fx_avg_us", fx, sizeof fx);
    stat_kv(PACE_STATS, t0, "captures_s", caps, sizeof caps);
    stat_kv(PACE_STATS, t0, "cpu_ms_per_capture", cms, sizeof cms);
    stat_kv(PACE_STATS, t0, "gap_avg_ms", gavg, sizeof gavg);
    stat_kv(PACE_STATS, t0, "gap_max_ms", gmax, sizeof gmax);
    unsigned long long dt = b.tot - a.tot;
    printf("run=%s secs=%d phoenix_cpu=%.1f user=%.1f sys=%.1f busy=%.1f rss_kb=%ld hwm_kb=%ld data_kb=%ld "
           "shim_kb=%ld heap_kb=%ld paints_5s=%s paint_avg_us=%s paint_max_us=%s trace_fps=%s "
           "stock_avg_us=%s engine_avg_us=%s fx_avg_us=%s captures_s=%s cpu_ms_per_capture=%s gap_avg_ms=%s gap_max_ms=%s",
           name, secs, pct(a.ut + a.st, b.ut + b.st, &a, &b), pct(a.ut, b.ut, &a, &b), pct(a.st, b.st, &a, &b),
           dt ? 100.0 * (double)(dt - (b.idle - a.idle)) / (double)dt : 0, rss, hwm, data, shim, heap, paints, pavg,
           pmax, fps, savg, eavg, fx, caps, cms, gavg, gmax);
    if (spectrum) {
        long jr = -1, jh, jd;
        if (job && ja.ok && jb.ok) mem(job, &jr, &jh, &jd);
        if (job && ja.ok && jb.ok && jr >= 0)
            printf(" job_cpu=%.1f job_rss_kb=%ld job_hwm_kb=%ld", pct(ja.ut + ja.st, jb.ut + jb.st, &ja, &jb), jr, jh);
        else
            printf(" job_cpu=- job_rss_kb=- job_hwm_kb=-");
    }
    putchar('\n');
    fflush(stdout);
    return 0;
}

/* spec_switch prints for the menu; keep the KEY=VALUE lines alone */
static int spectrum_set(const char *v)
{
    fflush(stdout);
    int keep = dup(1), nul = open("/dev/null", O_WRONLY | O_CLOEXEC);
    if (nul >= 0) dup2(nul, 1);
    int r = spec_switch(v);
    fflush(stdout);
    if (keep >= 0) { dup2(keep, 1); close(keep); }
    if (nul >= 0) close(nul);
    return r;
}

static void header(const char *what, int secs)
{
    char la[64] = "?";
    if (read_file("/proc/loadavg", la, sizeof la) > 0) la[strcspn(la, "\n")] = 0;
    printf("# dsomod bench %s: %d s each after %d s to settle; CPU in %% of all CPU time; load %s\n", what, secs,
           SETTLE_S, la);
    fflush(stdout);
}

int cmd_bench(int argc, char **argv)
{
    const char *what = "renderer";
    int a = 1, secs = 20;
    if (argc > 1 && (!strcmp(argv[1], "now") || !strcmp(argv[1], "spectrum") || !strcmp(argv[1], "renderer"))) {
        what = argv[1];
        a = 2;
    }
    if (argc > a) secs = atoi(argv[a]);
    if (argc > a + 1 || secs < 10 || secs > 600) {
        fprintf(stderr, "usage: dsomod bench [renderer|now|spectrum] [SECONDS 10..600]\n");
        return 2;
    }
    if (!phoenix_pid()) { puts("phoenix is not running"); return 1; }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);

    if (!strcmp(what, "now")) {
        header("now", secs);
        return run("now", secs, 0);
    }
    if (!strcmp(what, "spectrum")) {
        if (!feature_on("SPECTRUM")) { puts("the SPECTRUM feature is off (dsomod feature on SPECTRUM)"); return 1; }
        header("spectrum", secs);
        if (spec_busy()) return run("spectrum-was-on", secs, 1);
        int r = run("spectrum-off", secs, 1);
        if (r) return r;
        if (spectrum_set("1")) { puts("# the spectrum analyzer did not start (dsomod spectrum on)"); return 1; }
        r = run("spectrum-ch1", secs, 1);
        spectrum_set("0");
        return r;
    }
    /* Display > Renderer: ENGINE= in theme.conf; nograb.so follows it */
    conf_t c = { 0 };
    conf_load(&c, THEME_CONF);
    char was[16];
    snprintf(was, sizeof was, "%s", conf_get(&c, "ENGINE", "theme"));
    header("renderer", secs);
    int r = 0;
    static const char *const eng[] = { "stock", "dsomod" };
    for (int i = 0; i < 2 && !r; i++) {
        if (theme_engine_set(eng[i])) { printf("cannot write %s\n", THEME_CONF); r = 1; break; }
        r = run(eng[i], secs, 0);
    }
    if (theme_engine_set(was)) printf("cannot put Renderer %s back in %s\n", was, THEME_CONF);
    else printf("# Renderer %s again\n", was);
    return r;
}
