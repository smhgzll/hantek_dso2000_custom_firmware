/* report.c - "dsomod report": the firmware check list and the boot report.
 *
 * nograb.so changes phoenix only where it finds what it expects. Each hook
 * checks phoenix's or libanolis's code before it is set up and writes one
 * line to REPORT_FILE (/tmp/dsomod-report.hooks): on, or why it stayed out
 * (phook_report in phook.c). Each phoenix run starts the file again. This
 * command puts those lines next to what can be checked from the files:
 *  - phoenix's and libanolis's SHA-256: the build all addresses were taken
 *    from (docs/PHOENIX_HOOKS.md);
 *  - the libanolis functions nograb.so looks up by name (shim_exports.h,
 *    made from the shim's sources at build time).
 *
 *   dsomod report          files, mode, each hook's state (Tools > Boot report)
 *   dsomod report -v       and what each hook checks
 *   dsomod report short    one line (System > Hook Report shows it as a toast)
 *
 * Some hooks check only when they are first needed (the logic lanes, EXT
 * sync): until then the report says "not checked yet".
 * docs/PHOENIX_HOOKS.md#check-list-and-boot-report
 */
#include "dsomod.h"
#include <elf.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PHOENIX_PATH   "/dso/app/phoenix"
#define LIBANOLIS_PATH "/dso/lib/libanolis.so.0.0.0"
#define SHIM_PATH      "/usr/lib/dsomod/nograb.so"
#define IDENT_CACHE    "/tmp/dsomod-report.ident"   /* path size mtime sha256 */

/* the build dsomod's addresses come from (official update 20250418) */
static const struct { const char *name, *path, *sha; } IDENT[] = {
    { "phoenix",   PHOENIX_PATH,   "bae89011b8b9b7061caa798e39adb87e304f5cc036166dec68d7eade8c1fa856" },
    { "libanolis", LIBANOLIS_PATH, "272745a70c1263fae0354a754599c89d6940c0e1d2371a97cf1a7462ec8412c6" },
};

/* every hook that writes a report line: name, when it checks, what */
static const struct { const char *name, *when, *what; } HOOKS[] = {
    { "shim",       "start",       "nograb.so in phoenix (LD_PRELOAD); watchdog safe mode: only the keypad fixes" },
    { "theme",      "start",       "the theme named in theme.conf (ptheme.c)" },
    { "chn_colors", "start",       "11 + 18 code words of the channel colour functions 0x71d78, 0x71ef8" },
    { "autosave",   "start",       "58 code words of helper_setup_save 0x431d4; KEEP_AUTOSAVE in dsomod.conf (pkey.c)" },
    { "lent",       "start",       "3 code words of setup_autosave_last 0x714e0 (pkey.c)" },
    { "scpi",       "first frame", "PLT stubs and the USB SCPI thread's code (pscpi.c CHECK)" },
    { "meas",       "first frame", "the measurement frame queue's code (pscpi.c MCHECK)" },
    { "arb",        "first frame", "DAC16:BIN's handler and buffer (pscpi.c ACHECK)" },
    { "record",     "first frame", "DATA:ALL?'s place in a record and phoenix's cleanup (pscpi.c RCHECK)" },
    { "gen_box",    "first frame", "FNV-1a of phoenix's listener for the generator (pscpi.c)" },
    { "trig_vdiv",  "first frame", "phoenix's V/div events and edge level code (ptrig.c CHECK)" },
    { "trig_level", "first frame", "the band's writer 0xbe6fc and the state badge's code (ptrig.c LCHECK)" },
    { "meas_exact", "first frame", "FNV-1a of phoenix's crossing finder and its 8 time measurements (pmeas.c)" },
    { "alias_note", "first frame", "FNV-1a of phoenix's 3 functions for a frame, the counter and the memory depth (pmeas.c)" },
    { "smooth",     "first frame", "the same 3 functions as alias_note; settings: /etc/dsomod/smooth.conf (psmooth.c)" },
    { "stat_digits", "first frame", "FNV-1a of phoenix's statistics getter and value text, and of its table of units (pmeas.c)" },
    { "meas_slow",  "first frame", "FNV-1a of phoenix's call that measures a scan or a roll (pmeas.c)" },
    { "stop",       "first frame", "FNV-1a of phoenix's Stop, its state machine's calls and the stopped picture's function (pstop.c)" },
    { "math",       "first frame", "FNV-1a of the functions Math's settings come from; the jump is the one of cover; the average: /etc/dsomod/fft.conf (pmath.c)" },
    { "save",       "first frame", "FNV-1a of the Save to USB key's function, Save CSV and what they use (psave.c); PNG or BMP: /etc/dsomod/save.conf" },
    { "zoom",       "first frame", "FNV-1a of phoenix's Zoom, its frames and the stopped picture's function (pzoom.c)" },
    { "setup_file", "first frame", "FNV-1a of phoenix's unpacker of setup files (psafe.c)" },
    { "cal_stop",   "first frame", "FNV-1a of the calibration's end and of its two calls (psafe.c)" },
    { "place",      "first frame", "FNV-1a of phoenix's level finder and its average, libanolis's table of weights (palign.c)" },
    { "pace",       "first frame", "the code around phoenix's two waits, FNV-1a of its frame queue's put (ppace.c)" },
    { "refresh",    "first frame", "code words of phoenix's refresh and of libanolis's task functions (ppace.c keep_start)" },
    { "keep",       "first frame", "FNV-1a of phoenix's start of a round (0x5b574), of the calls that send a position and store samples, and of the gap in a scan (pkeep.c)" },
    { "input",      "first frame", "FNV-1a of phoenix's functions for the relays' word, the offset DACs and a channel's gain (pinput.c)" },
    { "move",       "first frame", "FNV-1a of the two position knob branches (0x320bc, 0x322fc), the redraw 0x31c20, 0x2f690 and 0x5abdc (ppace.c)" },
    { "auto",       "first frame", "FNV-1a of phoenix's Auto and of its function for a time base (pauto.c)" },
    { "cover",      "first frame", "FNV-1a of phoenix's 2 measurement functions and of the one that sets their texts (pcover.c)" },
    { "gpio",       "first frame", "FNV-1a of phoenix's 2 functions for its GPIO pins (pgpio.c)" },
    { "fpga-regs",  "first frame", "the FPGA's version from the kernel and 32 times by hand, bits 6 and 11 of its status (pbulk.c)" },
    { "repaint",    "first paint", "FNV-1a of libanolis's widget_paint with flush_dirty, window_update and the clip region's setter (pdirt.c)" },
    { "fill",       "first picture", "a picture of 3 x 2 made and filled by libanolis (pfast.c)" },
    { "columns",    "first frame", "FNV-1a of libanolis's 2 functions that draw a trace's columns and dots (pcol.c)" },
    { "tiles",      "first frame", "FNV-1a of libanolis's 3 functions that copy the wave area (pcopy.c)" },
    { "console",    "start",       "where phoenix's printed text goes: only the serial console is closed to it (phook.c)" },
    { "layers",     "first frame", "the display engine's registers as the kernel's driver should have set them (phwl.c)" },
    { "menus",      "first menu",  "libanolis's menu functions; NATIVE_MENU in dsomod.conf (menuext.c)" },
    { "lists",      "first menu",  "FNV-1a of libanolis's choose_button and radio functions (plist.c)" },
    { "apps",       "first menu (an item opens an own menu)", "FNV-1a of phoenix's menu_open and Utility sync; menu resources" },
    { "frame",      "first frame", "libanolis's canvas copy function: overlay, theme effects, spectrum (povl.c)" },
    { "lanes",      "first frame", "the copy function + FNV-1a of 3 horizontal getters (pla.c)" },
    { "extsync",    "EXT sync",    "code words before the 2 frame queue calls, a page for veneers (pla.c)" },
};
#define NHOOKS ((int)(sizeof HOOKS / sizeof HOOKS[0]))

static const char *const EXPORTS[] = {
#include "shim_exports.h"
};
#define NEXPORTS ((int)(sizeof EXPORTS / sizeof EXPORTS[0]))

/* ------------------------------------------------------------ identity */
/* 1 known, 0 other build, -1 no file; sha: the file's (cached by size + mtime) */
static int ident(int i, char sha[65])
{
    struct stat st;
    sha[0] = 0;
    if (stat(IDENT[i].path, &st)) return -1;
    char line[200], p[96];
    long long sz, mt;
    FILE *f = fopen(IDENT_CACHE, "r");
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "%95s %lld %lld %64s", p, &sz, &mt, sha) == 4 && !strcmp(p, IDENT[i].path) &&
            sz == (long long)st.st_size && mt == (long long)st.st_mtime) break;
        else sha[0] = 0;
    if (f) fclose(f);
    if (!sha[0]) {
        if (sha256_file(IDENT[i].path, sha)) { sha[0] = 0; return -1; }
        f = fopen(IDENT_CACHE, "a");
        if (f) { fprintf(f, "%s %lld %lld %s\n", IDENT[i].path, (long long)st.st_size, (long long)st.st_mtime, sha); fclose(f); }
    }
    return !strcmp(sha, IDENT[i].sha);
}

/* ------------------------------------------------------------ exports */
/* found[i]: EXPORTS[i] is a defined function in the library's .dynsym (as
 * phook.c's lookup wants it); returns how many, -1 when the file is unreadable */
static int exports_check(const char *path, unsigned char *found)
{
    memset(found, 0, NEXPORTS);
    int fd = open(path, O_RDONLY | O_CLOEXEC), n = -1;
    if (fd < 0) return -1;
    Elf32_Ehdr eh;
    Elf32_Shdr *sh = NULL;
    Elf32_Sym *sym = NULL;
    char *str = NULL;
    if (pread(fd, &eh, sizeof eh, 0) != (ssize_t)sizeof eh || memcmp(eh.e_ident, ELFMAG, SELFMAG) ||
        eh.e_ident[EI_CLASS] != ELFCLASS32 || eh.e_shentsize != sizeof(Elf32_Shdr) ||
        !eh.e_shnum || eh.e_shnum > 256)
        goto out;
    size_t shsz = (size_t)eh.e_shnum * sizeof *sh;
    sh = malloc(shsz);
    if (!sh || pread(fd, sh, shsz, eh.e_shoff) != (ssize_t)shsz) goto out;
    int d = 0;
    while (d < eh.e_shnum && sh[d].sh_type != SHT_DYNSYM) d++;
    if (d == eh.e_shnum || sh[d].sh_link >= eh.e_shnum) goto out;
    const Elf32_Shdr *ds = &sh[d], *ss = &sh[ds->sh_link];
    if (ds->sh_size > (8u << 20) || ss->sh_size > (8u << 20) || !ss->sh_size) goto out;
    sym = malloc(ds->sh_size);
    str = malloc(ss->sh_size + 1);
    if (!sym || !str || pread(fd, sym, ds->sh_size, ds->sh_offset) != (ssize_t)ds->sh_size ||
        pread(fd, str, ss->sh_size, ss->sh_offset) != (ssize_t)ss->sh_size)
        goto out;
    str[ss->sh_size] = 0;
    n = 0;
    for (size_t k = 0; k < ds->sh_size / sizeof *sym; k++) {
        const Elf32_Sym *s = &sym[k];
        if (s->st_shndx == SHN_UNDEF || !s->st_value || ELF32_ST_TYPE(s->st_info) != STT_FUNC ||
            s->st_name >= ss->sh_size)
            continue;
        const char *nm = str + s->st_name;
        for (int i = 0; i < NEXPORTS; i++)
            if (!found[i] && nm[0] == EXPORTS[i][0] && !strcmp(nm, EXPORTS[i])) { found[i] = 1; n++; break; }
    }
out:
    free(sh); free(sym); free(str);
    close(fd);
    return n;
}

/* ------------------------------------------------------------ the hooks' lines */
typedef struct { char state[12], detail[200]; } line_t;

/* the last line of each hook; returns the pid of the phoenix that wrote the
 * file (0: no file, or no "shim" line) */
static int read_report(line_t *ln)
{
    memset(ln, 0, sizeof(line_t) * NHOOKS);
    FILE *f = fopen(REPORT_FILE, "r");
    if (!f) return 0;
    char b[300];
    while (fgets(b, sizeof b, f)) {
        b[strcspn(b, "\n")] = 0;
        char *st = strchr(b, '\t');
        if (!st) continue;
        *st++ = 0;
        char *de = strchr(st, '\t');
        if (de) *de++ = 0; else de = "";
        for (int i = 0; i < NHOOKS; i++)
            if (!strcmp(b, HOOKS[i].name)) {
                snprintf(ln[i].state, sizeof ln[i].state, "%s", st);
                snprintf(ln[i].detail, sizeof ln[i].detail, "%s", de);
            }
    }
    fclose(f);
    return !strncmp(ln[0].detail, "pid ", 4) ? atoi(ln[0].detail + 4) : 0;
}

/* how phoenix runs now: a sentence (and a few words for the toast), and
 * whether the report is this run's */
static void mode(int pid, const line_t *ln, char *buf, size_t n, const char **brief, int *current)
{
    int run = phoenix_pid();
    *current = pid > 0 && run == pid;
    if (file_exists(SAFEBOOT_FILE)) {
        snprintf(buf, n, "safe boot: phoenix runs without nograb.so (dsomod safe status)");
        *brief = "off, safe boot";
    } else if (!file_exists(SHIM_PATH)) {
        snprintf(buf, n, "no %s: phoenix runs without dsomod's hooks", SHIM_PATH);
        *brief = "no nograb.so";
    } else if (!pid) {
        snprintf(buf, n, run > 0 ? "no report: phoenix (pid %d) has not written one" :
                                   "no report: phoenix is not running", run);
        *brief = "no report";
    } else if (!*current && run > 0) {
        snprintf(buf, n, "report from an earlier phoenix (pid %d); pid %d has not written one", pid, run);
        *brief = "no report from this phoenix";
    } else if (!*current) {
        snprintf(buf, n, "phoenix is not running; report from its last run (pid %d)", pid);
        *brief = "phoenix not running";
    } else if (!strcmp(ln[0].state, "safe")) {
        snprintf(buf, n, "watchdog safe mode (pid %d): only the keypad fixes", pid);
        *brief = "watchdog safe mode";
    } else {
        snprintf(buf, n, "hooks on, phoenix pid %d", pid);
        *brief = NULL;
    }
}

/* ------------------------------------------------------------ output */
static int report_short(void)
{
    line_t ln[NHOOKS];
    int pid = read_report(ln), cur;
    char m[160], sha[65];
    const char *brief;
    mode(pid, ln, m, sizeof m, &brief, &cur);
    int known = ident(0, sha);
    const char *who = known > 0 ? "phoenix known" : known == 0 ? "phoenix UNKNOWN" : "no phoenix";
    if (brief) {
        printf("Hooks: %s; %s\n", brief, who);
        return 0;
    }
    int on = 0, off = 0, stock = 0, first = -1;
    for (int i = 0; i < NHOOKS; i++) {
        if (!strcmp(ln[i].state, "on")) on++;
        else if (!strcmp(ln[i].state, "off")) off++;
        else if (ln[i].state[0]) { stock++; if (first < 0) first = i; }
    }
    if (stock)
        printf("Hooks %d on, %d off, %d stock (%s); %s\n", on, off, stock, HOOKS[first].name, who);
    else
        printf("Hooks %d on, %d off, none stock; %s\n", on, off, who);
    return 0;
}

int cmd_report(int argc, char **argv)
{
    int verbose = argc > 1 && !strcmp(argv[1], "-v");
    if (argc > 1 && !strcmp(argv[1], "short")) return report_short();
    if (argc > 1 && !verbose) { fprintf(stderr, "dsomod report [-v|short]\n"); return 2; }

    /* short enough for the dsomod menu's log screen (Tools > Boot report) */
    for (int i = 0; i < (int)(sizeof IDENT / sizeof IDENT[0]); i++) {
        char sha[65];
        int k = ident(i, sha);
        if (k > 0) printf("%-10s known build 20250418\n", IDENT[i].name);
        else if (k == 0) printf("%-10s OTHER BUILD, sha256 %s\n", IDENT[i].name, sha);
        else printf("%-10s %s: cannot read\n", IDENT[i].name, IDENT[i].path);
    }
    unsigned char found[NEXPORTS];
    int nf = exports_check(LIBANOLIS_PATH, found);
    if (nf < 0) printf("%-10s cannot read %s's symbols\n", "exports", LIBANOLIS_PATH);
    else {
        printf("%-10s %d of %d libanolis functions nograb.so uses\n", "exports", nf, NEXPORTS);
        for (int i = 0; i < NEXPORTS; i++) if (!found[i]) printf("%-10s missing: %s\n", "", EXPORTS[i]);
    }

    line_t ln[NHOOKS];
    int pid = read_report(ln), cur;
    char m[160];
    const char *brief;
    mode(pid, ln, m, sizeof m, &brief, &cur);
    char crash[120];
    if (crash_brief(crash, sizeof crash, 0)) printf("%-10s %s (dsomod crash)\n", "last crash", crash);
    printf("%-10s %s\nhooks (%s):\n", "mode", m, REPORT_FILE);
    for (int i = 0; i < NHOOKS; i++) {
        if (ln[i].state[0])
            printf("  %-10s %-5s %s\n", HOOKS[i].name, ln[i].state, ln[i].detail);
        else if (!brief)
            printf("  %-10s %-5s not checked yet (%s)\n", HOOKS[i].name, "-", HOOKS[i].when);
        else
            printf("  %-10s %-5s\n", HOOKS[i].name, "-");
    }
    if (!verbose) return 0;
    printf("\non: in use. off: turned off by a setting. stock: phoenix or libanolis\n"
           "is not as expected there, so that hook stays out and phoenix's own\n"
           "behaviour is left as it is.\n\nWhat each hook checks\n");
    for (int i = 0; i < NHOOKS; i++) printf("  %-10s %s\n", HOOKS[i].name, HOOKS[i].what);
    return 0;
}
