/* wave.c - fast waveform readout ("quick fetch").
 *
 *   dsomod wave [FILE|-]      the record in memory -> FILE (default: stdout)
 *   dsomod wave --usb         -> /mnt/udisk/dsomod_wave_NNN.bin, toast when done
 *
 * phoenix's own PRIVate:WAVeform:DATA:ALL? is asked over nograb.so's SCPI
 * socket (pscpi.c), on one connection, until the whole record is read. Over
 * USB a PC needs a round trip for every packet of a few KB, which makes a
 * 2 x 4M record take minutes; here every round trip stays inside the scope.
 * The idea and the command come from phmarek's hantek-dso2000-quick-fetch
 * (GPL-3.0); this is a separate implementation, no code was taken.
 *
 * Every answer starts with a 128-byte header: "#9", then 9-digit fields
 * (packet length, total bytes of the record, position of this answer's
 * data), then the record's settings (docs/QUICK_FETCH.md). The data follows
 * the header. The file written is the first answer's 128-byte header
 * followed by the data of all answers; workspace/tools/dsomod_wave.py turns
 * it into CSV.
 */
#include "dsomod.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define WAVE_CMD   "PRIVate:WAVeform:DATA:ALL?"
#define HDR        128
#define WAVE_MAX   (64u << 20)          /* larger than any record (2 x 4M + header) */

static long field(const char *h, int at, int len)
{
    char b[16];
    if (len > 15) len = 15;
    memcpy(b, h + at, len); b[len] = 0;
    return strtol(b, NULL, 10);
}

/* WAVE_DEBUG=1: every answer's header fields to stderr */
static void dbg(int i, const char *a, size_t n)
{
    if (!getenv("WAVE_DEBUG")) return;
    fprintf(stderr, "answer %d: %zu bytes, len %ld total %ld pos %ld, bytes 29..44:", i, n,
            n >= 29 ? field(a, 2, 9) : -1, n >= 29 ? field(a, 11, 9) : -1, n >= 29 ? field(a, 20, 9) : -1);
    for (size_t k = 29; k < 45 && k < n; k++) fprintf(stderr, " %02x", (unsigned char)a[k]);
    fputc('\n', stderr);
}

static long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

/* one answer. When the record has not been read for a while, phoenix first
 * answers "#9000000000" (no data yet; in the emulator 3 times, about 1 s),
 * then the record: ask again for up to READY_MS */
#define EMPTY_ANSWER "#9000000000"
#define READY_MS     10000
static int ask(int fd, char **a, size_t *n, int i)
{
    long t0 = mono_ms();
    for (;;) {
        int rc = scpi_ask(fd, WAVE_CMD, strlen(WAVE_CMD), a, n, 10000);
        if (rc) return rc;
        dbg(i, *a, *n);
        if (*n >= HDR || *n < 11 || memcmp(*a, EMPTY_ANSWER, 11) || mono_ms() - t0 > READY_MS) return 0;
        free(*a);
        usleep(300000);
    }
}

/* the record -> out; *total = data bytes. 0 ok, else an error text in err */
static int fetch(FILE *out, size_t *total, char *err, size_t errn)
{
    *total = 0;
    int fd = scpi_open();
    if (fd < 0) { snprintf(err, errn, "%s", scpi_strerror(fd)); return -1; }
    char *a; size_t n;
    int rc = ask(fd, &a, &n, 0);
    if (rc) { close(fd); snprintf(err, errn, "%s", scpi_strerror(rc)); return -1; }
    if (n < HDR || a[0] != '#' || a[1] != '9') {
        int none = n >= 11 && !memcmp(a, EMPTY_ANSWER, 11);
        free(a); close(fd);
        if (none) snprintf(err, errn, "phoenix had no record ready within %d s", READY_MS / 1000);
        else snprintf(err, errn, "unexpected answer to %s (%zu bytes)", WAVE_CMD, n);
        return -1;
    }
    size_t want = (size_t)field(a, 11, 9);
    if (!want || want > WAVE_MAX) {
        free(a); close(fd);
        snprintf(err, errn, want ? "record too large" : "no waveform in memory");
        return -1;
    }
    size_t got = n - HDR;
    if (fwrite(a, 1, n, out) != n) { free(a); close(fd); snprintf(err, errn, "write failed"); return -1; }
    free(a);
    int empty = 0, i = 0;
    while (got < want) {
        rc = ask(fd, &a, &n, ++i);
        if (rc) { close(fd); snprintf(err, errn, "%s after %zu of %zu bytes", scpi_strerror(rc), got, want); return -1; }
        if (n < HDR || a[0] != '#' || a[1] != '9') {
            free(a); close(fd);
            snprintf(err, errn, "unexpected answer after %zu of %zu bytes", got, want);
            return -1;
        }
        /* every answer has the full 128-byte header in this firmware (the
         * manual says 29 for later ones): the position field shows which */
        long pos = field(a, 20, 9);
        if (pos < 0 || (size_t)pos != got) {
            free(a); close(fd);
            snprintf(err, errn, "answer at position %ld, expected %zu (header layout?)", pos, got);
            return -1;
        }
        size_t k = n - HDR;
        if (!k && ++empty > 3) {
            free(a); close(fd);
            snprintf(err, errn, "phoenix sent no more data after %zu of %zu bytes", got, want);
            return -1;
        }
        if (k > want - got) k = want - got;
        if (k && fwrite(a + HDR, 1, k, out) != k) { free(a); close(fd); snprintf(err, errn, "write failed"); return -1; }
        got += k;
        free(a);
    }
    close(fd);
    *total = got;
    return 0;
}

/* the record (the first 128-byte header, then the samples) into memory, for
 * bode.c; 0 ok, else an error text in err */
int wave_fetch_mem(char **buf, size_t *len, char *err, size_t errn)
{
    *buf = NULL; *len = 0;
    FILE *f = open_memstream(buf, len);
    if (!f) { snprintf(err, errn, "out of memory"); return -1; }
    size_t total;
    int rc = fetch(f, &total, err, errn);
    if (fclose(f) && !rc) { snprintf(err, errn, "out of memory"); rc = -1; }
    if (rc) { free(*buf); *buf = NULL; *len = 0; }
    return rc;
}

/* next free /mnt/udisk/dsomod_wave_NNN.bin */
static int usb_name(char *path, size_t n)
{
    for (int i = 1; i < 1000; i++) {
        snprintf(path, n, USB_ROOT "/dsomod_wave_%03d.bin", i);
        if (!file_exists(path)) return 0;
    }
    return -1;
}

int usb_mounted(void)
{
    char m[4096];
    if (read_file("/proc/mounts", m, sizeof m) < 0) return 0;
    return strstr(m, " " USB_ROOT " ") != NULL;
}

static int to_usb(int quiet)
{
    char path[64], err[160];
    if (!usb_mounted()) { toast_post("Quick save: no USB stick"); return 1; }
    if (usb_name(path, sizeof path)) { toast_post("Quick save: no free file name on the stick"); return 1; }
    char tmp[80];
    snprintf(tmp, sizeof tmp, "%s.part", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { toast_post("Quick save: cannot write to the stick"); return 1; }
    long t0 = mono_ms();
    size_t total;
    int rc = fetch(f, &total, err, sizeof err);
    if (fclose(f)) rc = -1, snprintf(err, sizeof err, "write failed");
    char msg[160];
    if (rc || rename(tmp, path)) {
        unlink(tmp);
        snprintf(msg, sizeof msg, "Quick save failed: %.120s", err);
    } else {
        sync();
        long ms = mono_ms() - t0;
        snprintf(msg, sizeof msg, "Saved %s (%zu KB, %ld.%ld s)", path + strlen(USB_ROOT) + 1,
                 total / 1024, ms / 1000, ms % 1000 / 100);
    }
    toast_post(msg);
    if (!quiet) puts(msg);
    return rc ? 1 : 0;
}

/* "dsomod native quick-save": the menu command must return at once (phoenix
 * waits for it, and the fetch needs phoenix's event lock), so the save runs
 * in a detached process and reports through a toast */
int wave_quick_save_bg(void)
{
    if (!usb_mounted()) { puts("Quick save: no USB stick"); return 1; }
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    pid_t p = fork();
    if (p < 0) { puts("Quick save: cannot start"); return 1; }
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "wave", "--usb", "--quiet", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    puts("Quick save: saving the record to USB ...");
    return 0;
}

int cmd_wave(int argc, char **argv)
{
    int usb = 0, quiet = 0;
    const char *out = "-";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--usb")) usb = 1;
        else if (!strcmp(argv[i], "--quiet")) quiet = 1;
        else out = argv[i];
    }
    if (usb) return to_usb(quiet);
    FILE *f = strcmp(out, "-") ? fopen(out, "wb") : stdout;
    if (!f) { perror(out); return 1; }
    char err[160];
    size_t total;
    long t0 = mono_ms();
    int rc = fetch(f, &total, err, sizeof err);
    if (f != stdout && fclose(f)) rc = -1, snprintf(err, sizeof err, "write failed");
    else if (f == stdout) fflush(stdout);
    if (rc) { fprintf(stderr, "wave: %s\n", err); return 1; }
    long ms = mono_ms() - t0;
    if (!quiet)
        fprintf(stderr, "wave: %zu bytes of samples in %ld ms (%ld KB/s)\n", total, ms,
                ms ? (long)(total / 1024 * 1000 / ms) : 0);
    return 0;
}
