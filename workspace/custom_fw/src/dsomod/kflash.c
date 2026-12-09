/* kflash.c - safe read/write of the scope's kernel partition (SPI-NAND, mtd "kernel")
 *
 *   dsomod kernel info   [--dev D]                  partition + current image
 *   dsomod kernel check  FILE                        validate a uImage file
 *   dsomod kernel backup FILE [--dev D]              current kernel -> FILE
 *   dsomod kernel flash  FILE [--backup F]... [--backup-once F] [--dev D] [--any-name]
 *
 * Facts this relies on (from the DSO2C10 flash dump):
 *   - DTB: partition "kernel" at 0xF00000, 6 MiB, not read-only
 *   - U-Boot: "spi_nand read 80500000 f00000 300000; ... bootm 80500000"
 *     -> only the first 3 MiB are loaded, raw (no bad block skipping)
 *   - stock image: legacy uImage, ARM/Linux/kernel, uncompressed (zImage
 *     inside), load = entry = 0x80008000, name "Linux-5.2.0-licheepi-nano"
 *
 * flash exit codes: 0 ok (or already installed), 1 refused - nothing written,
 *                   2 write failed, previous kernel restored and verified,
 *                   3 write failed and previous kernel NOT restored (use FEL)
 */
#include "dsomod.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <mtd/mtd-user.h>

#define UBOOT_KERNEL_MAX 0x300000u          /* bytes U-Boot reads from the partition */
#define KPART_SIZE       0x600000u
#define KLOAD            0x80008000u
#define KNAME            "Linux-5.2.0-licheepi-nano"
#define UIMAGE_MAGIC     0x27051956u

/* ------------------------------------------------------------------ log */
static void say(const char *fmt, ...)
{
    char b[256];
    va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    printf("%s\n", b); fflush(stdout);          /* errors ignored: SIGPIPE is ignored */
    klog("kernel: %s", b);
}

/* ------------------------------------------------------------------ crc32 (zlib) */
uint32_t zcrc32(uint32_t crc, const uint8_t *p, size_t n)
{
    static uint32_t t[256];
    if (!t[1]) for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c;
    }
    crc = ~crc;
    while (n--) crc = t[(crc ^ *p++) & 0xff] ^ (crc >> 8);
    return ~crc;
}

/* ------------------------------------------------------------------ uImage */
typedef struct {
    uint32_t magic, hcrc, time, size, load, ep, dcrc;
    uint8_t os, arch, type, comp;
    char name[33];
    uint32_t total;                          /* header + data */
} uimg_t;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int uimg_header(const uint8_t *b, uimg_t *h, char *err, size_t el)
{
    h->magic = be32(b); h->hcrc = be32(b + 4); h->time = be32(b + 8); h->size = be32(b + 12);
    h->load = be32(b + 16); h->ep = be32(b + 20); h->dcrc = be32(b + 24);
    h->os = b[28]; h->arch = b[29]; h->type = b[30]; h->comp = b[31];
    memcpy(h->name, b + 32, 32); h->name[32] = 0;
    h->total = h->size + 64;
    if (h->magic != UIMAGE_MAGIC) { snprintf(err, el, "no uImage header (magic %08x)", h->magic); return -1; }
    uint8_t c[64]; memcpy(c, b, 64); memset(c + 4, 0, 4);
    if (zcrc32(0, c, 64) != h->hcrc) { snprintf(err, el, "uImage header CRC mismatch"); return -1; }
    if (h->size == 0 || h->total > KPART_SIZE) { snprintf(err, el, "bad image size %u", h->size); return -1; }
    return 0;
}

/* full check of an image in memory; strict = must be bootable on this scope */
static int uimg_check(const uint8_t *b, size_t len, uimg_t *h, int strict, int any_name, char *err, size_t el)
{
    if (len < 64) { snprintf(err, el, "file too small"); return -1; }
    if (uimg_header(b, h, err, el)) return -1;
    if (h->total > len) { snprintf(err, el, "truncated: header says %u bytes, have %zu", h->total, len); return -1; }
    if (zcrc32(0, b + 64, h->size) != h->dcrc) { snprintf(err, el, "image data CRC mismatch"); return -1; }
    if (!strict) return 0;
    if (h->os != 5 || h->arch != 2 || h->type != 2 || h->comp != 0) {
        snprintf(err, el, "not an uncompressed ARM Linux kernel uImage (os %d arch %d type %d comp %d)", h->os, h->arch, h->type, h->comp);
        return -1;
    }
    if (h->load != KLOAD || h->ep != KLOAD) { snprintf(err, el, "load/entry %08x/%08x, expected %08x", h->load, h->ep, KLOAD); return -1; }
    if (h->total > UBOOT_KERNEL_MAX) {
        snprintf(err, el, "image is %u bytes but U-Boot loads only %u - it would not boot", h->total, UBOOT_KERNEL_MAX);
        return -1;
    }
    if (!any_name && strncmp(h->name, KNAME, strlen(KNAME))) {
        snprintf(err, el, "image name '%s' is not '%s' (stock modules would not load)", h->name, KNAME);
        return -1;
    }
    return 0;
}

/* dsomod kernels are named "Linux-5.2.0-licheepi-nano+<flavor>" */
static int uimg_is_dsomod(const uimg_t *h) { return strchr(h->name, '+') != NULL; }

static void uimg_describe(const char *what, const uimg_t *h)
{
    time_t t = h->time; struct tm tm; gmtime_r(&t, &tm);
    char ts[32]; strftime(ts, sizeof ts, "%Y-%m-%d %H:%M", &tm);
    say("%s: '%s' %u bytes, built %s UTC, crc %08x", what, h->name, h->total, ts, h->dcrc);
}

/* ------------------------------------------------------------------ files */
static uint8_t *load_file(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || st.st_size <= 0 || st.st_size > (off_t)KPART_SIZE) { close(fd); errno = EFBIG; return NULL; }
    uint8_t *b = malloc(st.st_size);
    size_t got = 0;
    while (b && got < (size_t)st.st_size) {
        ssize_t r = read(fd, b + got, st.st_size - got);
        if (r <= 0) { free(b); b = NULL; break; }
        got += r;
    }
    close(fd);
    *len = got;
    return b;
}

static int save_file(const char *path, const uint8_t *b, size_t len)
{
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, b + done, len - done);
        if (w <= 0) { close(fd); unlink(tmp); return -1; }
        done += w;
    }
    if (fsync(fd) || close(fd) || rename(tmp, path)) { unlink(tmp); return -1; }
    sync();
    size_t rl; uint8_t *r = load_file(path, &rl);          /* read back */
    int ok = r && rl == len && !memcmp(r, b, len);
    free(r);
    return ok ? 0 : -1;
}

/* ------------------------------------------------------------------ mtd */
typedef struct { int fd; char dev[64]; struct mtd_info_user mi; } mtd_t;

static int find_kernel_mtd(char *dev, size_t dl)
{
    FILE *f = fopen("/proc/mtd", "r");
    if (!f) return -1;
    char l[160]; int found = -1;
    while (fgets(l, sizeof l, f)) {
        int n; unsigned sz, es; char name[64];
        if (sscanf(l, "mtd%d: %x %x \"%63[^\"]\"", &n, &sz, &es, name) == 4 && !strcmp(name, "kernel")) {
            snprintf(dev, dl, "/dev/mtd%d", n); found = 0; break;
        }
    }
    fclose(f);
    return found;
}

static int mtd_open(mtd_t *m, const char *dev, int writable, char *err, size_t el)
{
    if (dev) snprintf(m->dev, sizeof m->dev, "%s", dev);
    else if (find_kernel_mtd(m->dev, sizeof m->dev)) { snprintf(err, el, "no mtd partition named \"kernel\" in /proc/mtd"); return -1; }
    m->fd = open(m->dev, writable ? O_RDWR | O_SYNC : O_RDONLY);
    if (m->fd < 0) { snprintf(err, el, "%s: %s", m->dev, strerror(errno)); return -1; }
    if (ioctl(m->fd, MEMGETINFO, &m->mi)) { snprintf(err, el, "%s: MEMGETINFO: %s", m->dev, strerror(errno)); close(m->fd); return -1; }
    if (m->mi.size != KPART_SIZE) { snprintf(err, el, "%s is %u bytes, expected the 6 MiB kernel partition", m->dev, m->mi.size); close(m->fd); return -1; }
    if (m->mi.type != MTD_NANDFLASH && m->mi.type != MTD_MLCNANDFLASH) { snprintf(err, el, "%s: not NAND (type %d)", m->dev, m->mi.type); close(m->fd); return -1; }
    if (!m->mi.erasesize || !m->mi.writesize || KPART_SIZE % m->mi.erasesize) { snprintf(err, el, "odd geometry"); close(m->fd); return -1; }
    if (writable && !(m->mi.flags & MTD_WRITEABLE)) { snprintf(err, el, "%s is read-only", m->dev); close(m->fd); return -1; }
    return 0;
}

static int mtd_bad_blocks(mtd_t *m, uint32_t len, char *list, size_t ll)
{
    int bad = 0; list[0] = 0;
    for (uint32_t off = 0; off < len; off += m->mi.erasesize) {
        loff_t o = off;
        int r = ioctl(m->fd, MEMGETBADBLOCK, &o);
        if (r < 0 && errno == EOPNOTSUPP) return 0;
        if (r > 0) { bad++; size_t u = strlen(list); snprintf(list + u, ll - u, " 0x%x", off); }
    }
    return bad;
}

static int mtd_read(mtd_t *m, uint32_t off, uint8_t *b, uint32_t len)
{
    uint32_t done = 0;
    while (done < len) {
        ssize_t r = pread(m->fd, b + done, len - done, off + done);
        if (r <= 0) return -1;
        done += r;
    }
    return 0;
}

static int mtd_erase(mtd_t *m, uint32_t len)
{
    for (uint32_t off = 0; off < len; off += m->mi.erasesize) {
        struct erase_info_user e = { off, m->mi.erasesize };
        if (ioctl(m->fd, MEMERASE, &e)) { say("  erase 0x%x failed: %s", off, strerror(errno)); return -1; }
    }
    return 0;
}

static int mtd_write(mtd_t *m, const uint8_t *b, uint32_t len)
{
    for (uint32_t off = 0; off < len; off += m->mi.writesize) {
        ssize_t w = pwrite(m->fd, b + off, m->mi.writesize, off);
        if (w != (ssize_t)m->mi.writesize) { say("  write 0x%x failed: %s", off, w < 0 ? strerror(errno) : "short"); return -1; }
    }
    return 0;
}

static uint32_t round_up(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

/* read the uImage currently in the partition (validated); caller frees */
static uint8_t *mtd_read_image(mtd_t *m, uimg_t *h, char *err, size_t el)
{
    uint8_t hb[64];
    if (mtd_read(m, 0, hb, 64)) { snprintf(err, el, "read failed: %s", strerror(errno)); return NULL; }
    if (uimg_header(hb, h, err, el)) return NULL;
    uint8_t *b = malloc(h->total);
    if (!b) { snprintf(err, el, "out of memory"); return NULL; }
    if (mtd_read(m, 0, b, h->total)) { snprintf(err, el, "read failed: %s", strerror(errno)); free(b); return NULL; }
    if (uimg_check(b, h->total, h, 0, 1, err, el)) { free(b); return NULL; }
    return b;
}

/* erase the U-Boot region, write img (padded), read back and compare */
static int program(mtd_t *m, const uint8_t *img, uint32_t len)
{
    uint32_t plen = round_up(len, m->mi.writesize);
    uint32_t elen = round_up(UBOOT_KERNEL_MAX > plen ? UBOOT_KERNEL_MAX : plen, m->mi.erasesize);
    uint8_t *pad = malloc(plen), *rb = malloc(plen);
    int rc = -1;
    if (!pad || !rb) { say("  out of memory"); goto out; }
    memset(pad, 0xff, plen); memcpy(pad, img, len);
    say("  erasing %u blocks...", elen / m->mi.erasesize);
    if (mtd_erase(m, elen)) goto out;
    say("  writing %u bytes...", plen);
    if (mtd_write(m, pad, plen)) goto out;
    say("  verifying...");
    if (mtd_read(m, 0, rb, plen)) { say("  read back failed: %s", strerror(errno)); goto out; }
    if (memcmp(rb, pad, plen)) {
        uint32_t i = 0; while (i < plen && rb[i] == pad[i]) i++;
        say("  VERIFY MISMATCH at offset 0x%x", i);
        goto out;
    }
    rc = 0;
out:
    free(pad); free(rb);
    return rc;
}

/* ------------------------------------------------------------------ commands */
static void protect(void)
{
    /* never die half way: the installer kills things, showlog may exit */
    signal(SIGPIPE, SIG_IGN); signal(SIGHUP, SIG_IGN);
    signal(SIGINT, SIG_IGN);  signal(SIGTERM, SIG_IGN); signal(SIGQUIT, SIG_IGN);
}

/* ------------------------------------------------------------------ fallback copy
 * U-Boot loads only the first 3 MiB of the 6 MiB partition and nothing reads
 * the upper half. Before a new kernel is written, a kernel that booted is kept
 * there. If the new one does not boot, the kept one can be started from the
 * U-Boot prompt on the internal UART (docs/RECOVERY.md, "Booting the kept
 * kernel"), with the boot command's first read moved by 3 MiB:
 *   spi_nand probe 0 40000000; spi_nand read 80500000 1200000 300000;
 *   spi_nand read 80c00000 d00000 5000; bootm 80500000 - 80c00000
 * A kept kernel that is not a dsomod build (the scope's own) is never replaced;
 * otherwise the kernel being replaced is kept. Best effort: if the copy cannot
 * be written, the flash goes on. The lower half, which U-Boot reads, is not
 * touched while the copy is written. */
#define KCOPY_OFF   UBOOT_KERNEL_MAX         /* in the partition */
#define KPART_FLASH 0xF00000u                /* partition offset in the flash (boot command) */

/* the kept kernel, checked as bootable; NULL with err "none" when erased */
static uint8_t *copy_read(mtd_t *m, uimg_t *h, char *err, size_t el)
{
    uint8_t hb[64];
    if (mtd_read(m, KCOPY_OFF, hb, 64)) { snprintf(err, el, "read failed: %s", strerror(errno)); return NULL; }
    int blank = 1;
    for (int i = 0; i < 64; i++) if (hb[i] != 0xff) blank = 0;
    if (blank) { snprintf(err, el, "none"); return NULL; }
    if (uimg_header(hb, h, err, el)) return NULL;
    if (h->total > KPART_SIZE - KCOPY_OFF) { snprintf(err, el, "bad image size %u", h->size); return NULL; }
    uint8_t *b = malloc(h->total);
    if (!b) { snprintf(err, el, "out of memory"); return NULL; }
    if (mtd_read(m, KCOPY_OFF, b, h->total)) { snprintf(err, el, "read failed: %s", strerror(errno)); free(b); return NULL; }
    if (uimg_check(b, h->total, h, 1, 1, err, el)) { free(b); return NULL; }
    return b;
}

static int copy_erase(mtd_t *m, uint32_t len)
{
    for (uint32_t off = KCOPY_OFF; off < KCOPY_OFF + len; off += m->mi.erasesize) {
        struct erase_info_user e = { off, m->mi.erasesize };
        if (ioctl(m->fd, MEMERASE, &e)) { say("  erase 0x%x failed: %s", off, strerror(errno)); return -1; }
    }
    return 0;
}

static void keep_copy(mtd_t *m, const uint8_t *cur, const uimg_t *ch)
{
    char err[200]; uimg_t kh;
    uint8_t *k = copy_read(m, &kh, err, sizeof err);
    if (k && kh.total == ch->total && !memcmp(k, cur, ch->total)) {
        say("fallback copy at 0x%x already holds the current kernel", KCOPY_OFF);
        free(k); return;
    }
    if (k && !uimg_is_dsomod(&kh)) {
        uimg_describe("fallback copy kept (the scope's own kernel)", &kh);
        free(k); return;
    }
    free(k);
    if (uimg_check(cur, ch->total, &kh, 1, 1, err, sizeof err)) {
        say("no fallback copy: the current kernel could not be booted from it (%s)", err);
        return;
    }
    if (KCOPY_OFF % m->mi.erasesize) { say("no fallback copy: odd erase block size"); return; }
    for (uint32_t off = KCOPY_OFF; off < m->mi.size; off += m->mi.erasesize) {
        loff_t o = off;                                  /* U-Boot reads all of it, raw */
        int r = ioctl(m->fd, MEMGETBADBLOCK, &o);
        if (r < 0 && errno == EOPNOTSUPP) break;
        if (r > 0) { say("no fallback copy: bad block at 0x%x", off); return; }
    }
    uint32_t plen = round_up(ch->total, m->mi.writesize), elen = round_up(plen, m->mi.erasesize);
    uint8_t *pad = malloc(plen), *rb = malloc(plen);
    const char *why = NULL;
    if (!pad || !rb) { why = "out of memory"; goto out; }
    memset(pad, 0xff, plen); memcpy(pad, cur, ch->total);
    say("keeping the current kernel as a fallback copy at 0x%x", KCOPY_OFF);
    if (copy_erase(m, elen)) { why = "erase failed"; goto out; }
    for (uint32_t off = 0; off < plen; off += m->mi.writesize) {
        ssize_t w = pwrite(m->fd, pad + off, m->mi.writesize, KCOPY_OFF + off);
        if (w != (ssize_t)m->mi.writesize) { say("  write 0x%x failed: %s", KCOPY_OFF + off, w < 0 ? strerror(errno) : "short"); why = "write failed"; goto out; }
    }
    if (mtd_read(m, KCOPY_OFF, rb, plen)) why = "read back failed";
    else if (memcmp(rb, pad, plen)) why = "verify mismatch";
out:
    if (why) {
        say("fallback copy FAILED (%s) - going on without it", why);
        if (pad && rb) copy_erase(m, m->mi.erasesize);   /* no half copy with a valid header */
    } else
        say("fallback copy written and verified (%u bytes, flash 0x%x)", ch->total, KPART_FLASH + KCOPY_OFF);
    free(pad); free(rb);
}

static int k_info(const char *dev)
{
    mtd_t m; char err[200], bl[200];
    if (mtd_open(&m, dev, 0, err, sizeof err)) { say("ERROR: %s", err); return 1; }
    say("partition %s: %u KiB, erase block %u KiB, page %u, %s", m.dev, m.mi.size >> 10, m.mi.erasesize >> 10,
        m.mi.writesize, (m.mi.flags & MTD_WRITEABLE) ? "writable" : "read-only");
    int bad = mtd_bad_blocks(&m, m.mi.size, bl, sizeof bl);
    say("bad blocks: %d%s", bad, bl);
    uimg_t h; uint8_t *b = mtd_read_image(&m, &h, err, sizeof err);
    if (!b) say("current image: INVALID (%s)", err);
    else {
        uimg_describe("current image", &h);
        say("U-Boot reads %u bytes: %s", UBOOT_KERNEL_MAX, h.total <= UBOOT_KERNEL_MAX ? "fits" : "DOES NOT FIT");
    }
    uimg_t kh; uint8_t *k = copy_read(&m, &kh, err, sizeof err);
    if (!k) say("fallback copy at 0x%x: %s", KCOPY_OFF, strcmp(err, "none") ? err : "none (erased)");
    else {
        uimg_describe("fallback copy", &kh);
        say("  boot it from the U-Boot prompt: spi_nand probe 0 40000000; spi_nand read 80500000 %x 300000;"
            " spi_nand read 80c00000 d00000 5000; bootm 80500000 - 80c00000", KPART_FLASH + KCOPY_OFF);
    }
    free(k);
    free(b); close(m.fd);
    return b ? 0 : 1;
}

static int k_check(const char *file, int any_name)
{
    size_t len; uint8_t *b = load_file(file, &len); char err[200]; uimg_t h;
    if (!b) { say("ERROR: %s: %s", file, strerror(errno)); return 1; }
    int r = uimg_check(b, len, &h, 1, any_name, err, sizeof err);
    if (r) say("REJECTED %s: %s", file, err); else { uimg_describe(file, &h); say("OK: bootable on this scope (%u bytes spare)", UBOOT_KERNEL_MAX - h.total); }
    free(b);
    return r ? 1 : 0;
}

static int do_backup(mtd_t *m, const char *file, int once)
{
    char err[200]; uimg_t h;
    if (once) {
        size_t l; uint8_t *e = load_file(file, &l);
        int valid = e && !uimg_check(e, l, &h, 0, 1, err, sizeof err);
        free(e);
        if (valid) { say("backup %s already exists - kept (holds the original kernel)", file); return 0; }
    }
    uint8_t *b = mtd_read_image(m, &h, err, sizeof err);
    if (!b) { say("ERROR: current kernel unreadable: %s", err); return -1; }
    if (once && uimg_is_dsomod(&h)) {
        say("current kernel is a dsomod build - not stored as the original in %s", file);
        free(b); return 0;
    }
    char dir[256]; snprintf(dir, sizeof dir, "%s", file);            /* mkdir -p dirname */
    char *s = strrchr(dir, '/');
    if (s && s != dir) {
        *s = 0;
        for (char *p = dir + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
        mkdir(dir, 0755);
    }
    int r = save_file(file, b, h.total);
    if (r) say("ERROR: writing backup %s failed", file);
    else say("backup -> %s (%u bytes, verified)", file, h.total);
    free(b);
    return r;
}

static int k_backup(const char *file, const char *dev)
{
    mtd_t m; char err[200];
    if (mtd_open(&m, dev, 0, err, sizeof err)) { say("ERROR: %s", err); return 1; }
    int r = do_backup(&m, file, 0);
    close(m.fd);
    return r ? 1 : 0;
}

static int k_flash(const char *file, const char **bk, int nbk, const char *bk_once, const char *dev, int any_name)
{
    protect();
    char err[200], bl[200];
    size_t len; uint8_t *img = load_file(file, &len); uimg_t nh, ch;
    if (!img) { say("REFUSED: cannot read %s: %s", file, strerror(errno)); return 1; }
    if (uimg_check(img, len, &nh, 1, any_name, err, sizeof err)) { say("REFUSED: %s: %s", file, err); free(img); return 1; }
    uimg_describe("new image", &nh);

    mtd_t m;
    if (mtd_open(&m, dev, 1, err, sizeof err)) { say("REFUSED: %s", err); free(img); return 1; }
    say("partition %s: %u KiB, erase block %u KiB, page %u", m.dev, m.mi.size >> 10, m.mi.erasesize >> 10, m.mi.writesize);
    uint32_t region = round_up(UBOOT_KERNEL_MAX, m.mi.erasesize);
    int bad = mtd_bad_blocks(&m, region, bl, sizeof bl);
    if (bad) { say("REFUSED: %d bad block(s) in the area U-Boot reads:%s", bad, bl); goto refuse; }

    uint8_t *cur = mtd_read_image(&m, &ch, err, sizeof err);
    int damaged = !cur;
    if (damaged) {
        /* booted from the fallback copy on the UART (docs/RECOVERY.md): the copy
         * shows this is the kernel partition, and it is what a failed write
         * puts back */
        char e2[200];
        cur = copy_read(&m, &ch, e2, sizeof e2);
        if (!cur) { say("REFUSED: current kernel is not a valid uImage (%s) - wrong partition?", err); goto refuse; }
        say("current image: DAMAGED (%s)", err);
        uimg_describe("fallback copy", &ch);
        say("the fallback copy is valid, so this is the kernel partition: going on; if the write fails, the copy is written back");
    } else {
        uimg_describe("current image", &ch);
        if (ch.total == nh.total && !memcmp(cur, img, nh.total)) {
            say("this kernel is already installed - nothing to do");
            free(cur); free(img); close(m.fd); return 0;
        }
    }
    if (damaged && (nbk || bk_once)) say("no backup: the current kernel is damaged");
    for (int i = 0; !damaged && i < nbk; i++)
        if (do_backup(&m, bk[i], 0)) { say("REFUSED: backup failed"); free(cur); goto refuse; }
    if (!damaged && bk_once && do_backup(&m, bk_once, 1)) { say("REFUSED: backup failed"); free(cur); goto refuse; }
    if (!damaged) keep_copy(&m, cur, &ch);

    say("writing new kernel - do NOT power off");
    int rc = 0;
    if (program(&m, img, nh.total)) {
        say("first attempt failed, retrying once");
        if (program(&m, img, nh.total)) {
            say("WRITE FAILED - restoring the previous kernel");
            if (!program(&m, cur, ch.total)) { say("previous kernel restored and verified"); rc = 2; }
            else { say("RESTORE FAILED: the scope will not boot - recover with FEL (see docs/NETWORK.md)"); rc = 3; }
        }
    }
    if (!rc) {
        uint8_t *chk = mtd_read_image(&m, &ch, err, sizeof err);   /* final independent check */
        if (!chk || ch.dcrc != nh.dcrc) { say("FINAL CHECK FAILED (%s)", chk ? "crc differs" : err); rc = 3; }
        else say("DONE: new kernel written and verified (crc %08x)", ch.dcrc);
        free(chk);
    }
    free(cur); free(img); close(m.fd); sync();
    return rc;
refuse:
    free(img); close(m.fd);
    return 1;
}

int cmd_kernel(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "info", *file = NULL, *dev = NULL, *once = NULL;
    const char *bk[4]; int nbk = 0, any_name = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--dev") && i + 1 < argc) dev = argv[++i];
        else if (!strcmp(argv[i], "--backup") && i + 1 < argc && nbk < 4) bk[nbk++] = argv[++i];
        else if (!strcmp(argv[i], "--backup-once") && i + 1 < argc) once = argv[++i];
        else if (!strcmp(argv[i], "--any-name")) any_name = 1;
        else if (!file) file = argv[i];
        else { fprintf(stderr, "unexpected argument %s\n", argv[i]); return 1; }
    }
    if (!strcmp(sub, "info"))   return k_info(dev);
    if (!strcmp(sub, "check")  && file) return k_check(file, any_name);
    if (!strcmp(sub, "backup") && file) return k_backup(file, dev);
    if (!strcmp(sub, "flash")  && file) return k_flash(file, bk, nbk, once, dev, any_name);
    fprintf(stderr, "usage: dsomod kernel info|check FILE|backup FILE|flash FILE [--backup F]... [--backup-once F] [--dev /dev/mtdN]\n");
    return 1;
}
