/* pkey.c - nograb.so: no front panel key is lost, and phoenix's screen does
 * not stop for seconds after every key (docs/PHOENIX_HOOKS.md#lost-keys-pkeyc).
 *
 * 1. Keys. libanolis's kbd_module_read (0x7b848) reads up to 50 input events
 * at once and keeps only the last key event and how many like it there were;
 * the knobs count their steps that way. When the UI thread was busy for
 * longer than a key was held, the press and the release arrive in one read
 * and the press is thrown away: the key does nothing. So read() on the front
 * panel gives phoenix one thing at a time: all the steps of one knob, or
 * one press, or one release. The rest waits here, and select() says at once
 * that there is more.
 *
 * Presses that waited more than STALE_MS are dropped (their releases are
 * not, phoenix ignores one without a press): what somebody pressed into a
 * screen that stood still that long would otherwise be carried out in a row.
 *
 * 2. The stop. 3 s after the last key phoenix saves its settings
 * (setup_autosave_last, 0x714e0): 14 files in etc/aslf, each one written
 * again, fsync()ed and followed by system("sync"), all on the UI thread, even
 * when nothing changed. helper_setup_save (0x431d4) is replaced by one
 * that does the same only for a file whose content is different; that also
 * saves the flash a set of writes after every key. phoenix 20250418 only:
 * its 58 code words are compared first. Off: KEEP_AUTOSAVE=1 in
 * /etc/dsomod/dsomod.conf. Boot report line "autosave".
 *
 * 3. Borrowed settings. The meter, the Bode plot and others change phoenix's
 * settings for a while and put them back (dsomod.h, settings_lent()). The
 * key that opened them starts those 3 s, so phoenix saved what they had set:
 * after a power-off the scope came up with the generator on and the inputs
 * on AC. While settings are lent (LENT_FILE holds the number of a living
 * process) setup_autosave_last does nothing but note it; the save comes
 * when they are back. Boot report line "lent".
 *
 * Part 1 works with any phoenix and in the watchdog's safe mode.
 */
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <linux/input.h>

#define HIDDEN __attribute__((visibility("hidden")))
#define EV_MAX_Q   256                 /* kernel reads are at most 50 here */
#define STALE_MS   8000
#define KNOB_FIRST 0x25                /* raw codes of the knobs: phoenix's */
#define KNOB_LAST  0x34                /* keymap_raw_to_keysym, 0x1b380 */

#define FREE_FIRST 0x2b                /* the trigger level and V0, both ways: the capture that */
#define FREE_LAST  0x2e                /* runs goes on; every other knob's step ends it */

static int is_knob(unsigned code) { return code >= KNOB_FIRST && code <= KNOB_LAST; }

/* 1: among the n events is a step of a knob that ends the capture */
HIDDEN int pkey_moves(const struct input_event *q, int n)
{
    for (int i = 0; i < n; i++)
        if (q[i].type == EV_KEY && !q[i].value && is_knob(q[i].code) && (q[i].code < FREE_FIRST || q[i].code > FREE_LAST)) return 1;
    return 0;
}

/* how many of the n waiting events phoenix may see in one read */
HIDDEN int pkey_run(const struct input_event *q, int n)
{
    int first = 0;
    while (first < n && q[first].type != EV_KEY) first++;
    if (first == n) return n;                                  /* no key: SYN, MSC */
    unsigned code = q[first].code;
    int value = q[first].value, end = first + 1, up = value == 0 ? end : 0;
    for (; end < n; end++) {
        if (q[end].type != EV_KEY) continue;
        if (q[end].code != code) break;
        if (is_knob(code)) {                                   /* down, up, down, up, ... */
            if (q[end].value == 0) up = end + 1;
        } else if (q[end].value != value) break;               /* repeats stay together */
    }
    /* phoenix counts a knob's releases and reads only the last event's kind:
     * end on a release, and leave a press without one for the next read */
    if (is_knob(code) && up) end = up;
    while (end < n && q[end].type != EV_KEY) end++;            /* its SYN */
    return end;
}

/* phoenix's acceleration, knob_accel_steps (0x27ba8): n steps of one read move
 * a position by n, from three on by 2^(n/2), at most 200 */
HIDDEN unsigned pkey_fast(unsigned n) { return n < 3 ? n : n / 2 > 7 ? 200 : 1u << n / 2; }

/* Steps that waited for a picture come in one read, more than there would have
 * been without the wait, and that law would make a jump of them. So they count
 * as what was turned within BEAT_MS each: about as often as phoenix looks when
 * nothing waits. */
#define BEAT_MS    40
HIDDEN unsigned pkey_total(const struct input_event *q, int n)
{
    unsigned sum = 0, k = 0;
    int64_t from = 0;
    for (int i = 0; i < n; i++) {
        if (q[i].type != EV_KEY || q[i].value || !is_knob(q[i].code)) continue;
        int64_t t = (int64_t)q[i].time.tv_sec * 1000 + q[i].time.tv_usec / 1000;
        if (k && (t - from >= BEAT_MS || t < from)) { sum += pkey_fast(k); k = 0; }
        if (!k++) from = t;
    }
    sum += pkey_fast(k);
    return sum > 200 ? 200 : sum;
}

/* A knob's step is its release; the press before it means nothing to the
 * values phoenix sets, but its open lists take both for a step. The front
 * panel writes the two at once. A step from the web page or from a USB
 * keyboard or mouse comes as two reads 20 ms apart and went two lines. So the
 * presses become EV_SYN, which phoenix ignores */
HIDDEN void pkey_knobs(struct input_event *q, int n)
{
    for (int i = 0; i < n; i++)
        if (q[i].type == EV_KEY && q[i].value && is_knob(q[i].code)) { q[i].type = EV_SYN; q[i].code = 0; q[i].value = 0; }
}

void ppace_awake(void) HIDDEN;          /* ppace.c: a stopped scope draws at its usual rate again */

/* drops presses (and repeats) of keys older than STALE_MS; the clocks may
 * have been set since, so only a plain age counts. Returns what is left */
HIDDEN int pkey_stale(struct input_event *q, int n, int64_t now_ms)
{
    int j = 0;
    for (int i = 0; i < n; i++) {
        int64_t age = now_ms - ((int64_t)q[i].time.tv_sec * 1000 + q[i].time.tv_usec / 1000);
        if (q[i].type == EV_KEY && q[i].value && age > STALE_MS && age < 600000) continue;
        if (j != i) q[j] = q[i];
        j++;
    }
    return j;
}

HIDDEN uint16_t pkey_crc(const uint8_t *p, int n)              /* phoenix's table 0xc9994 */
{
    unsigned c = 0;
    while (n-- > 0) {
        c ^= (unsigned)*p++ << 8;
        for (int i = 0; i < 8; i++) c = c & 0x8000 ? c << 1 ^ 0x1021 : c << 1;
        c &= 0xffff;
    }
    return (uint16_t)c;
}

#ifndef PKEY_TEST
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/syscall.h>
#include <sys/time.h>

int  phook_in_phoenix(void) HIDDEN;
int  phook_code_is(uint32_t at, const uint32_t *code, int n) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
int  phook_conf_is(const char *line) HIDDEN;

/* ------------------------------------------------------------ the keys */
static struct input_event g_q[EV_MAX_Q];
static int g_n;                        /* waiting events, the oldest first */
static int g_fd = -1;                  /* whose they are */
static int g_waited;                   /* the hold was on since the last read */
static unsigned g_total;               /* what the steps just given are worth, 0: phoenix's own law */
static int g_step;                     /* phoenix was given a step of a knob that ends the capture */

static void put(const void *buf, ssize_t r)
{
    int n = (int)(r / (ssize_t)sizeof g_q[0]);
    if (n > EV_MAX_Q - g_n) n = EV_MAX_Q - g_n;
    if (n < 1) return;
    memcpy(g_q + g_n, buf, (size_t)n * sizeof g_q[0]);
    pkey_knobs(g_q + g_n, n);
    g_n += n;
}

/* pspec.c's read() on the front panel, after the kernel's: buf holds r bytes
 * and has room for len. Returns the bytes to give phoenix. */
HIDDEN ssize_t pkey_give(int fd, void *buf, ssize_t r, size_t len)
{
    const int sz = (int)sizeof(struct input_event);
    if (fd != g_fd) { g_n = 0; g_fd = fd; }                    /* opened again */
    if (r > 0) put(buf, r);
    int max = (int)(len / sz);
    if (!g_n || max < 1) return r;
    int n = pkey_run(g_q, g_n);
    if (n > max) n = max;
    memcpy(buf, g_q, (size_t)n * sz);
    g_total = g_waited ? pkey_total(g_q, n) : 0;
    g_waited = 0;
    if (pkey_moves(g_q, n)) g_step = 1;
    ppace_awake();
    g_n -= n;
    memmove(g_q, g_q + n, (size_t)g_n * sz);
    return (ssize_t)n * sz;
}

/* in place of knob_accel_steps(); ppace.c puts it there */
HIDDEN unsigned pkey_accel(unsigned n);
unsigned pkey_accel(unsigned n) { return g_total ? g_total : pkey_fast(n); }

/* before the kernel is asked: 1 = there are events left from the last read */
HIDDEN int pkey_waiting(int fd)
{
    if (fd != g_fd || !g_n) return 0;
    struct timeval t;
    syscall(SYS_gettimeofday, &t, 0);
    g_n = pkey_stale(g_q, g_n, (int64_t)t.tv_sec * 1000 + t.tv_usec / 1000);
    if (!g_n) {                        /* all dropped, but select() promised something: */
        memset(g_q, 0, sizeof g_q[0]); /* an EV_SYN, which phoenix ignores, not a read */
        g_n = 1;                       /* that waits for the next key */
    }
    return 1;
}

static void lent_poll(void);
int pspec_still(void) HIDDEN;           /* pspec.c */
void ppace_step(void) HIDDEN;           /* ppace.c: a step is done; */
int ppace_hold(void) HIDDEN;            /* the next one waits for its picture */
int select(int nfds, fd_set *rd, fd_set *wr, fd_set *ex, struct timeval *tv)
{
    int fd = g_fd;
    struct timeval slow = { 0, 50000 };
    if (rd && fd >= 0 && fd < nfds && FD_ISSET(fd, rd)) lent_poll();     /* phoenix's main loop */
    if (rd && (fd < 0 || (fd < nfds && FD_ISSET(fd, rd)))) {   /* (no key was read yet: any loop of its) */
        /* it goes round a hundred times a second; behind the radio with a USB stick, which wants the
         * processor, twenty are enough (a key ends the wait at once as always) */
        if (tv && !tv->tv_sec && tv->tv_usec > 0 && tv->tv_usec < slow.tv_usec && pspec_still()) tv = &slow;
    }
    if (rd && tv && fd >= 0 && fd < nfds && FD_ISSET(fd, rd)) {
        if (g_step) { g_step = 0; ppace_step(); }
        if (ppace_hold()) {                                    /* the panel's events wait here: the kernel has */
            struct timeval look = { 0, 4000 }, none = { 0, 0 };   /* room for a dozen steps only */
            fd_set one;
            FD_ZERO(&one); FD_SET(fd, &one);
            if (EV_MAX_Q - g_n >= 50 && syscall(SYS__newselect, fd + 1, &one, 0, 0, &none) > 0) {
                struct input_event e[50];
                put(e, (ssize_t)syscall(SYS_read, fd, e, sizeof e));
            }
            FD_CLR(fd, rd);
            g_waited = 1;
            if (!tv->tv_sec && tv->tv_usec < look.tv_usec) look = *tv;
            return (int)syscall(SYS__newselect, nfds, rd, wr, ex, &look);
        }
    }
    if (!g_n || fd < 0 || fd >= nfds || !rd || !FD_ISSET(fd, rd))
        return (int)syscall(SYS__newselect, nfds, rd, wr, ex, tv);
    struct timeval now = { 0, 0 };
    int r = (int)syscall(SYS__newselect, nfds, rd, wr, ex, &now);
    if (r < 0) return r;
    if (!FD_ISSET(fd, rd)) { FD_SET(fd, rd); r++; }
    return r;
}

/* -------------------------------------------------------- the settings */
#define SAVE_FN 0x431d4u
static const uint32_t save_code[58] = {
    0xe92d4070, 0xe24ddf42, 0xe1a03000, 0xe1a06001, 0xe1a05002, 0xe59f10cc, 0xe59f20cc, 0xe28d0008,
    0xebff5d8d, 0xe28d0008, 0xe59f10c0, 0xebff5a6f, 0xe2504000, 0x0a000026, 0xe3550000, 0xda000027,
    0xe59f00ac, 0xe0861005, 0xe1a02006, 0xe3a0c000, 0xe4d23001, 0xe023342c, 0xe1a03083, 0xe19030b3,
    0xe1520001, 0xe023340c, 0xe1a03803, 0xe1a0c823, 0x1afffff6, 0xe1a01005, 0xe1a03004, 0xe1a00006,
    0xe28d5006, 0xe3a02001, 0xe1cdc0b6, 0xebff5d06, 0xe1a03004, 0xe3a02001, 0xe3a01002, 0xe1a00005,
    0xebff5d01, 0xe1a00004, 0xebff5e1c, 0xe1a00004, 0xebff5b92, 0xebff57f8, 0xe1a00004, 0xebff5d4e,
    0xe59f0030, 0xebff5af7, 0xe3a00001, 0xe28ddf42, 0xe8bd8070, 0xe1a00004, 0xe28ddf42, 0xe8bd8070,
    0xe3a0c000, 0xeaffffe2,
};

static long put_all(int fd, const uint8_t *p, long n)
{
    long at = 0;
    while (at < n) {
        long w = syscall(SYS_write, fd, p + at, n - at);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        at += w;
    }
    return at;
}

/* the file already holds the n bytes of p and the checksum */
static int same(const char *path, const uint8_t *p, int n, const uint8_t crc[2])
{
    int fd = (int)syscall(SYS_open, path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    uint8_t b[512];
    int at = 0, ok = 1;
    for (;;) {
        long r = syscall(SYS_read, fd, b, sizeof b);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { ok = ok && !r; break; }
        for (int i = 0; ok && i < r; i++, at++)
            ok = at < n ? b[i] == p[at] : at < n + 2 && b[i] == crc[at - n];
        if (!ok) break;
    }
    syscall(SYS_close, fd);
    return ok && at == n + 2;
}

/* helper_setup_save(name, data, size): etc/aslf/NAME.set, the data and their
 * CRC-16; 1, or 0 when the file cannot be opened */
static int save_set(const char *name, const uint8_t *p, int n) __attribute__((used, noinline));
static int save_set(const char *name, const uint8_t *p, int n)
{
    char path[256];
    int k = 0;
    for (const char *s = "etc/aslf/"; *s; ) path[k++] = *s++;
    while (*name && k < (int)sizeof path - 5) path[k++] = *name++;
    for (const char *s = ".set"; *s; ) path[k++] = *s++;
    path[k] = 0;
    if (n < 0) n = 0;
    uint16_t c = pkey_crc(p, n);
    uint8_t crc[2] = { (uint8_t)c, (uint8_t)(c >> 8) };
    if (same(path, p, n, crc)) return 1;
    int fd = (int)syscall(SYS_open, path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return 0;
    if (put_all(fd, p, n) >= 0) put_all(fd, crc, 2);
    syscall(SYS_fsync, fd);
    syscall(SYS_close, fd);
    syscall(SYS_sync);
    return 1;
}

/* -------------------------------------------------- borrowed settings */
#define LENT_FILE "/tmp/dsomod-lent"                           /* dsomod.h SETTINGS_LENT */
#define LAST_FN 0x714e0u                                       /* setup_autosave_last() */
static const uint32_t last_code[3] = { 0xe59f0000, 0xeafffe75, 0x000cb174 };
static volatile int g_owed;                                    /* a save is still to be done */

static int lent(void)
{
    char b[16] = "", p[32] = "/proc/";
    int fd = (int)syscall(SYS_open, LENT_FILE, O_RDONLY | O_CLOEXEC), k = 6;
    if (fd < 0) return 0;
    long n = syscall(SYS_read, fd, b, sizeof b - 1);
    syscall(SYS_close, fd);
    for (long i = 0; i < n && b[i] >= '0' && b[i] <= '9'; i++) p[k++] = b[i];
    p[k] = 0;
    return k > 6 && syscall(SYS_access, p, 0) == 0;
}

static void save_now(void)                                     /* what the replaced code does */
{
    ((void (*)(const char *))0x70ec0)((const char *)0xcb174);  /* "home/setup/last.pho" */
}

static void autosave_last(void) __attribute__((used, noinline));
static void autosave_last(void)
{
    if (lent()) { g_owed = 1; return; }
    g_owed = 0;
    save_now();
}

static void lent_poll(void)
{
    static long last;
    if (!g_owed) return;
    struct timeval t;
    syscall(SYS_gettimeofday, &t, 0);
    if (t.tv_sec == last) return;
    last = t.tv_sec;
    if (!lent()) { g_owed = 0; save_now(); }
}

static void lent_init(void)
{
    if (!phook_code_is(LAST_FN, last_code, 3)) { phook_report("lent", "stock", "code at 0x714e0 differs"); return; }
    uintptr_t pg = LAST_FN & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        phook_report("lent", "stock", "no write access to the code page");
        return;
    }
    volatile uint32_t *f = (volatile uint32_t *)LAST_FN;
    f[1] = (uint32_t)(uintptr_t)autosave_last;
    f[0] = 0xe51ff004;                                         /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, LAST_FN, LAST_FN + 8, 0);                /* __ARM_NR_cacheflush */
    phook_report("lent", "on", "0x714e0 waits while settings are lent");
}

HIDDEN void pkey_init(void)                                    /* phook.c, at start */
{
    lent_init();
    if (phook_conf_is("KEEP_AUTOSAVE=1")) {
        phook_report("autosave", "off", "KEEP_AUTOSAVE=1 in dsomod.conf");
        return;
    }
    if (!phook_code_is(SAVE_FN, save_code, 58)) {              /* other phoenix */
        phook_report("autosave", "stock", "code at 0x431d4 differs");
        return;
    }
    uintptr_t pg = SAVE_FN & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        phook_report("autosave", "stock", "no write access to the code page");
        return;
    }
    volatile uint32_t *f = (volatile uint32_t *)SAVE_FN;
    f[1] = (uint32_t)(uintptr_t)save_set;
    f[0] = 0xe51ff004;                                         /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, SAVE_FN, SAVE_FN + 8, 0);                /* __ARM_NR_cacheflush */
    phook_report("autosave", "on", "0x431d4 writes only the settings that changed");
}
#endif
