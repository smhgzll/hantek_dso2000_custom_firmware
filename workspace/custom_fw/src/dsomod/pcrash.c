// SPDX-License-Identifier: GPL-2.0-or-later
/* pcrash.c - nograb.so: what phoenix was doing when it crashed
 * (docs/RECOVERY.md, "A crash record").
 *
 * On a fatal signal: the registers and the return addresses on the stack,
 * each with the program or library it lies in, into CRASH_FILE; the one
 * before is kept as CRASH_FILE.old. Then the signal takes its course, and
 * the watchdog (watchdog.c) starts phoenix again as before.
 *
 * All of it runs in the crashed program: only system calls and memory of its
 * own, nothing from libc that allocates or locks.
 */
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
#define CRASH_FILE "/etc/dsomod/crash.txt"      /* dsomod.h has it too */
#define VERSION_FILE "/etc/dsomod/version"

typedef struct { uint32_t from, to, off; char name[28]; } part_t;       /* a piece of code in memory */
static part_t g_part[64];
static int g_parts;
static uint32_t g_stack_end;            /* of the mapping sp is in */
static char g_out[3072];
static unsigned g_n;
static uint8_t g_alt[8192];             /* the main thread's stack may be what is broken */

static void str(const char *s) { while (*s && g_n < sizeof g_out) g_out[g_n++] = *s++; }
static void hex(uint32_t v, int digits)
{
    char b[9]; b[digits] = 0;
    for (int i = digits; i--; v >>= 4) b[i] = "0123456789abcdef"[v & 15];
    str(b);
}
static void num(uint32_t v)
{
    char b[11]; int i = 10; b[10] = 0;
    do b[--i] = (char)('0' + v % 10); while (v /= 10);
    str(b + i);
}
static void flush(int fd)
{
    if (fd >= 0 && g_n) (void)!write(fd, g_out, g_n);
    g_n = 0;
}

static const char *field(const char *p, uint32_t *v)    /* a hexadecimal number and the character behind it */
{
    uint32_t x = 0;
    for (;; p++) {
        int d = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10 : -1;
        if (d < 0) break;
        x = x << 4 | (uint32_t)d;
    }
    *v = x;
    return *p ? p + 1 : p;
}

static void part(const char *l, uint32_t sp)            /* a line of /proc/self/maps */
{
    uint32_t from, to, off;
    const char *p = field(field(l, &from), &to), *mode = p;
    if (strlen(p) < 6) return;
    field(p + 5, &off);
    if (sp >= from && sp < to) g_stack_end = to;
    if (mode[0] != 'r' || mode[2] != 'x') return;
    const char *n = strrchr(l, '/');
    if (!n && from >= 0x10000) return;                  /* (phoenix may run its data and stacks too: no places to name) */
    n = n ? n + (*n == '/') : "?";
    part_t *q = g_parts ? &g_part[g_parts - 1] : 0;      /* (each hook leaves phoenix's code in more pieces) */
    if (q && q->to == from && !strncmp(q->name, n, sizeof q->name - 1) && (*n == '?' || q->off + (from - q->from) == off)) { q->to = to; return; }
    if (g_parts == (int)(sizeof g_part / sizeof g_part[0])) return;
    q = &g_part[g_parts++];
    q->from = from; q->to = to; q->off = off;
    unsigned i = 0;
    while (n[i] && i < sizeof q->name - 1) { q->name[i] = n[i]; i++; }
    q->name[i] = 0;
}

static void parts(uint32_t sp)
{
    static char b[1024];
    unsigned n = 0;
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC), r;
    if (fd < 0) return;
    while ((r = (int)read(fd, b + n, sizeof b - 1 - n)) > 0) {
        n += (unsigned)r; b[n] = 0;
        char *l = b, *e;
        while ((e = strchr(l, '\n'))) { *e = 0; part(l, sp); l = e + 1; }
        n = (unsigned)strlen(l);
        if (n >= sizeof b - 1) n = 0;
        memmove(b, l, n + 1);
    }
    close(fd);
}

static const part_t *in(uint32_t a)
{
    for (int i = 0; i < g_parts; i++) if (a >= g_part[i].from && a < g_part[i].to) return &g_part[i];
    return 0;
}

static void place(uint32_t a)           /* "phoenix 0x5b574", "libanolis.so.0.0.0 0x1234": the address its disassembly shows */
{
    const part_t *q = in(a);
    if (!q) { str("no code there"); return; }
    str(q->name); str(" 0x");
    hex(!strcmp(q->name, "phoenix") ? a : a - q->from + q->off, 6);
}

static void crash(int sig, siginfo_t *si, void *ctx)
{
    static int once;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_DFL;
    sigaction(sig, &sa, 0);             /* this handler returns, the same thing happens again, and ends phoenix */
    if (__sync_lock_test_and_set(&once, 1)) {           /* another thread is writing its own: let it */
        struct timespec t = { 2, 0 };
        nanosleep(&t, 0);
        return;
    }
    const mcontext_t *m = &((const ucontext_t *)ctx)->uc_mcontext;
    const char *name = sig == SIGSEGV ? "SIGSEGV" : sig == SIGBUS ? "SIGBUS" : sig == SIGILL ? "SIGILL" : sig == SIGFPE ? "SIGFPE" : "SIGABRT";
    uint32_t pc = (uint32_t)m->arm_pc, lr = (uint32_t)m->arm_lr, sp = (uint32_t)m->arm_sp;
    struct timespec t = { 0, 0 }, up = { 0, 0 };
    char thread[20] = "", v[24] = "";
    clock_gettime(CLOCK_REALTIME, &t);
    clock_gettime(CLOCK_MONOTONIC, &up);
    prctl(PR_GET_NAME, thread);
    int fd = open(VERSION_FILE, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { (void)!read(fd, v, sizeof v - 1); close(fd); v[strcspn(v, "\r\n")] = 0; }
    parts(sp);

    rename(CRASH_FILE, CRASH_FILE ".old");
    fd = open(CRASH_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    str("time "); num((uint32_t)t.tv_sec); str("\n");
    str(name); str(" at "); place(pc); str("\n");
    str(v[0] ? v : "dsomod ?"); str(", "); num((uint32_t)up.tv_sec); str(" s after the start, thread ");
    num((uint32_t)syscall(SYS_gettid)); str(" ("); str(thread); str(syscall(SYS_gettid) == getpid() ? ", the main one)\n" : ")\n");
    str("address 0x"); hex((uint32_t)(uintptr_t)si->si_addr, 8); str(", code "); num((uint32_t)si->si_code & 0xffff); str("\n");
    str("lr      "); place(lr); str("\n");
    const unsigned long *r = &m->arm_r0;
    for (int i = 0; i < 16; i++) {
        str(i % 4 ? "  " : i ? "\n" : "");
        str(i < 10 ? " r" : i == 13 ? " sp" : i == 14 ? " lr" : i == 15 ? " pc" : "r"); if (i < 13) num((uint32_t)i);
        str(" "); hex((uint32_t)r[i], 8);
    }
    str("\ncalled from (oldest last; some may be left over from earlier calls)\n");
    flush(fd);                          /* so far for certain */
    int k = 0;
    uint32_t last = 0;
    for (uint32_t a = sp & ~3u; a + 4 <= g_stack_end && a < sp + 16384 && k < 32; a += 4) {
        uint32_t w = *(const uint32_t *)(uintptr_t)a;
        const part_t *q = (w & 3) || w == last ? 0 : in(w);
        if (!q || w < q->from + 4) continue;
        uint32_t c = *(const uint32_t *)(uintptr_t)(w - 4);
        if ((c & 0x0f000000) != 0x0b000000 && (c & 0x0ffffff0) != 0x012fff30) continue;      /* bl, blx rN before it */
        str("  "); place(w - 4); str("\n");
        last = w; k++;
    }
    flush(fd);
    if (fd >= 0) { fsync(fd); close(fd); }
}

/* phook.c's constructor, in phoenix only, also in safe mode */
HIDDEN void pcrash_init(void);
void pcrash_init(void)
{
    static const int S[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    stack_t st;
    memset(&st, 0, sizeof st);
    st.ss_sp = g_alt; st.ss_size = sizeof g_alt;
    sigaltstack(&st, 0);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++) sigaction(S[i], &sa, 0);
}
