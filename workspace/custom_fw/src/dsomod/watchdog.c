/* watchdog.c - phoenix watchdog, run by "dsomod watch" (S97dsomod).
 *
 * If phoenix (Hantek's scope application) disappears and nobody stopped it
 * on purpose, it is started again after WATCHDOG_DELAY seconds (default 10).
 * "On purpose" means any of:
 *   - PHOENIX_STOPPED exists: phoenix_stop() (dsomod menu, web restart,
 *     "dsomod phoenix-stop") and the dsomod installers create it
 *   - /dso/var/run/package exists: an update package is being installed
 *     (the stock updater and every community package kill phoenix there)
 *   - vga_test runs (Hantek's factory screen test)
 * phoenix must have been seen once since the watcher started, so the boot
 * script always starts it first.
 *
 * Crash loop: if phoenix dies within CRASH_WINDOW_MS of a watchdog restart
 * twice in a row, the next start is with dsomod's hooks off (SAFE_MODE_FILE:
 * nograb.so leaves phoenix alone except for the keypad fix). 4 in a row:
 * safe mode now (no nograb.so, no dsomod services: bootkey.c); 2 more there:
 * given up until the next boot.
 *
 * Every restart is logged to WATCHDOG_LOG (kept small) and the kernel log,
 * and phoenix shows a toast about it a few seconds after it starts
 * (TOAST_FILE, read by nograb.so). WATCHDOG=0 in dsomod.conf turns it
 * off.
 *
 * A hung phoenix (still running, its main thread no longer working: hang.c,
 * HANG_SECS) is stopped and then restarted like a crashed one. Hangs in a
 * row count like quick deaths; they are forgotten after 10 min without one.
 */
#include "dsomod.h"
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CRASH_WINDOW_MS 60000
#define LOG_MAX         16384

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

static struct {
    int enabled, delay_ms;
    int seen;              /* phoenix seen running since the watcher started */
    long gone_since;       /* first poll that found it gone (0 = running) */
    long last_start;       /* our last restart (0 = none, or it ran long enough) */
    int quick;             /* quick deaths in a row after our restarts */
    int restarts, gave_up;
    int hung;              /* hangs in a row (hang.c); reset after 10 min without one */
    long hung_at;
} wd;

static int is_named(const char *pid, const char *name)      /* /proc/<pid>/comm == name? */
{
    char p[64], comm[32];
    snprintf(p, sizeof p, "/proc/%.20s/comm", pid);
    if (read_file(p, comm, sizeof comm) < 0) return 0;
    comm[strcspn(comm, "\n")] = 0;
    return !strcmp(comm, name);
}

/* the first process with this name, or 0 */
static int pid_of(const char *name)
{
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *e; int found = 0;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        if (is_named(e->d_name, name)) found = atoi(e->d_name);
    }
    closedir(d);
    return found;
}

/* the watcher asks twice every 2 s: first the process of the last time, and
 * only when that is gone all of /proc (some 50 files, most of what the watcher
 * used of the processor) */
int phoenix_pid(void)
{
    static int last;
    char s[16];
    snprintf(s, sizeof s, "%d", last);
    if (!last || !is_named(s, "phoenix")) last = pid_of("phoenix");
    return last;
}

static void wd_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void wd_log(const char *fmt, ...)
{
    char msg[200];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    klog("watchdog: %s", msg);
    /* keep the log small: start over when it is full (the last lines matter) */
    FILE *f = fopen(WATCHDOG_LOG, "a");
    if (!f) return;
    if (ftell(f) > LOG_MAX) { fclose(f); f = fopen(WATCHDOG_LOG, "w"); if (!f) return; }
    time_t t = time(NULL);
    struct tm tm; localtime_r(&t, &tm);
    char ts[32]; strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm);
    fprintf(f, "%s %s\n", ts, msg);
    fclose(f);
}

/* phoenix (nograb.so menuext.c) shows TOAST_FILE as a toast once it has run
 * for a few seconds; written under another name and renamed, so it never
 * sees half a message */
int toast_post(const char *text)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", TOAST_FILE, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fputs(text, f);
    if (fclose(f) || rename(tmp, TOAST_FILE)) { unlink(tmp); return -1; }
    return 0;
}

/* a background job that changed a choice item's state file by itself (a
 * capture that ended): phoenix shows the item's choice from the file again
 * within about a second (menuext.c) */
int menu_sync(void)
{
    int fd = open(MENU_SYNC_FILE, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    close(fd);
    return 0;
}

void wd_init(conf_t *cf)
{
    memset(&wd, 0, sizeof wd);
    wd.enabled = conf_int(cf, "WATCHDOG", 1) != 0;
    wd.delay_ms = 1000 * (int)conf_int(cf, "WATCHDOG_DELAY", 10);
    if (wd.delay_ms < 3000) wd.delay_ms = 3000;
    unlink(SAFE_MODE_FILE);            /* a new watcher (boot): normal start */
    hang_init(cf);
    if (wd.enabled) klog("watchdog on (%d s)", wd.delay_ms / 1000);
}

static int stopped_on_purpose(void)
{
    return file_exists(PHOENIX_STOPPED) || file_exists("/dso/var/run/package") ||
           pid_of("vga_test");
}

/* call every second or two */
void wd_poll(void)
{
    if (!wd.enabled || wd.gave_up) return;
    long now = now_ms();
    int pid = phoenix_pid();
    if (pid) {
        wd.seen = 1; wd.gone_since = 0;
        if (wd.last_start && now - wd.last_start > CRASH_WINDOW_MS) { wd.last_start = 0; wd.quick = 0; }
        if (wd.hung && now - wd.hung_at > 600000) wd.hung = 0;
        char why[96];
        if (!stopped_on_purpose() && hang_poll(pid, why, sizeof why)) {
            wd.hung++; wd.hung_at = now;
            wd_log("phoenix hung, %s: stopped (hangs in a row: %d)", why, wd.hung);
            kill(pid, SIGKILL);
        }
        return;
    }
    if (!wd.seen) return;
    if (stopped_on_purpose()) { wd.gone_since = 0; return; }
    if (!wd.gone_since) {
        wd.gone_since = now;
        if (wd.last_start && now - wd.last_start < CRASH_WINDOW_MS) wd.quick++;
        else wd.quick = 0;
        klog("watchdog: phoenix is gone (quick deaths in a row: %d)", wd.quick);
        return;
    }
    if (now - wd.gone_since < wd.delay_ms) return;

    int fails = wd.quick > wd.hung ? wd.quick : wd.hung;
    if (fails >= 2 && file_exists(SAFEBOOT_FILE)) {
        wd.gave_up = 1;
        wd_log("phoenix keeps failing, also without dsomod: given up until the next boot");
        return;
    }
    if (fails >= 4) {
        /* hooks off did not help: phoenix without nograb.so and without
         * dsomod's services, as at a safe start (the watcher keeps running) */
        wd.restarts++;
        wd_log("phoenix failed %d times in a row: restart %d in safe mode (no dsomod in phoenix)",
               fails, wd.restarts);
        boot_safe_now("the watchdog: phoenix kept failing");
        wd.quick = wd.hung = 0;
        wd.last_start = now_ms();
        wd.gone_since = 0;
        return;
    }
    const char *mode = "";
    if (fails >= 2 && !file_exists(SAFE_MODE_FILE)) {
        int fd = open(SAFE_MODE_FILE, O_WRONLY | O_CREAT, 0644);
        if (fd >= 0) close(fd);
        mode = ", safe mode (dsomod hooks off)";
    } else if (file_exists(SAFE_MODE_FILE)) mode = ", still in safe mode";
    wd.restarts++;
    char why[80] = "";
    int crashed = crash_brief(why, sizeof why, (int)((now - wd.gone_since) / 1000) + 5);
    wd_log("phoenix was gone for %ld s%s%s: restart %d%s", (now - wd.gone_since) / 1000,
           crashed ? ", crashed, " : "", why, wd.restarts, mode);
    char text[120];
    snprintf(text, sizeof text, "dsomod: the scope app stopped and was restarted%s",
             file_exists(SAFE_MODE_FILE) ? " (safe mode)" : "");
    toast_post(text);
    phoenix_stop();                    /* its bus too: phoenix starts a new one */
    phoenix_start();
    wd.last_start = now_ms();
    wd.gone_since = 0;
}

/* the record nograb.so wrote when phoenix crashed (pcrash.c) */
static int crash_read(const char *file, char *b, size_t n, char *when, size_t wn, time_t *at)
{
    long t;
    if (read_file(file, b, n) < 0 || sscanf(b, "time %ld", &t) != 1) return -1;
    *at = (time_t)t;
    struct tm tm; localtime_r(at, &tm);
    strftime(when, wn, "%Y-%m-%d %H:%M:%S", &tm);
    return 0;
}

int crash_brief(char *text, size_t n, int max_age)
{
    char b[4096], when[32];
    time_t at;
    text[0] = 0;
    if (crash_read(CRASH_FILE, b, sizeof b, when, sizeof when, &at)) return 0;
    if (max_age && (time(NULL) < at || time(NULL) - at > max_age)) return 0;
    char *l = strchr(b, '\n');
    if (!l) return 0;
    l[1 + strcspn(l + 1, "\n")] = 0;
    if (max_age) snprintf(text, n, "%.60s", l + 1);
    else snprintf(text, n, "%s, %.60s", when, l + 1);
    return 1;
}

int cmd_crash(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "";
    if (!strcmp(what, "clear")) { unlink(CRASH_FILE); unlink(CRASH_FILE ".old"); puts("forgotten"); return 0; }
    if (*what && strcmp(what, "old")) { fprintf(stderr, "dsomod crash [old|clear]\n"); return 2; }
    char b[4096], when[32];
    time_t at;
    if (crash_read(*what ? CRASH_FILE ".old" : CRASH_FILE, b, sizeof b, when, sizeof when, &at)) {
        puts(*what ? "no crash before the last one recorded" : "no crash recorded");
        return 1;
    }
    char *l = strchr(b, '\n');
    printf("phoenix crashed on %s\n%s", when, l ? l + 1 : "");
    return 0;
}

/* "dsomod watchdog": settings and the log */
int cmd_watchdog(int argc, char **argv)
{
    (void)argc; (void)argv;
    conf_t cf = {0};
    conf_load(&cf, MAIN_CONF);
    printf("watchdog: %s, delay %ld s\n", conf_int(&cf, "WATCHDOG", 1) ? "on" : "off (WATCHDOG=0)",
           conf_int(&cf, "WATCHDOG_DELAY", 10));
    printf("phoenix: %s%s%s\n", phoenix_pid() ? "running" : "not running",
           file_exists(PHOENIX_STOPPED) ? ", stopped on purpose" : "",
           file_exists(SAFE_MODE_FILE) ? ", safe mode" : "");
    char buf[LOG_MAX + 4096];
    if (read_file(WATCHDOG_LOG, buf, sizeof buf) < 0) { puts("no restarts logged"); return 0; }
    /* the last 10 lines */
    int lines = 0; char *p = buf + strlen(buf);
    while (p > buf && lines <= 10) if (*--p == '\n') lines++;
    if (lines > 10) p++;
    fputs(p, stdout);
    return 0;
}
