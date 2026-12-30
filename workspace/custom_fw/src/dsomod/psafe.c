// SPDX-License-Identifier: GPL-2.0-or-later
/* psafe.c - nograb.so: a calibration that is given up or fails leaves the old
 * one, and a damaged setup file changes nothing (phoenix 20250418 only;
 * docs/FIXES.md, "Calibration" and "Setup files").
 *
 * Calibration. do_cal_amp (0x7fbc8) is called for every record, one state a
 * call: 0 starts (puts the setup aside, default setup), 10 ends. Giving it up
 * (:CALibrate:QUIT, or the menu) only sets a flag, on which the state becomes
 * 10 - with no error, so the end takes it for a success: the half finished
 * tables are marked as valid, written to /cache/cali.dat (an amplitude
 * calibration also to the EEPROM) and "calibration OK" is shown. An error
 * writes nothing, but leaves the half finished tables in use until the next
 * start, and the default setup in place of the user's.
 * Here the tables are put aside at the start. When it ends in any other way
 * than having gone all the way through, phoenix's own end runs with an error
 * set, so that nothing is written, and tables and setup are put back.
 *
 * Setup files. setup_unpack_aslf (0x70a7c) believes every length in the file:
 * one that was cut short (a USB stick pulled out) or is something else is
 * unpacked over the settings as far as it goes, a long name writes past the
 * buffer. Here the whole file is read and checked first (psetup.h); then all
 * new files are written beside the old ones, and only then renamed.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "psetup.h"

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */

#define CAL       0x7fbc8u              /* int (int): one step; 0 = ended */
#define SITE_A    0x5b7f4u              /* its two calls: acq_state_machine_step, */
#define SITE_B    0x5d4f4u              /* acq_build_display_frame */
#define VENEER_A  0xb000u
#define VENEER_B  0xa000u
#define CAL_STATE 0x9a63a8u             /* int: 0 starts, 10 ends */
#define CAL_ERR   0x9a63b8u             /* int: 0 = none */
#define CAL_QUIT  0x9a63bdu             /* u8: given up */
#define CAL_RAM   0x9bf718u             /* the tables, their time and their "valid" bits, as in cali.dat */
#define CAL_LEN   0x880u
#define CAL_KEY   0x997368u             /* int: 1 = the next key only closes the message */
#define CAL_SAY   0x99d10u              /* void (const char *, int line) */
#define RECALL    0x710a8u              /* int (const char *file): 0 = done */
#define UNPACK    0x70a7cu              /* int (const char *file): 0 = done */
#define P_EVSRC   0x191d4u              /* anolis_default_event_source@plt */
#define P_UNLOCK  0x19c3cu              /* anolis_event_src_unlock@plt */
#define P_LOCK    0x1a428u              /* anolis_event_src_lock@plt */
#define CAL_SETUP "/tmp/cal_setup.bk"
#define DIR_ASLF  "etc/aslf/"           /* in /dso/app, where phoenix runs */

#define U8(a)  (*(const volatile uint8_t *)(uintptr_t)(a))
#define I32(a) (*(volatile int32_t *)(uintptr_t)(a))

static uint8_t g_old[CAL_LEN];
static int g_have;

static int cal(int x) __attribute__((used, noinline));
static int cal(int x)
{
    int (*step)(int) = (int (*)(int))CAL;
    int state = I32(CAL_STATE);
    if (state == 0) { memcpy(g_old, (const void *)CAL_RAM, CAL_LEN); g_have = 1; }
    if (state != 10 || !g_have) return step(x);
    g_have = 0;
    int err = I32(CAL_ERR), quit = !err && U8(CAL_QUIT);
    if (!err && !quit) return step(x);              /* all the way through */
    if (quit) I32(CAL_ERR) = 0xa0000;               /* phoenix's codes begin with the state too: "given up" */
    int r = step(x);
    void *src = ((void *(*)(void))P_EVSRC)();
    ((void (*)(void *))P_LOCK)(src);
    memcpy((void *)CAL_RAM, g_old, CAL_LEN);
    if (!((int (*)(const char *))RECALL)(CAL_SETUP)) unlink(CAL_SETUP);
    if (quit) {
        I32(CAL_KEY) = 0;
        ((void (*)(const char *, int))CAL_SAY)("Cancelled. The old calibration stays.", 0);
    }
    ((void (*)(void *))P_UNLOCK)(src);
    return r;
}

/* ---- setup files ---- */
static void note(const char *file, const char *why)
{
    char s[200];
    int n = snprintf(s, sizeof s, "dsomod: setup file %.80s %s: not loaded\n", file, why);
    if (n > 0) (void)!write(2, s, (size_t)n);
}

static off_t length(int fd)             /* (fstat would need a newer glibc than the scope's) */
{
    off_t n = lseek(fd, 0, SEEK_END);
    return lseek(fd, 0, SEEK_SET) ? -1 : n;
}

static int same(const char *path, const psetup_file_t *f)
{
    uint8_t b[512];
    int fd = open(path, O_RDONLY | O_CLOEXEC), ok = fd >= 0 && length(fd) == (off_t)f->size;
    for (uint32_t at = 0; ok && at < f->size; ) {
        ssize_t n = read(fd, b, sizeof b);
        ok = n > 0 && (uint32_t)n <= f->size - at && !memcmp(b, f->data + at, (size_t)n);
        if (ok) at += (uint32_t)n;
    }
    if (fd >= 0) close(fd);
    return ok;
}

static int put(const char *path, const psetup_file_t *f)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644), ok = fd >= 0;
    for (uint32_t at = 0; ok && at < f->size; ) {
        ssize_t n = write(fd, f->data + at, f->size - at);
        ok = n > 0;
        if (ok) at += (uint32_t)n;
    }
    if (fd >= 0 && close(fd)) ok = 0;
    return ok;
}

static int unpack(const char *file) __attribute__((used, noinline));
static int unpack(const char *file)
{
    static psetup_file_t f[PSETUP_FILES];           /* only the screen's thread and SCPI's, one after the other (the lock) */
    char path[96], tmp[104];
    const char *why = "cannot be read";
    uint8_t change[PSETUP_FILES] = { 0 };
    int n = 0, ok = 0, fd = open(file, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    uint8_t *b = NULL;
    off_t size = length(fd);
    if (size > (off_t)PSETUP_MAX) why = "holds no setups";
    else if (size >= 0 && (b = malloc((size_t)size + 1))) {
        off_t at = 0;
        ssize_t r;
        while (at < size && (r = read(fd, b + at, (size_t)(size - at))) > 0) at += r;
        if (at == size) n = psetup_read(b, (uint32_t)at, f, &why);
    }
    close(fd);
    if (n) {
        ok = 1;
        for (int i = 0; ok && i < n; i++) {
            snprintf(path, sizeof path, DIR_ASLF "%s", f[i].name);
            if (same(path, &f[i])) continue;        /* (less wear for the flash) */
            snprintf(tmp, sizeof tmp, "%s.new", path);
            change[i] = 1;
            ok = put(tmp, &f[i]);
        }
        if (!ok) why = "cannot be unpacked, no room";
        for (int i = 0; i < n; i++) if (change[i]) {
            snprintf(path, sizeof path, DIR_ASLF "%s", f[i].name);
            snprintf(tmp, sizeof tmp, "%s.new", path);
            if (!ok) unlink(tmp);
            else if (rename(tmp, path)) unlink(tmp);
        }
    }
    free(b);
    if (!ok) note(file, why);
    return ok ? 0 : -1;
}

/* ---- */
static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static int jump(uint32_t at, void *to)
{
    uintptr_t pg = at & ~0xfffu, len = (at + 8 - pg + 0xfff) & ~0xfffu;
    if (syscall(SYS_mprotect, pg, len, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)at;
    f[1] = (uint32_t)(uintptr_t)to;
    f[0] = 0xe51ff004;                          /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, len, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, pg, pg + len, 0);         /* __ARM_NR_cacheflush */
    return 0;
}

typedef struct { uint32_t at, n, fnv; } code_t;
static uint32_t differs(const code_t *c, unsigned n)
{
    for (unsigned i = 0; i < n; i++) if (fnv1a(c[i].at, c[i].n) != c[i].fnv) return c[i].at;
    return 0;
}

/* from phook.c's background hook, once */
HIDDEN void psafe_start(void);
void psafe_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    static const code_t U[] = { { UNPACK, 324, 0xacdc3bef } };
    static const code_t C[] = {
        { CAL, 60, 0x396677fe }, { SITE_A - 8, 16, 0x9bf35726 }, { SITE_B - 8, 16, 0x85949a52 }, { 0x7fc30u, 136, 0x4dd288c4 },
        { 0x80490u, 152, 0xcdee19f5 }, { CAL_SAY, 176, 0xc7b4ae15 }, { RECALL, 68, 0xe065a19e },
    };
    uint32_t at = differs(U, sizeof U / sizeof U[0]);
    if (at) phook_report_at("setup_file", "stock", "the code at ", at, " differs: a damaged setup file is loaded as far as it goes");
    else if (jump(UNPACK, (void *)unpack)) phook_report("setup_file", "stock", "no room for the jump: a damaged setup file is loaded as far as it goes");
    else phook_report("setup_file", "on", "a damaged setup file is refused as a whole");
    at = differs(C, sizeof C / sizeof C[0]);
    if (at) phook_report_at("cal_stop", "stock", "the code at ", at, " differs: a calibration given up counts as done");
    else if (pla_call_hook(SITE_A, VENEER_A, (void *)cal) || pla_call_hook(SITE_B, VENEER_B, (void *)cal))
        phook_report("cal_stop", "stock", "no room for the jump: a calibration given up counts as done");
    else phook_report("cal_stop", "on", "a calibration given up or failed leaves the old one");
}
