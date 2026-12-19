/* gencal.c - the signal generator's calibration (DSO2D10 / DSO2D15)
 *
 * phoenix keeps two coefficients, A and B, for the generator's output, in
 * two places that must agree:
 *   /cache/dds_calbration.dat (Hantek's spelling), 40 bytes: byte 0 = 16,
 *       byte 2 = 16, A at 8 and B at 32 (little-endian doubles), rest 0
 *   EEPROM 0xDC..0xDF = 01 00 00 00 ("calibration present"),
 *          0xE0..0xEF = A and B as text, 8 characters each: "%.6f" for A,
 *          B with as many decimals as fit ("0.8328221.955788")
 * The layout and the formula come from DavidAlfa's calibrate_gen tool
 * ("cal"), read from its code, and were checked against a DSO2D15's own
 * file and EEPROM. Its procedure (docs/GENCAL.md):
 *   1. reset to A = 1, B = 0, reboot;
 *   2. generator: 1 kHz sine, REF mV peak-to-peak, into a calibrated channel
 *      (DC, x1); read the positive peak HI and the negative peak LO in mV;
 *   3. A = REF / (HI - LO),  B = -(HI + LO) / A / 10; write; reboot.
 * cal accepts 0 < A <= 10 and |B| < 500. dsomod is stricter (A 0.5..2,
 * |B| <= 100): values outside come from a wrong probe factor, AC coupling,
 * volts instead of mV and the like.
 *
 *   dsomod gencal [show]               both places, and whether they agree
 *   dsomod gencal short                one line (Utility -> Gen Cal)
 *   dsomod gencal compute REF HI LO    A and B from a measurement; writes nothing
 *   dsomod gencal set A B [--check]    write both places and read them back
 *   dsomod gencal reset [--check]      = set 1 0
 * set/reset exit codes: 0 done, 1 refused (nothing written), 2 write failed
 */
#include "dsomod.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GC_FILE   "/cache/dds_calbration.dat"
#define GC_FLAG   0xDC
#define GC_TEXT   0xE0
#define EE_BUS    "/dev/i2c-0"
#define EE_ADDR   0x50

typedef struct { int ok; double a, b; } gc_t;

static void put_le64(unsigned char *p, double v)
{
    unsigned long long u; memcpy(&u, &v, 8);
    for (int i = 0; i < 8; i++) p[i] = (unsigned char)(u >> (8 * i));
}
static double get_le64(const unsigned char *p)
{
    unsigned long long u = 0; double v;
    for (int i = 0; i < 8; i++) u |= (unsigned long long)p[i] << (8 * i);
    memcpy(&v, &u, 8);
    return v;
}

static gc_t read_file_gc(void)
{
    gc_t g = {0};
    unsigned char b[41];
    int fd = open(GC_FILE, O_RDONLY);
    if (fd < 0) return g;
    ssize_t n = read(fd, b, sizeof b);
    close(fd);
    if (n != 40) return g;
    g.a = get_le64(b + 8); g.b = get_le64(b + 32); g.ok = 1;
    return g;
}

/* what phoenix works with (meter.c). 0 ok */
int gencal_read(double *a, double *b)
{
    gc_t g = read_file_gc();
    *a = g.a; *b = g.b;
    return !g.ok;
}

/* 8 + 8 characters of text -> A, B */
static gc_t parse_text(const unsigned char *t)
{
    gc_t g = {0};
    char a[9], b[9], *e;
    memcpy(a, t, 8); a[8] = 0; memcpy(b, t + 8, 8); b[8] = 0;
    g.a = strtod(a, &e); if (e == a || *e) return g;
    g.b = strtod(b, &e); if (e == b || *e) return g;
    g.ok = 1;
    return g;
}

/* A and B as cal writes them; -1 if one does not fit in 8 characters */
static int format_text(double a, double b, char out[17])
{
    char sa[32], sb[32];
    snprintf(sa, sizeof sa, "%.6f", a);
    if (strlen(sa) != 8) return -1;
    int p;
    for (p = 6; p >= 0; p--) {
        snprintf(sb, sizeof sb, "%.*f", p, b);
        if (strlen(sb) == 8) break;
    }
    if (p < 0) return -1;
    memcpy(out, sa, 8); memcpy(out + 8, sb, 8); out[16] = 0;
    return 0;
}

static int has_generator(char *model, size_t n)
{
    if (sysinf_get("Model", model, n)) snprintf(model, n, "unknown model");
    return strstr(model, "2D") != NULL;           /* (writes the EEPROM: a D model for sure) */
}

static int show(int brief)
{
    char model[32];
    int gen = has_generator(model, sizeof model);
    gc_t f = read_file_gc(), e = {0};
    unsigned char ee[256];
    int ee_ok = eeprom_read(EE_BUS, EE_ADDR, ee, 256) == 256;
    int flag = ee_ok && ee[GC_FLAG] == 1 && !ee[GC_FLAG + 1] && !ee[GC_FLAG + 2] && !ee[GC_FLAG + 3];
    if (ee_ok) e = parse_text(ee + GC_TEXT);
    int agree = f.ok && e.ok && fabs(f.a - e.a) < 5e-6 && fabs(f.b - e.b) < 5e-6;
    if (brief) {
        if (!gen) { printf("%s: no signal generator\n", model); return 0; }
        if (f.ok) printf("Gen cal A %.6f B %.6f, %s\n", f.a, f.b,
                         agree ? "file = EEPROM" : e.ok ? "EEPROM DIFFERS" : "not in EEPROM");
        else printf("Gen cal: no %s\n", GC_FILE);
        return 0;
    }
    printf("model: %s%s\n", model, gen ? "" : " (no signal generator)");
    if (f.ok) printf("file:   A %.6f  B %.6f  (%s)\n", f.a, f.b, GC_FILE);
    else printf("file:   missing or not 40 bytes (%s)\n", GC_FILE);
    if (!ee_ok) printf("EEPROM: cannot be read\n");
    else if (e.ok) printf("EEPROM: A %.6f  B %.6f  (flag %s)\n", e.a, e.b, flag ? "set" : "NOT set");
    else printf("EEPROM: no calibration text at 0x%02X (flag %s)\n", GC_TEXT, flag ? "set" : "not set");
    if (f.ok && e.ok) printf("%s\n", agree ? "file and EEPROM agree" : "file and EEPROM DIFFER");
    if (f.ok && f.a == 1.0 && f.b == 0.0) printf("reset values (A 1, B 0): measure now (docs/GENCAL.md)\n");
    return 0;
}

static int check_range(double a, double b)
{
    if (!(a >= 0.5 && a <= 2.0)) { printf("refused: A %.6f is outside 0.5..2 - check the measurement\n", a); return -1; }
    if (!(fabs(b) <= 100.0))     { printf("refused: B %.6f is outside -100..100 - check the measurement\n", b); return -1; }
    return 0;
}

static int compute(double ref, double hi, double lo, double *a, double *b)
{
    if (!(ref > 0) || !(hi > 0) || !(lo < 0)) {
        printf("refused: need REF > 0, HI > 0 and LO < 0 (mV; a sine around 0 V)\n");
        return -1;
    }
    *a = ref / (hi - lo);
    *b = -(hi + lo) / *a / 10.0;
    printf("in:  REF %.1f mV, HI %.1f mV, LO %.1f mV (measured %.1f mV peak-to-peak, %+.1f mV offset)\n",
           ref, hi, lo, hi - lo, (hi + lo) / 2);
    printf("out: A %.6f  B %.6f\n", *a, *b);
    return check_range(*a, *b);
}

/* both places; the file is renamed into place only after the EEPROM is verified */
static int set_gc(double a, double b, int check)
{
    char model[32], text[17];
    if (!has_generator(model, sizeof model)) { printf("refused: %s has no signal generator\n", model); return 1; }
    if (a != 1.0 || b != 0.0) { if (check_range(a, b)) return 1; }
    if (format_text(a, b, text)) { printf("refused: A or B does not fit in 8 characters\n"); return 1; }

    unsigned char ee[256];
    if (eeprom_read(EE_BUS, EE_ADDR, ee, 256) != 256) { printf("refused: the EEPROM cannot be read\n"); return 1; }
    ee[GC_FLAG] = 1; ee[GC_FLAG + 1] = ee[GC_FLAG + 2] = ee[GC_FLAG + 3] = 0;
    memcpy(ee + GC_TEXT, text, 16);

    unsigned char f[40] = {0};
    f[0] = 16; f[2] = 16;
    put_le64(f + 8, a); put_le64(f + 32, b);
    printf("new: A %.6f  B %.6f  (EEPROM text \"%s\")\n", a, b, text);
    if (check) return eeprom_write(EE_BUS, EE_ADDR, ee, 256, 1) ? 1 : 0;

    const char *tmp = GC_FILE ".new";
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, f, 40) != 40 || fsync(fd)) {
        printf("refused: cannot write %s: %s\n", tmp, strerror(errno));
        if (fd >= 0) close(fd);
        unlink(tmp);
        return 1;
    }
    close(fd);
    klog("gencal: A %.6f B %.6f", a, b);
    int r = eeprom_write(EE_BUS, EE_ADDR, ee, 256, 0);
    if (r) {
        unlink(tmp);
        printf("%s: the file was left as it was\n", r == 1 ? "refused" : "FAILED");
        return r;
    }
    if (rename(tmp, GC_FILE)) { printf("FAILED: rename %s: %s\n", tmp, strerror(errno)); return 2; }
    sync();
    gc_t g = read_file_gc();
    if (!g.ok || g.a != a || g.b != b) { printf("FAILED: %s reads back wrong\n", GC_FILE); return 2; }
    printf("done: file and EEPROM written and read back. Reboot to use them.\n");
    return 0;
}

static int num(const char *s, double *v)
{
    char *e;
    *v = strtod(s, &e);
    return e == s || *e;
}

int cmd_gencal(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "show";
    int check = argc > 2 && !strcmp(argv[argc - 1], "--check");
    double r, h, l, a, b;
    if (!strcmp(c, "show"))  return show(0);
    if (!strcmp(c, "short")) return show(1);
    if (!strcmp(c, "compute") && argc == 5 && !num(argv[2], &r) && !num(argv[3], &h) && !num(argv[4], &l))
        return compute(r, h, l, &a, &b) ? 1 : 0;
    if (!strcmp(c, "set") && argc >= 4 && !num(argv[2], &a) && !num(argv[3], &b))
        return !check && pkg_lock("gencal set") ? 1 : set_gc(a, b, check);
    if (!strcmp(c, "reset")) return !check && pkg_lock("gencal reset") ? 1 : set_gc(1.0, 0.0, check);
    fprintf(stderr, "usage: dsomod gencal [show|short] | compute REF HI LO | set A B [--check] | reset [--check]\n");
    return 1;
}
