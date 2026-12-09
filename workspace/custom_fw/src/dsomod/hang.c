/* hang.c - notice a phoenix that still runs but no longer works
 * (docs/RECOVERY.md, B7). Called by the phoenix watchdog (watchdog.c).
 *
 * phoenix's main thread is its UI thread. It spends its life in libanolis's
 * event loop, which waits in select() with a 10 ms timeout for the keypad and
 * a wake pipe: about 100 voluntary context switches a second, more while it
 * draws. A main thread that is deadlocked (a futex), spins without sleeping,
 * or is stopped (SIGSTOP, a debugger) makes none. So this reads
 * voluntary_ctxt_switches from /proc/<pid>/task/<pid>/status. No change for HANG_SECS
 * (default 60, 0 = off) means hung, except while:
 *   - phoenix waits for a child process (system(): its own scripts, an
 *     update's cp, gpg and tar; the first one, load_fpga_kb.sh, takes 40 s
 *     in the emulator);
 *   - /dso/var/run exists (an update package);
 *   - the loop was never seen running (5 switches a second) since this
 *     phoenix started.
 * The watchdog skips the check while phoenix is stopped on purpose. Nothing
 * is read from or written to phoenix's memory, so it works with dsomod's
 * hooks off and without nograb.so.
 */
#include "dsomod.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct {
    long limit_ms;
    int pid;
    long sw;               /* last voluntary_ctxt_switches */
    long sw_ms;            /* when it last changed (or an exception held) */
    long seen_ms;          /* when sw was read before */
    int loop_seen;         /* the event loop ran since this pid started */
} hg;

static long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

void hang_init(conf_t *cf)
{
    memset(&hg, 0, sizeof hg);
    hg.limit_ms = 1000L * conf_int(cf, "HANG_SECS", 60);
    if (hg.limit_ms > 0 && hg.limit_ms < 20000) hg.limit_ms = 20000;
}

/* the main thread's voluntary switches and state, or -1 */
static long switches(int pid, char *state)
{
    char p[64], buf[2048];
    snprintf(p, sizeof p, "/proc/%d/task/%d/status", pid, pid);   /* the main thread only */
    if (read_file(p, buf, sizeof buf) < 0) return -1;
    char *s = strstr(buf, "\nState:");
    if (s && state) { s += 7; while (*s == ' ' || *s == '\t') s++; *state = *s; }
    s = strstr(buf, "\nvoluntary_ctxt_switches:");
    return s ? atol(s + 25) : -1;
}

static int has_child(int pid)
{
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char p[64], buf[256];
        snprintf(p, sizeof p, "/proc/%.20s/stat", e->d_name);
        if (read_file(p, buf, sizeof buf) < 0) continue;
        char *r = strrchr(buf, ')');                 /* comm may hold spaces */
        int ppid = 0;
        if (r && sscanf(r + 1, " %*c %d", &ppid) == 1 && ppid == pid) found = 1;
    }
    closedir(d);
    return found;
}

/* 1 = hung; why gets a short description for the log */
int hang_poll(int pid, char *why, int len)
{
    if (hg.limit_ms <= 0 || pid <= 0) return 0;
    long now = mono_ms();
    char st = '?';
    long sw = switches(pid, &st);
    if (sw < 0) return 0;
    if (pid != hg.pid) {                             /* a new phoenix */
        hg.pid = pid; hg.sw = sw; hg.sw_ms = now; hg.seen_ms = now; hg.loop_seen = 0;
        return 0;
    }
    long dt = now - hg.seen_ms;
    hg.seen_ms = now;
    if (sw != hg.sw) {
        if (dt > 0 && (sw - hg.sw) * 1000 / dt >= 5) hg.loop_seen = 1;
        hg.sw = sw; hg.sw_ms = now;
        return 0;
    }
    if (!hg.loop_seen || file_exists("/dso/var/run") || has_child(pid)) { hg.sw_ms = now; return 0; }
    if (now - hg.sw_ms < hg.limit_ms) return 0;
    snprintf(why, len, "its main thread did nothing for %ld s (state %c)", (now - hg.sw_ms) / 1000, st);
    hg.pid = 0;                                      /* start over with the next phoenix */
    return 1;
}
