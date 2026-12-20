/* instr.c - helpers shared by the instruments files (instr.h) */
#include "instr.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

long long ins_now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

long long ins_wall_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

void ins_nap(long ms, volatile sig_atomic_t *stop)
{
    long long end = ins_now_ms() + ms;
    while (!stop || !*stop) {
        long long left = end - ins_now_ms();
        if (left <= 0) break;
        struct timespec t = { 0, (left > 100 ? 100 : left) * 1000000L };
        nanosleep(&t, NULL);
    }
}

void ins_pause(long ms)
{
    struct timespec t = { ms / 1000, ms % 1000 * 1000000L };
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

int ins_ask(const char *cmd, char *out, size_t n)
{
    char *a = NULL;
    size_t len = 0;
    out[0] = 0;
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 5000);
    if (rc) { free(a); return rc; }
    while (len && (a[len - 1] == '\n' || a[len - 1] == '\r' || a[len - 1] == ' ')) len--;
    if (len >= n) len = n - 1;
    if (a) memcpy(out, a, len);
    out[len] = 0;
    free(a);
    return len ? 0 : SCPI_FAIL;
}

int ins_askd(const char *cmd, double *v)
{
    char a[64], *e;
    if (ins_ask(cmd, a, sizeof a)) return -1;
    *v = strtod(a, &e);
    return e == a ? -1 : 0;
}

double ins_probe(int ch)
{
    char q[32];
    double v;
    snprintf(q, sizeof q, ":CHANnel%d:PROBe?", ch);
    for (int k = 0; k < 4; k++) if (!ins_askd(q, &v) && v >= 0.001) return v;
    return 0;
}

int ins_set(const char *fmt, ...)
{
    char cmd[160];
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

int ins_running(void)
{
    char a[16];
    if (ins_ask(":RUNning?", a, sizeof a)) return -1;
    return !strncmp(a, "ON", 2) ? 1 : !strncmp(a, "OFF", 3) ? 0 : -1;
}

int ins_verbose;

int ins_sweep(const char *mode)
{
    if (ins_set(":TRIGger:SWEep %s", mode)) return -1;
    char a[24];
    for (int i = 0; i < 20; i++) {
        if (!ins_ask(":TRIGger:SWEep?", a, sizeof a) && !strncasecmp(a, mode, 4)) break;
        ins_pause(100);
    }
    ins_pause(300);
    return 0;
}

/* Seen running and then stopped, or stopped again after 1.5 s without being
 * seen running (a trigger that came at once). phoenix sometimes drops the
 * press (seen in the emulator after :RUNning ON over SCPI, the scope stopped
 * by a Single before): it then runs on and never stops. While a Single
 * waits, :TRIGger:SWEep? reads SINGle, so a press that shows neither that
 * nor a stop within 2.5 s is made again, 3 presses at most. */
int ins_single(volatile sig_atomic_t *stop)
{
    if (panel_press("single")) return -2;
    long long t0 = ins_now_ms(), tp = t0;
    int seen = 0, bad = 0, taken = 0, presses = 1;
    while (!stop || !*stop) {
        int r = ins_running();
        if (r < 0) {                      /* one lost answer is not the end */
            if (ins_verbose) fprintf(stderr, "Single: no answer to :RUNning? (%lld ms)\n", ins_now_ms() - t0);
            if (++bad >= 3) return -1;
            ins_nap(200, stop);
            continue;
        }
        bad = 0;
        if (!r) {
            if (seen || ins_now_ms() - t0 > 1500) return 0;
        } else {
            seen = 1;
            char a[24];
            if (!taken && !ins_ask(":TRIGger:SWEep?", a, sizeof a) && !strncasecmp(a, "SING", 4)) taken = 1;
            if (!taken && ins_now_ms() - tp > 2500) {
                if (presses >= 3) return -3;
                if (ins_verbose) fprintf(stderr, "Single: press %d not taken (%lld ms), pressed again\n", presses, ins_now_ms() - t0);
                if (panel_press("single")) return -2;
                tp = ins_now_ms();
                presses++;
            }
        }
        ins_nap(seen ? 100 : 40, stop);
    }
    return -1;
}

int ins_detach(const char *const argv[])
{
    char self[256] = "/usr/bin/dsomod";
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k > 0) self[k] = 0;
    fflush(stdout);
    fflush(stderr);
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execv(self, (char *const *)argv);
            _exit(127);
        }
        _exit(0);
    }
    int st = 0;
    waitpid(p, &st, 0);
    return WIFEXITED(st) && !WEXITSTATUS(st) ? 0 : -1;
}

int ins_state(const char *path, const char *fmt, ...)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.%d", path, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    if (fclose(f) || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

int ins_cursors(ins_cursors_t *c)
{
    char a[32];
    memset(c, 0, sizeof *c);
    if (ins_ask(":CURSor:MODE?", a, sizeof a)) return -1;
    c->mode = !strncasecmp(a, "MAN", 3) ? 1 : !strncasecmp(a, "TRAC", 4) ? 2 : 0;
    if (ins_ask(":CURSor:MANual:SOURce?", a, sizeof a)) return -1;
    c->src = strstr(a, "2") ? 1 : 0;
    if (ins_askd(":CURSor:MANual:AXValue?", &c->ax) || ins_askd(":CURSor:MANual:BXValue?", &c->bx) ||
        ins_askd(":CURSor:MANual:AYValue?", &c->ay) || ins_askd(":CURSor:MANual:BYValue?", &c->by))
        return -1;
    c->ax = -c->ax;
    c->bx = -c->bx;
    return 0;
}
