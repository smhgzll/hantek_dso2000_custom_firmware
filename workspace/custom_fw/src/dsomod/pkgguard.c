/* pkgguard.c - what every package and recovery command checks first
 * (docs/RECOVERY.md B9, B14, B15)
 *
 *   dsomod lock take WHO [PID] [--wait SECS]
 *                                one package or recovery command at a time
 *   dsomod lock drop [PID]
 *   dsomod lock status
 *   dsomod preflight [--model-optional] [--room PATH KB]...
 *                                a suniv DSO2000 with the known flash layout and
 *                                model, and room on the flash or the stick
 *
 * The lock is a folder in /tmp (a tmpfs: it never outlives a start) with a
 * file that names its holder: "PID STARTTIME WHO". A holder that has ended
 * (its PID gone, or a different process with that PID) leaves a stale lock
 * that the next taker removes. A command run by the holder (a package that
 * runs "dsomod kernel flash", restore.sh run by the restore package) finds
 * the holder among its parents and goes on without a lock of its own.
 * Exit codes: 0 taken or held by a parent, 1 busy or refused.
 */
#include "dsomod.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#define LOCK_DIR   "/tmp/dsomod-pkg.lock"
#define LOCK_OWNER LOCK_DIR "/owner"

/* ------------------------------------------------------------------ processes */
/* fields of /proc/PID/stat after the command name: 1 = state, 2 = ppid,
 * 20 = start time (clock ticks after boot) */
static int stat_field(int pid, int field, unsigned long long *v)
{
    char p[40], b[1024];
    snprintf(p, sizeof p, "/proc/%d/stat", pid);
    if (read_file(p, b, sizeof b) < 0) return -1;
    char *s = strrchr(b, ')');
    if (!s) return -1;
    s++;
    for (int i = 1; i <= field; i++) {
        while (*s == ' ') s++;
        if (!*s) return -1;
        if (i == field) { *v = strtoull(s, NULL, 10); return 0; }
        while (*s && *s != ' ') s++;
    }
    return -1;
}

static unsigned long long pid_start(int pid)
{
    unsigned long long v;
    return pid > 0 && stat_field(pid, 20, &v) == 0 ? v : 0;
}

static int pid_parent(int pid)
{
    unsigned long long v;
    return stat_field(pid, 2, &v) == 0 ? (int)v : 0;
}

static int is_parent_of_self(int pid)
{
    int p = getppid();
    for (int i = 0; i < 64 && p > 1; i++) {
        if (p == pid) return 1;
        p = pid_parent(p);
    }
    return 0;
}

/* ------------------------------------------------------------------ the lock */
typedef struct { int pid; unsigned long long start; char who[64]; } owner_t;

static int owner_read(owner_t *o)
{
    char b[160];
    memset(o, 0, sizeof *o);
    if (read_file(LOCK_OWNER, b, sizeof b) < 0) return -1;
    int n = 0;
    if (sscanf(b, "%d %llu %n", &o->pid, &o->start, &n) < 2 || o->pid <= 0) return -1;
    snprintf(o->who, sizeof o->who, "%s", b + n);
    o->who[strcspn(o->who, "\r\n")] = 0;
    return 0;
}

/* 'R', 'S', 'D', ... or 0 when there is no such process */
static char pid_state(int pid)
{
    char p[40], b[1024];
    snprintf(p, sizeof p, "/proc/%d/stat", pid);
    if (read_file(p, b, sizeof b) < 0) return 0;
    char *s = strrchr(b, ')');
    return s && s[1] == ' ' ? s[2] : 0;
}

/* an ended holder that its parent has not reaped yet (a zombie) has ended */
static int owner_alive(const owner_t *o)
{
    if (!o->start || pid_start(o->pid) != o->start) return 0;
    char st = pid_state(o->pid);
    return st && st != 'Z' && st != 'X';
}

static int owner_write(int pid, const char *who)
{
    char b[160];
    int l = snprintf(b, sizeof b, "%d %llu %.60s\n", pid, pid_start(pid), who);
    FILE *f = fopen(LOCK_OWNER ".new", "w");
    if (!f) return -1;
    int ok = fwrite(b, 1, (size_t)l, f) == (size_t)l;
    if (fclose(f) || !ok) return -1;
    return rename(LOCK_OWNER ".new", LOCK_OWNER);
}

static void lock_remove(void)
{
    unlink(LOCK_OWNER); unlink(LOCK_OWNER ".new");
    rmdir(LOCK_DIR);
}

/* 0 taken, 2 held by a parent (or by PID already), 1 busy; *why says who */
static int lock_take(int pid, const char *who, char *why, size_t wl)
{
    why[0] = 0;
    for (int tries = 0; tries < 50; tries++) {
        if (mkdir(LOCK_DIR, 0755) == 0) {
            if (owner_write(pid, who) == 0) return 0;
            snprintf(why, wl, "cannot write %s: %s", LOCK_OWNER, strerror(errno));
            lock_remove();
            return 1;
        }
        if (errno != EEXIST) { snprintf(why, wl, "cannot make %s: %s", LOCK_DIR, strerror(errno)); return 1; }
        owner_t o;
        if (owner_read(&o)) {
            /* a taker between mkdir and its owner file, or one that died there */
            struct stat st;
            if (stat(LOCK_DIR, &st) == 0 && time(NULL) - st.st_mtime > 5) lock_remove();
            else usleep(100000);
            continue;
        }
        if (owner_alive(&o)) {
            if (o.pid == pid || is_parent_of_self(o.pid)) {
                snprintf(why, wl, "%s (pid %d)", o.who, o.pid);
                return 2;
            }
            snprintf(why, wl, "%s (pid %d) is running", o.who, o.pid);
            return 1;
        }
        klog("lock: removed a stale lock of %s (pid %d)", o.who, o.pid);
        /* rename first: two takers cannot both remove the new holder's lock */
        char stale[64];
        snprintf(stale, sizeof stale, LOCK_DIR ".stale.%d", (int)getpid());
        if (rename(LOCK_DIR, stale) == 0) {
            char f[96];
            snprintf(f, sizeof f, "%s/owner", stale); unlink(f);
            snprintf(f, sizeof f, "%s/owner.new", stale); unlink(f);
            rmdir(stale);
        }
    }
    snprintf(why, wl, "the lock %s stays taken", LOCK_DIR);
    return 1;
}

static int lock_drop(int pid)
{
    owner_t o;
    if (owner_read(&o) || o.pid != pid) return 1;
    lock_remove();
    return 0;
}

static int g_locked_pid;
static void lock_atexit(void) { if (g_locked_pid) lock_drop(g_locked_pid); }

/* for the C commands that write the flash or the EEPROM: 0 go on, 1 busy
 * (a message was printed). The lock is dropped when the process exits. */
int pkg_lock(const char *who)
{
    char why[160];
    int r = lock_take((int)getpid(), who, why, sizeof why);
    if (r == 1) {
        fprintf(stderr, "REFUSED: %s - another package or recovery command is running; nothing was written\n", why);
        klog("lock: %s refused, %s", who, why);
        return 1;
    }
    if (r == 0) { g_locked_pid = (int)getpid(); atexit(lock_atexit); }
    return 0;
}

static int cmd_lock(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "status";
    char why[160];
    if (!strcmp(sub, "take") && argc >= 3) {
        int pid = getppid(), wait = 0;
        for (int i = 3; i < argc; i++) {
            if (!strcmp(argv[i], "--wait") && i + 1 < argc) wait = atoi(argv[++i]);
            else pid = atoi(argv[i]);
        }
        if (pid <= 0 || !pid_start(pid)) { fprintf(stderr, "lock: no process %d\n", pid); return 1; }
        int r = lock_take(pid, argv[2], why, sizeof why);
        /* a package waits for the one before it rather than give up at once */
        for (int t = 0; r == 1 && t < wait; t++) {
            if (!t) { printf("waiting up to %d s: %s\n", wait, why); fflush(stdout); }
            sleep(1);
            r = lock_take(pid, argv[2], why, sizeof why);
        }
        if (r == 1) {
            printf("busy: %s - nothing was done; try again when it has finished\n", why);
            klog("lock: %s refused, %s", argv[2], why);
            return 1;
        }
        if (r == 2) printf("lock held by %s\n", why);
        return 0;
    }
    if (!strcmp(sub, "drop")) {
        int pid = argc > 2 ? atoi(argv[2]) : getppid();
        return lock_drop(pid);
    }
    if (!strcmp(sub, "status")) {
        owner_t o;
        if (owner_read(&o)) { printf("free\n"); return 0; }
        printf("%s: %s (pid %d)\n", owner_alive(&o) ? "taken" : "stale", o.who, o.pid);
        return 0;
    }
    fprintf(stderr, "usage: dsomod lock take WHO [PID] [--wait SECS] | drop [PID] | status\n");
    return 1;
}

/* ------------------------------------------------------------------ the board */
/* the DSO2000 models of this firmware (all run phoenix 20250418) */
static const char *const models[] = { "DSO2C10", "DSO2C15", "DSO2D10", "DSO2D15" };

/* the flash layout of every DSO2000 scope (docs/RECOVERY.md "Flash layout"):
 * the names in this order; the partitions dsomod writes also by size */
static const struct { const char *name; unsigned size; } parts[] = {
    { "boot", 0x300000 }, { "cache", 0 }, { "dtb", 0x200000 },
    { "kernel", 0x600000 }, { "rootfs", 0 }, { "data", 0 },
};
#define NPARTS (int)(sizeof parts / sizeof parts[0])

static int check_layout(char *why, size_t wl)
{
    FILE *f = fopen("/proc/mtd", "r");
    if (!f) { snprintf(why, wl, "no /proc/mtd"); return 1; }
    char l[160]; int i = 0, bad = 0;
    while (fgets(l, sizeof l, f)) {
        int n; unsigned sz, es; char nm[64];
        if (sscanf(l, "mtd%d: %x %x \"%63[^\"]\"", &n, &sz, &es, nm) != 4) continue;
        if (n != i || i >= NPARTS || strcmp(nm, parts[i].name) || (parts[i].size && sz != parts[i].size)) {
            snprintf(why, wl, "flash partition mtd%d is \"%s\" (%u KiB); a DSO2000 has %s here", n, nm, sz >> 10,
                     i < NPARTS ? parts[i].name : "none");
            bad = 1; break;
        }
        i++;
    }
    fclose(f);
    if (!bad && i != NPARTS) { snprintf(why, wl, "%d flash partitions, a DSO2000 has %d", i, NPARTS); bad = 1; }
    return bad;
}

/* 0 ok; 1 refused (why says it) */
static int check_board(int model_optional, char *model, size_t ml, char *why, size_t wl)
{
    char buf[1024];
    int suniv = 0;
    model[0] = 0;
    int n = read_file("/proc/device-tree/compatible", buf, sizeof buf);
    for (char *p = buf; n > 0 && p < buf + n; p += strlen(p) + 1)
        if (strstr(p, "allwinner,suniv")) suniv = 1;
    if (!suniv) { snprintf(why, wl, "the device tree is not an Allwinner suniv (F1C100s/F1C200s) board"); return 1; }
    if (check_layout(why, wl)) return 1;
    if (sysinf_get("Model", model, ml) || !model[0]) {
        snprintf(model, ml, "unknown");
        if (model_optional) return 0;
        snprintf(why, wl, "the model is unknown (no Model= in /cache/system.inf)");
        return 1;
    }
    for (size_t i = 0; i < sizeof models / sizeof models[0]; i++)
        if (!strcmp(model, models[i])) return 0;
    snprintf(why, wl, "the model %.20s is not a DSO2C10, DSO2C15, DSO2D10 or DSO2D15", model);
    return 1;
}

static int cmd_preflight(int argc, char **argv)
{
    int model_optional = 0, bad = 0;
    char why[200], model[32];
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--model-optional")) model_optional = 1;
    if (check_board(model_optional, model, sizeof model, why, sizeof why)) {
        printf("REFUSED: %s\n", why);
        klog("preflight: refused, %s", why);
        return 1;
    }
    printf("board: suniv, DSO2000 flash layout, model %s%s\n", model,
           strcmp(model, "unknown") ? "" : " (system.inf has none: going on)");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--model-optional")) continue;
        if (!strcmp(argv[i], "--room") && i + 2 < argc) {
            const char *path = argv[++i];
            long need = atol(argv[++i]);
            struct statvfs v;
            if (statvfs(path, &v)) { printf("REFUSED: %s: %s\n", path, strerror(errno)); bad = 1; continue; }
            long long kb = (long long)v.f_bavail * (long long)v.f_frsize / 1024;
            if (kb < need) {
                printf("REFUSED: not enough room on %s: %ld KB needed, %lld KB free\n", path, need, kb);
                klog("preflight: refused, %s has %lld KB free, %ld needed", path, kb, need);
                bad = 1;
            } else printf("room: %s %lld KB free (%ld KB needed)\n", path, kb, need);
            continue;
        }
        fprintf(stderr, "usage: dsomod preflight [--model-optional] [--room PATH KB]...\n");
        return 1;
    }
    return bad;
}

int cmd_pkgguard(int argc, char **argv)
{
    if (!strcmp(argv[0], "lock")) return cmd_lock(argc, argv);
    return cmd_preflight(argc, argv);
}
