/* cal.c - what phoenix's channel calibration holds (read only)
 *
 * phoenix 20250418 keeps the channels' calibration in /cache/cali.dat
 * (docs/CALIBRATION.md; init_calibration_result 0x80b9c reads it,
 * calibration_store_result 0xbaba8 writes it):
 *   0      u32 0x12345678
 *   4      u32 0x00000101, the same value phoenix puts at EEPROM 0x19; the
 *          gains are applied only when it is there and flag bit 1 is set
 *          (the gain getter 0xba908; they go to FPGA registers 0x7B/0x40,
 *          0x7C/0x41)
 *   8      0x840 bytes of tables (g_cal_tables): three blocks of 0x2C0
 *   0x848  u32 0x89ABCDEF
 *   0x84C  struct tm (0x2C bytes): when it was written, local time
 *   0x878  u32 flags: bit 0 offsets, bit 1 gains, bit 2 gnd.dat,
 *          bit 3 the second offset table
 * The EEPROM holds the factory's gains at 0x28..0xD7 when 0x19..0x1C hold
 * the marker; calibration_amp_result_read_eeprom (0xbaf30) copies them into
 * the tables: mode m (1 first), channel c, V/div index v = 2..12 at EEPROM
 * 0x28 + (1 - m) * 0x58 + c * 0x2C + (v - 2) * 4 and in the tables at
 * 0x1E4 + m * 0x2C0 + c * 0x38 + (v - 1) * 4, both u32 little-endian.
 *
 *   dsomod cal [show]   everything below
 *   dsomod cal short    one line (Utility -> Cal Info)
 *   dsomod cal check    against a reference (calcheck.c)
 *   dsomod cal resp     frequency response with an external generator (calcheck.c)
 *
 * Writes nothing, and prints no table values (they are this scope's own):
 * only whether the parts are there and whether they agree.
 */
#include "dsomod.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef CAL_FILE                           /* tests/cal points these elsewhere */
#define CAL_FILE     "/cache/cali.dat"
#define CAL_DEFAULT  "/dso/etc/data/cali.dat"
#define CAL_GND      "/cache/gnd.dat"
#endif
#define CAL_SIZE     2172
#define CAL_TABLES   8
#define CAL_TLEN     0x840
#define CAL_END      0x848
#define CAL_TIME     0x84C
#define CAL_FLAGS    0x878
#define CAL_MARK1    0x12345678u
#define CAL_MARK2    0x89ABCDEFu
#define EE_MARK      0x00000101u
#define EE_MARK_AT   0x19
#define EE_BUS       "/dev/i2c-0"
#define EE_ADDR      0x50
#define N_GAINS      44                     /* 2 modes x 2 channels x 11 V/div */

typedef struct {
    int n;                                  /* bytes read; -1 missing */
    int marks;                              /* both markers in place */
    unsigned flags;
    int year, mon, day, hour, min;          /* -1 year: no valid time */
    unsigned char d[CAL_SIZE];
} calf_t;

static unsigned le32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

static void load(const char *path, calf_t *c)
{
    memset(c, 0, sizeof *c);
    c->n = -1; c->year = -1;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    unsigned char extra;
    ssize_t n = read(fd, c->d, sizeof c->d);
    if (n == CAL_SIZE && read(fd, &extra, 1) == 1) n++;      /* longer than phoenix writes */
    close(fd);
    c->n = n < 0 ? 0 : (int)n;
    if (c->n < CAL_FLAGS + 4) return;
    c->marks = le32(c->d) == CAL_MARK1 && le32(c->d + CAL_END) == CAL_MARK2;
    c->flags = le32(c->d + CAL_FLAGS);
    const unsigned char *t = c->d + CAL_TIME;                 /* sec min hour mday mon year */
    int mi = (int)le32(t + 4), h = (int)le32(t + 8), md = (int)le32(t + 12);
    int mo = (int)le32(t + 16), y = (int)le32(t + 20);
    if (mi >= 0 && mi < 60 && h >= 0 && h < 24 && md >= 1 && md <= 31 && mo >= 0 && mo < 12 &&
        y >= 70 && y < 300) {
        c->year = y + 1900; c->mon = mo + 1; c->day = md; c->hour = h; c->min = mi;
    }
}

static int gain_ee(int m, int ch, int v) { return 0x28 + (1 - m) * 0x58 + ch * 0x2C + (v - 2) * 4; }
static int gain_file(int m, int ch, int v) { return CAL_TABLES + 0x1E4 + m * 0x2C0 + ch * 0x38 + (v - 1) * 4; }

/* how many of the 44 EEPROM gains equal the file's */
static int gains_agree(const unsigned char *ee, const calf_t *c)
{
    int same = 0;
    for (int m = 1; m >= 0; m--)
        for (int ch = 0; ch < 2; ch++)
            for (int v = 2; v <= 12; v++)
                same += !memcmp(ee + gain_ee(m, ch, v), c->d + gain_file(m, ch, v), 4);
    return same;
}

static void flag_names(unsigned f, char *out, size_t len)
{
    static const char *const name[] = { "offsets", "gains", "gnd.dat", "second offset table" };
    out[0] = 0;
    for (int i = 0; i < 4; i++)
        if (f & 1u << i) snprintf(out + strlen(out), len - strlen(out), "%s%s", out[0] ? ", " : "", name[i]);
    if (f & ~0xFu) snprintf(out + strlen(out), len - strlen(out), "%sunknown bits", out[0] ? ", " : "");
    if (!out[0]) snprintf(out, len, "none");
}

static int show(int brief)
{
    static calf_t c, def;
    unsigned char ee[256];
    char model[32], when[40], fl[96];
    load(CAL_FILE, &c);
    load(CAL_DEFAULT, &def);
    int ee_ok = eeprom_read(EE_BUS, EE_ADDR, ee, 256) == 256;
    int ee_mark = ee_ok && le32(ee + EE_MARK_AT) == EE_MARK;
    int valid = c.n >= CAL_SIZE && c.marks;          /* phoenix reads the first 2172 bytes */
    int def_ok = def.n >= CAL_SIZE && def.marks;
    int is_default = valid && def_ok && !memcmp(c.d + CAL_TABLES, def.d + CAL_TABLES, CAL_TLEN);
    int agree = valid && ee_mark ? gains_agree(ee, &c) : -1;
    int word4 = valid && le32(c.d + 4) == EE_MARK;
    int gains_used = valid && (c.flags & 2) && word4;
    struct stat st;
    int gnd = stat(CAL_GND, &st) == 0 ? (int)st.st_size : -1;

    if (c.year > 0) snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d",
                             c.year, c.mon, c.day, c.hour, c.min);
    else snprintf(when, sizeof when, "no valid time");

    if (brief) {
        if (c.n < 0) printf("Cal: no %s, %s\n", CAL_FILE,
                            ee_mark ? "phoenix takes the EEPROM gains" : ee_ok ? "phoenix uses the default"
                            : "EEPROM unreadable");
        else if (!valid) printf("Cal: %s is damaged, see dsomod cal\n", CAL_FILE);
        else if (is_default) printf("Cal: the shipped default, no Self Cal stored\n");
        else if (!gains_used) printf("Cal stored %s, gains NOT in use\n", when);
        else printf("Cal stored %s, %s\n", when,
                    agree == N_GAINS ? "gains = EEPROM" : agree >= 0 ? "gains DIFFER from EEPROM"
                    : ee_ok ? "no gains in EEPROM" : "EEPROM unreadable");
        return 0;
    }

    if (sysinf_get("Model", model, sizeof model) || !model[0]) snprintf(model, sizeof model, "unknown");
    printf("model: %s\n", model);
    if (c.n < 0) {
        printf("%s: missing\n", CAL_FILE);
        printf("  at its next start phoenix %s\n", ee_mark
               ? "takes the gains from the EEPROM and writes this file (no offsets);\n"
                 "  by its code the gains take effect from the start after that"
               : ee_ok ? "uses " CAL_DEFAULT " (the EEPROM has no gains)"
               : "takes the EEPROM gains if it can read them, else " CAL_DEFAULT);
    } else if (!valid) {
        printf("%s: %d bytes, %s\n", CAL_FILE, c.n,
               c.n < CAL_SIZE ? "shorter than the 2172 phoenix writes" : "markers missing");
        printf("  phoenix stops reading a file without its markers and does not fall back\n"
               "  to the EEPROM or the default. Without the file it takes the EEPROM's gains\n"
               "  at its next start; a Self Cal then stores the offsets. Backups: docs/RESTORE.md\n");
    } else {
        flag_names(c.flags, fl, sizeof fl);
        printf("%s: %s, markers in place\n", CAL_FILE, c.n == CAL_SIZE ? "2172 bytes"
               : "longer than 2172 bytes (phoenix reads the first 2172)");
        printf("  written: %s%s\n", when, c.year == 1970 ? " (the clock was not set)" : " (the scope's clock)");
        printf("  flags:   0x%X = %s\n", c.flags, fl);
        if (!def_ok) printf("  tables:  %s cannot be read to compare\n", CAL_DEFAULT);
        else printf("  tables:  %s\n", is_default ? "the same as the shipped default: no Self Cal stored"
                                                  : "differ from the shipped default: a calibration was stored");
        printf("  gains:   %s\n", gains_used ? "in use"
               : !(c.flags & 2) ? "NOT in use (flag bit 1 clear): the defaults apply"
               : "NOT in use: the word at offset 4 is not 0x101, the defaults apply");
    }
    if (valid && (c.flags & 4))
        printf("%s: %s\n", CAL_GND, gnd == 8 ? "in use, 8 bytes" : gnd < 0 ? "in use but MISSING"
                                                                  : "in use but not 8 bytes");
    else printf("%s: %s\n", CAL_GND, gnd < 0 ? "not used, none" : "not used (flag bit 2 clear)");
    if (!ee_ok) printf("EEPROM: cannot be read\n");
    else if (!ee_mark) printf("EEPROM: no gain marker at 0x%02X: no factory gains there\n", EE_MARK_AT);
    else if (agree < 0) printf("EEPROM: factory gains present; nothing to compare them with\n");
    else printf("EEPROM: factory gains present; %d of %d equal %s's%s\n", agree, N_GAINS, CAL_FILE,
                agree == N_GAINS ? "" : "\n  phoenix uses the file's: it reads the EEPROM only when the file is missing");
    return 0;
}

int cmd_cal(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "show";
    if (!strcmp(c, "show"))  return show(0);
    if (!strcmp(c, "short")) return show(1);
    if (!strcmp(c, "check")) return cal_check(argc, argv);
    if (!strcmp(c, "resp"))  return cal_resp(argc, argv);
    fprintf(stderr, "usage: dsomod cal [show|short] | check CH REF [sine] [--limit PCT]\n"
                    "       dsomod cal resp CH [VPP] [--points N] [--profile NAME]\n"
                    "  channel calibration, read only (docs/CALIBRATION.md)\n");
    return 1;
}
