/* rfs.c - put the root file system back from a backup's fs_rootfs.tar.gz while
 * Linux runs from it (docs/RESTORE.md, item "rootfs")
 *
 *   gunzip -c fs_rootfs.tar.gz | dsomod rootfs check [--root DIR] [--list FILE] [--extras]
 *   gunzip -c fs_rootfs.tar.gz | dsomod rootfs apply [--root DIR] [--list FILE] [--remove-extras]
 *
 * The tar stream comes from the backup (backup.sh: tar -czf of bin sbin lib usr
 * etc opt root www boot liexec). check compares every member with the scope and
 * writes nothing. apply writes only what differs:
 *   - a file is written next to its target as .dsomod-rst.<name>, synced, given
 *     the member's owner, mode and time, then renamed over the target. A rename
 *     is atomic on UBIFS, so after a power cut each file is either the old or
 *     the new one: the scope keeps booting at every moment;
 *   - symbolic and hard links are made under the temporary name and renamed
 *     the same way; missing folders are created; owner and mode are fixed in place;
 *   - nothing on another file system (mount points under the root) is touched.
 * Files that are on the scope but not in the backup ("extras") are listed with
 * --extras; --remove-extras deletes them, except under etc/dsomod (kernel
 * records the stock kernel package needs) and never when one of them is a file
 * the system cannot start without (then the archive is incomplete: refused).
 *
 * The archive is checked as it is read: header checksums, safe names (no "..",
 * no absolute paths after the leading "/" or "./" is removed), a proper end.
 * check refuses (exit 1) when any of that fails, so apply never starts on a
 * damaged archive when the caller runs check first, as restore.sh does.
 *
 * Exit: 0 done (check: nothing differs, or the differences listed),
 *       1 refused / bad archive (nothing written), 2 a write failed part way
 *       (every file is still whole: old or new)
 */
#include "dsomod.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>

#define TBLK 512
#define TMP_PREFIX ".dsomod-rst."

typedef struct {
    char path[512];                   /* member path, relative, no leading ./ or / */
    char link[512];                   /* symlink target / hard link source */
    unsigned mode, uid, gid;
    long long size, mtime;
    char type;
} member_t;

static struct {
    const char *root;                 /* destination root, "/" on the scope */
    int apply, extras, remove_extras;
    FILE *list;
    dev_t rootdev;
    /* counters */
    long same, differ, missing, links, dirs, meta, skipped, other, written, removed, errors, unsafe;
    long long biggest;                /* largest file that has to be written */
    /* member names seen (for extras) */
    char **names; size_t nnames, cap;
} R;

static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
    putchar('\n'); fflush(stdout);
}

static void note(const char *what, const char *path)
{
    if (R.list) fprintf(R.list, "%s %s\n", what, path);
}

/* ------------------------------------------------------------------ name set */
static uint32_t hname(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }

static void names_add(const char *p)
{
    if (R.nnames * 2 >= R.cap) {
        size_t nc = R.cap ? R.cap * 2 : 8192;
        char **n = calloc(nc, sizeof *n);
        if (!n) return;
        for (size_t i = 0; i < R.cap; i++)
            if (R.names[i]) { size_t j = hname(R.names[i]) & (nc - 1); while (n[j]) j = (j + 1) & (nc - 1); n[j] = R.names[i]; }
        free(R.names); R.names = n; R.cap = nc;
    }
    size_t j = hname(p) & (R.cap - 1);
    while (R.names[j]) { if (!strcmp(R.names[j], p)) return; j = (j + 1) & (R.cap - 1); }
    R.names[j] = strdup(p);
    if (R.names[j]) R.nnames++;
}

static int names_has(const char *p)
{
    if (!R.cap) return 0;
    size_t j = hname(p) & (R.cap - 1);
    while (R.names[j]) { if (!strcmp(R.names[j], p)) return 1; j = (j + 1) & (R.cap - 1); }
    return 0;
}

/* ------------------------------------------------------------------ tar reading */
static int read_full(int fd, void *b, size_t n)
{
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, (char *)b + got, n - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        got += r;
    }
    return 0;
}

static long long oct(const char *p, size_t n)
{
    long long v = 0; size_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == 0)) i++;
    for (; i < n && p[i] >= '0' && p[i] <= '7'; i++) v = v * 8 + (p[i] - '0');
    return v;
}

static int hdr_ok(const uint8_t *h)
{
    unsigned sum = 0;
    for (int i = 0; i < TBLK; i++) sum += (i >= 148 && i < 156) ? ' ' : h[i];
    return sum == (unsigned)oct((const char *)h + 148, 8);
}

/* strip "/" and "./", refuse ".." and empty names */
static int clean_name(char *p)
{
    char *s = p;
    for (;;) {
        if (*s == '/') s++;
        else if (s[0] == '.' && s[1] == '/') s += 2;
        else break;
    }
    memmove(p, s, strlen(s) + 1);
    size_t n = strlen(p);
    while (n && p[n - 1] == '/') p[--n] = 0;
    if (!n || !strcmp(p, ".")) return 1;                         /* the root itself: skipped */
    for (char *c = p; *c; ) {
        char *e = strchr(c, '/'); size_t l = e ? (size_t)(e - c) : strlen(c);
        if (l == 2 && c[0] == '.' && c[1] == '.') return -1;
        if (l == 0) return -1;
        c += l; if (*c) c++;
    }
    return 0;
}

static int skip_data(long long size)
{
    uint8_t b[TBLK];
    for (long long n = (size + TBLK - 1) / TBLK; n > 0; n--) if (read_full(0, b, TBLK)) return -1;
    return 0;
}

/* pax extended header: path= and linkpath= records only */
static int read_pax(long long size, member_t *m)
{
    if (size <= 0 || size > 65536) return skip_data(size);
    long long padded = (size + TBLK - 1) / TBLK * TBLK;
    char *b = malloc(padded + 1);
    if (!b || read_full(0, b, padded)) { free(b); return -1; }
    b[size] = 0;
    for (char *p = b; p < b + size; ) {
        long len = strtol(p, NULL, 10);
        char *sp = strchr(p, ' ');
        if (len <= 0 || !sp || p + len > b + size) break;
        char *kv = sp + 1, *end = p + len - 1;             /* end: the '\n' */
        if (!strncmp(kv, "path=", 5)) snprintf(m->path, sizeof m->path, "%.*s", (int)(end - kv - 5), kv + 5);
        if (!strncmp(kv, "linkpath=", 9)) snprintf(m->link, sizeof m->link, "%.*s", (int)(end - kv - 9), kv + 9);
        p += len;
    }
    free(b);
    return 0;
}

/* next member header; 1 = end of archive, -1 = damaged */
static int next_member(member_t *m)
{
    uint8_t h[TBLK];
    char longname[512] = "", longlink[512] = "";
    member_t pax; memset(&pax, 0, sizeof pax);
    for (;;) {
        if (read_full(0, h, TBLK)) return -1;
        int zero = 1; for (int i = 0; i < TBLK && zero; i++) zero = !h[i];
        if (zero) {                                       /* end: a second zero block should follow */
            if (read_full(0, h, TBLK)) return 1;
            return 1;
        }
        if (!hdr_ok(h)) return -1;
        char type = h[156];
        long long size = oct((const char *)h + 124, 12);
        if (type == 'L' || type == 'K') {                 /* GNU long name / long link */
            char *dst = type == 'L' ? longname : longlink;
            if (size <= 0 || size >= 512) { if (skip_data(size)) return -1; dst[0] = 0; continue; }
            uint8_t b[512];
            if (read_full(0, b, TBLK)) return -1;
            memcpy(dst, b, size); dst[size] = 0;
            if (skip_data(size - TBLK > 0 ? size - TBLK : 0)) return -1;
            continue;
        }
        if (type == 'x') { if (read_pax(size, &pax)) return -1; continue; }
        if (type == 'g') { if (skip_data(size)) return -1; continue; }
        memset(m, 0, sizeof *m);
        if (!memcmp(h + 257, "ustar", 5) && h[345])
            snprintf(m->path, sizeof m->path, "%.155s/%.100s", (const char *)h + 345, (const char *)h);
        else snprintf(m->path, sizeof m->path, "%.100s", (const char *)h);
        snprintf(m->link, sizeof m->link, "%.100s", (const char *)h + 157);
        if (longname[0]) snprintf(m->path, sizeof m->path, "%s", longname);
        if (longlink[0]) snprintf(m->link, sizeof m->link, "%s", longlink);
        if (pax.path[0]) snprintf(m->path, sizeof m->path, "%s", pax.path);
        if (pax.link[0]) snprintf(m->link, sizeof m->link, "%s", pax.link);
        m->mode = oct((const char *)h + 100, 8) & 07777;
        m->uid = oct((const char *)h + 108, 8);
        m->gid = oct((const char *)h + 116, 8);
        m->size = size;
        m->mtime = oct((const char *)h + 136, 12);
        m->type = type ? type : '0';
        if (m->type == '7') m->type = '0';
        if (m->type != '0') m->size = 0;
        if (m->type != '0' && size && skip_data(size)) return -1;   /* links/dirs carry no data */
        return 0;
    }
}

/* ------------------------------------------------------------------ helpers */
static void full_path(const char *rel, char *p, size_t pl)
{
    snprintf(p, pl, "%s%s%s", R.root, R.root[strlen(R.root) - 1] == '/' ? "" : "/", rel);
}

static void tmp_path(const char *full, char *t, size_t tl)
{
    const char *b = strrchr(full, '/');
    snprintf(t, tl, "%.*s" TMP_PREFIX "%s", (int)(b ? b - full + 1 : 0), full, b ? b + 1 : full);
}

/* the folder that holds `full` is on the root's file system */
static int on_root_fs(const char *full)
{
    char d[600]; snprintf(d, sizeof d, "%s", full);
    char *s = strrchr(d, '/');
    if (s) { if (s == d) s[1] = 0; else *s = 0; }
    struct stat st;
    if (stat(d, &st)) return 1;                    /* missing folder: created on the root fs */
    return st.st_dev == R.rootdev;
}

static int enough_space(const char *full, long long need)
{
    char d[600]; snprintf(d, sizeof d, "%s", full);
    char *s = strrchr(d, '/'); if (s) { if (s == d) s[1] = 0; else *s = 0; }
    struct statvfs v;
    if (statvfs(d, &v)) return 1;
    return (unsigned long long)v.f_bavail * v.f_bsize >= (unsigned long long)need + 256 * 1024;
}

static int mkdirs(const char *full, unsigned mode)     /* parents of full */
{
    char d[600]; snprintf(d, sizeof d, "%s", full);
    for (char *p = d + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(d, 0755) && errno != EEXIST) return -1;
        *p = '/';
    }
    (void)mode;
    return 0;
}

static void set_meta(int fd, const char *path, const member_t *m, int is_link)
{
    if (is_link) { lchown(path, m->uid, m->gid); return; }
    if (fd >= 0) {
        fchown(fd, m->uid, m->gid);
        fchmod(fd, m->mode);                           /* after chown: chown clears setuid */
        struct timespec ts[2] = { { m->mtime, 0 }, { m->mtime, 0 } };
        futimens(fd, ts);
    } else {
        chown(path, m->uid, m->gid);
        chmod(path, m->mode);
    }
}

static int meta_differs(const struct stat *st, const member_t *m)
{
    return (st->st_mode & 07777) != m->mode || st->st_uid != m->uid || st->st_gid != m->gid;
}

/* ------------------------------------------------------------------ one member */
/* the temporary new file next to `full`, holding the first `off` bytes of the
 * live file (they matched the backup); -1 and *fail on error */
static int start_tmp(const char *full, const member_t *m, char *tp, size_t tl, int live, long long off, int *fail)
{
    if (!enough_space(full, m->size)) { out("  NOT ENOUGH SPACE for %s (%lld bytes)", m->path, m->size); *fail = 1; return -1; }
    if (mkdirs(full, 0755)) { out("  cannot create the folder of %s: %s", m->path, strerror(errno)); *fail = 1; return -1; }
    tmp_path(full, tp, tl); unlink(tp);
    int fd = open(tp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) { out("  cannot write %s: %s", tp, strerror(errno)); *fail = 1; return -1; }
    uint8_t b[16384];
    for (long long o = 0; o < off; ) {
        size_t k = off - o > (long long)sizeof b ? sizeof b : (size_t)(off - o);
        if (pread(live, b, k, o) != (ssize_t)k || write(fd, b, k) != (ssize_t)k) {
            out("  cannot copy %s: %s", m->path, strerror(errno)); close(fd); unlink(tp); *fail = 1; return -1;
        }
        o += k;
    }
    return fd;
}

static int do_file(const member_t *m, const char *full)
{
    struct stat st; int live = -1;
    int exists = !lstat(full, &st);
    if (exists && S_ISDIR(st.st_mode)) {
        out("  conflict: %s is a folder on the scope, a file in the backup - skipped", m->path);
        note("conflict", m->path); R.other++;
        return skip_data(m->size);
    }
    if (exists && S_ISREG(st.st_mode)) live = open(full, O_RDONLY);
    int diff = !(live >= 0 && st.st_size == m->size), fail = 0, tmp = -1;
    char tp[600] = "";
    static uint8_t buf[16384], lb[16384];          /* 16384: a whole number of tar blocks */
    if (diff && R.apply) tmp = start_tmp(full, m, tp, sizeof tp, live, 0, &fail);
    for (long long off = 0, left = m->size; left > 0; ) {
        size_t n = left > (long long)sizeof buf ? sizeof buf : (size_t)left;
        if (read_full(0, buf, (n + TBLK - 1) / TBLK * TBLK)) {          /* the stream broke */
            if (live >= 0) close(live);
            if (tmp >= 0) { close(tmp); unlink(tp); }
            return -1;
        }
        if (!diff && (pread(live, lb, n, off) != (ssize_t)n || memcmp(lb, buf, n))) {
            diff = 1;
            if (R.apply) tmp = start_tmp(full, m, tp, sizeof tp, live, off, &fail);
        }
        if (diff && tmp >= 0 && !fail && write(tmp, buf, n) != (ssize_t)n) {
            out("  write %s failed: %s", tp, strerror(errno)); fail = 1;
        }
        off += n; left -= n;
    }
    if (live >= 0) close(live);
    if (fail) { if (tmp >= 0) { close(tmp); unlink(tp); } R.errors++; note("failed", m->path); return 0; }
    if (!diff) {
        R.same++;
        if (meta_differs(&st, m)) {
            R.meta++; note("mode", m->path);
            if (R.apply) set_meta(-1, full, m, 0);
        }
        return 0;
    }
    if (exists) { R.differ++; note("differs", m->path); } else { R.missing++; note("missing", m->path); }
    if (m->size > R.biggest) R.biggest = m->size;
    if (!R.apply) return 0;
    set_meta(tmp, tp, m, 0);
    if (fsync(tmp) | close(tmp)) { out("  sync %s failed: %s", tp, strerror(errno)); unlink(tp); R.errors++; return 0; }
    if (rename(tp, full)) { out("  rename to %s failed: %s", m->path, strerror(errno)); unlink(tp); R.errors++; return 0; }
    R.written++;
    return 0;
}

static int do_symlink(const member_t *m, const char *full)
{
    struct stat st; char cur[512];
    int exists = !lstat(full, &st);
    if (exists && S_ISLNK(st.st_mode)) {
        ssize_t n = readlink(full, cur, sizeof cur - 1);
        if (n >= 0) { cur[n] = 0; if (!strcmp(cur, m->link)) { R.same++; return 0; } }
    }
    if (exists && S_ISDIR(st.st_mode)) { out("  conflict: %s is a folder on the scope, a link in the backup - skipped", m->path); note("conflict", m->path); R.other++; return 0; }
    R.links++; note(exists ? "link" : "missing", m->path);
    if (!R.apply) return 0;
    char tp[600]; tmp_path(full, tp, sizeof tp); unlink(tp);
    if (mkdirs(full, 0755) || symlink(m->link, tp)) { out("  cannot make link %s: %s", m->path, strerror(errno)); R.errors++; return 0; }
    set_meta(-1, tp, m, 1);
    if (rename(tp, full)) { out("  rename to %s failed: %s", m->path, strerror(errno)); unlink(tp); R.errors++; return 0; }
    R.written++;
    return 0;
}

static int do_hardlink(const member_t *m, const char *full)
{
    char src[600], lk[512]; snprintf(lk, sizeof lk, "%s", m->link);
    if (clean_name(lk)) { R.unsafe++; out("  unsafe link source %s", m->link); return 0; }
    full_path(lk, src, sizeof src);
    struct stat a, b;
    if (!lstat(full, &a) && !lstat(src, &b) && a.st_ino == b.st_ino && a.st_dev == b.st_dev) { R.same++; return 0; }
    if (!lstat(full, &a) && S_ISDIR(a.st_mode)) { R.other++; note("conflict", m->path); return 0; }
    R.links++; note("hardlink", m->path);
    if (!R.apply) return 0;
    char tp[600]; tmp_path(full, tp, sizeof tp); unlink(tp);
    if (mkdirs(full, 0755) || link(src, tp)) { out("  cannot link %s: %s", m->path, strerror(errno)); R.errors++; return 0; }
    if (rename(tp, full)) { out("  rename to %s failed: %s", m->path, strerror(errno)); unlink(tp); R.errors++; return 0; }
    R.written++;
    return 0;
}

static int do_dir(const member_t *m, const char *full)
{
    struct stat st;
    if (!lstat(full, &st)) {
        if (!S_ISDIR(st.st_mode)) { out("  conflict: %s is not a folder on the scope - skipped", m->path); note("conflict", m->path); R.other++; return 0; }
        if (meta_differs(&st, m)) { R.meta++; note("mode", m->path); if (R.apply) set_meta(-1, full, m, 0); }
        return 0;
    }
    R.dirs++; note("missing-dir", m->path);
    if (!R.apply) return 0;
    if (mkdirs(full, 0755) || mkdir(full, m->mode)) { out("  cannot create %s: %s", m->path, strerror(errno)); R.errors++; return 0; }
    set_meta(-1, full, m, 0);
    R.written++;
    return 0;
}

/* ------------------------------------------------------------------ extras */
/* files the system cannot start without: when one of them is "extra", the
 * archive is incomplete and nothing is removed */
static const char *const CRITICAL[] = {
    "bin/busybox", "bin/sh", "sbin/init", "etc/inittab", "etc/init.d/rcS", "etc/fstab",
    "etc/passwd", "lib/libc.so.6", "lib/ld-linux.so.3", NULL
};
static int is_critical(const char *rel)
{
    for (int i = 0; CRITICAL[i]; i++) if (!strcmp(rel, CRITICAL[i])) return 1;
    return !strncmp(rel, "lib/libc-", 9) || !strncmp(rel, "lib/ld-", 7);
}
static int is_kept(const char *rel)        /* never removed */
{
    return !strcmp(rel, "etc/dsomod") || !strncmp(rel, "etc/dsomod/", 11) || strstr(rel, TMP_PREFIX) != NULL;
}

static long n_extra, n_critical;
static void rm_tree(const char *full)
{
    struct stat st;
    if (lstat(full, &st)) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(full);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char p[700]; snprintf(p, sizeof p, "%s/%s", full, e->d_name);
                rm_tree(p);
            }
            closedir(d);
        }
        if (rmdir(full)) R.errors++;
    } else if (unlink(full)) R.errors++;
}

/* pass 0: count / list (and spot critical ones); pass 1: remove */
static void walk_extras(const char *rel, int pass)
{
    char full[700]; full_path(rel, full, sizeof full);
    DIR *d = opendir(full);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char r[700], f[800];
        snprintf(r, sizeof r, "%s/%s", rel, e->d_name);
        full_path(r, f, sizeof f);
        struct stat st;
        if (lstat(f, &st) || st.st_dev != R.rootdev) continue;    /* other file systems: not ours */
        if (names_has(r)) { if (S_ISDIR(st.st_mode)) walk_extras(r, pass); continue; }
        if (is_kept(r)) continue;
        if (pass == 0) {
            n_extra++; note(S_ISDIR(st.st_mode) ? "extra-dir" : "extra", r);
            if (is_critical(r)) n_critical++;
        } else {
            rm_tree(f);
            R.removed++;
        }
    }
    closedir(d);
}

static void extras(int remove)
{
    /* the top folders the archive holds */
    char tops[32][64]; int nt = 0;
    for (size_t i = 0; i < R.cap; i++) {
        if (!R.names[i] || strchr(R.names[i], '/')) continue;
        if (nt < 32) snprintf(tops[nt++], sizeof tops[0], "%s", R.names[i]);
    }
    n_extra = n_critical = 0;
    for (int i = 0; i < nt; i++) walk_extras(tops[i], 0);
    out("extras: %ld on the scope but not in the backup%s", n_extra, n_extra ? " (listed)" : "");
    if (!remove || !n_extra) return;
    if (n_critical) { out("REFUSED to remove extras: %ld of them are system files - the backup's archive is incomplete", n_critical); R.errors++; return; }
    for (int i = 0; i < nt; i++) walk_extras(tops[i], 1);
    out("extras removed: %ld", R.removed);
}

/* ------------------------------------------------------------------ command */
int cmd_rootfs(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "", *list = NULL;
    memset(&R, 0, sizeof R);
    R.root = "/";
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--root") && i + 1 < argc) R.root = argv[++i];
        else if (!strcmp(argv[i], "--list") && i + 1 < argc) list = argv[++i];
        else if (!strcmp(argv[i], "--extras")) R.extras = 1;
        else if (!strcmp(argv[i], "--remove-extras")) R.extras = R.remove_extras = 1;
        else { fprintf(stderr, "unexpected argument %s\n", argv[i]); return 1; }
    }
    if (!strcmp(sub, "apply")) R.apply = 1;
    else if (strcmp(sub, "check")) {
        fprintf(stderr, "usage: gunzip -c fs_rootfs.tar.gz | dsomod rootfs check|apply [--root DIR] [--list FILE] [--extras|--remove-extras]\n");
        return 1;
    }
    if (R.remove_extras && !R.apply) R.remove_extras = 0;
    if (R.apply && pkg_lock("rootfs apply")) return 1;
    if (isatty(0)) { fprintf(stderr, "rootfs: the tar archive goes to stdin\n"); return 1; }
    struct stat rs;
    if (stat(R.root, &rs) || !S_ISDIR(rs.st_mode)) { fprintf(stderr, "rootfs: %s is not a folder\n", R.root); return 1; }
    R.rootdev = rs.st_dev;
    if (list && !(R.list = fopen(list, "w"))) { fprintf(stderr, "rootfs: %s: %s\n", list, strerror(errno)); return 1; }
    if (R.apply) {                             /* never stop half way */
        signal(SIGPIPE, SIG_IGN); signal(SIGHUP, SIG_IGN);
        signal(SIGINT, SIG_IGN); signal(SIGTERM, SIG_IGN); signal(SIGQUIT, SIG_IGN);
        klog("rootfs: restoring files under %s", R.root);
    }
    member_t m; int r, members = 0, rc = 0;
    while ((r = next_member(&m)) == 0) {
        members++;
        int c = clean_name(m.path);
        if (c > 0) continue;
        if (c < 0) { R.unsafe++; out("  unsafe name in the archive: %s", m.path); if (m.type == '0' && skip_data(m.size)) { r = -1; break; } continue; }
        names_add(m.path);
        char full[600]; full_path(m.path, full, sizeof full);
        if (strstr(m.path, TMP_PREFIX)) { if (m.type == '0' && skip_data(m.size)) { r = -1; break; } continue; }
        if (!on_root_fs(full)) { R.skipped++; note("other-fs", m.path); if (m.type == '0' && skip_data(m.size)) { r = -1; break; } continue; }
        switch (m.type) {
        case '0': if (do_file(&m, full)) r = -1; break;
        case '2': do_symlink(&m, full); break;
        case '1': do_hardlink(&m, full); break;
        case '5': do_dir(&m, full); break;
        default:  R.other++; note("not-restored", m.path); break;   /* devices, fifos */
        }
        if (r < 0) break;
    }
    if (r < 0) { out("DAMAGED ARCHIVE after %d members: bad header or cut off", members); rc = 1; }
    else if (!members) { out("EMPTY ARCHIVE"); rc = 1; }
    if (R.unsafe) { out("REFUSED: %ld unsafe name(s) in the archive", R.unsafe); rc = 1; }
    out("rootfs: %d members: %ld the same, %ld differ, %ld missing, %ld links, %ld folders missing, %ld owner/mode, %ld other",
        members, R.same, R.differ, R.missing, R.links, R.dirs, R.meta, R.other);
    if (R.skipped) out("rootfs: %ld on other file systems (not touched)", R.skipped);
    if (!rc && R.extras) extras(R.remove_extras);
    if (!R.apply && R.biggest) out("largest file to write: %lld bytes", R.biggest);
    if (R.apply) {
        sync();
        out("rootfs: %ld written%s", R.written, R.errors || !R.written ? "" : ", all verified by size");
        if (R.errors) { out("rootfs: %ld FAILED (each file is whole: the old or the new one)", R.errors); rc = rc ? rc : 2; }
        klog("rootfs: done, %ld written, %ld removed, %ld failed", R.written, R.removed, R.errors);
    }
    if (R.list) fclose(R.list);
    return rc;
}
