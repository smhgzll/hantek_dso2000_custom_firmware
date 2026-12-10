/* arb.c - arbitrary waveforms for the signal generator's ARB1..ARB4 slots
 * (D models): built-in shapes, a formula, a CSV file, or one period of a
 * channel, written into a slot from Wave Gen's own menu or the console.
 *
 *   dsomod arb status                what each slot holds
 *   dsomod arb shapes                the built-in shapes
 *   dsomod arb write N SHAPE         a built-in shape into ARBn
 *   dsomod arb write N -e 'EXPR'     a formula of x (0..1 is one period)
 *   dsomod arb write N -f FILE       one value per line (the last number on
 *                                    the line), 2 to 1000000 values, resampled
 *                                    to 4096
 *   dsomod arb capture N [-c 1|2] [-p PERIODS]
 *                                    PERIODS periods (default 1) of a channel's
 *                                    record; the generator's frequency,
 *                                    amplitude and offset are set to match
 *   dsomod arb export N FILE         the slot to FILE: .csv (one value per
 *                                    line, -1..1) or .arb (phoenix's file)
 *   dsomod arb show [N]              the slot in the wave area for 10 s
 *   options: -r  (write) the values are used as they are, -1..1
 *                (default: scaled so that min..max is the full range)
 *            -q  no preview in the wave area
 *
 * A slot holds 4096 samples u = 0..4095, unsigned, 2048 = 0 V: 1..4095 is
 * -Amp/2..+Amp/2 of Wave Gen's amplitude. phoenix makes the generator's
 * 12-bit two's complement codes from them with (u + 2048) mod 4096 (0x77cc8;
 * its own Sine, Square and Ramp tables are two's complement); a value above
 * 4095 is not a valid sample. It keeps each slot in /dso/app/home/wave/N.arb
 * ("arb\0", u32 0x1100, 4096 u16 little endian) and loads them when it
 * starts. It has no editor, only the USB command :DDS:ARB:DAC16:BIN: 8192
 * bytes (u16 little endian) into the slot of the current Wave type; phoenix
 * then saves the file and loads the generator. dsomod sends the same
 * command through nograb.so's SCPI (pscpi.c guards it), after setting Wave
 * to ARBn. Inside this file a sample is s = u - 2048, -2047..2047.
 *
 * The Wave Gen items (60-dsomod.menu): Arb Slot (SLOT), Arb Shape (SHAPE),
 * CH1 to Arb, USB to Arb (/mnt/udisk/arbN.csv). Their commands ("dsomod
 * native arb-...") must not use SCPI: they write a request and start the
 * background job ("dsomod arb job"), which writes the slot and tells the
 * result in a toast. A shape is written once the item has rested for
 * 1.2 s, so stepping through the shapes writes only the last one.
 *
 * The web page's Arb tab (web.c /api/arb) draws and edits a wave in the
 * browser and writes it with arb_put(), the same way as the console;
 * shapes and formulas for it are made here (arb_render).
 *
 * /etc/dsomod/arb.conf: SLOT and SHAPE (what the items show) and, for each
 * slot dsomod wrote, SHAPEn, CRCn (of the 8192 bytes) and SRCn (what it was
 * made from). A slot file without that CRC was changed by phoenix (Recall)
 * or something else.
 */
#include "dsomod.h"
#include "overlay.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ARB_N      4096
#define ARB_FULL   2047
#define ARB_ZERO   2048                     /* u for 0 V */
#define ARB_DIR    "/dso/app/home/wave"     /* phoenix: "home/wave/%d.arb" in /dso/app */
#define ARB_HDR    8
#define ARB_FSIZE  (ARB_HDR + 2 * ARB_N)
#define ARB_CONF   CONF_DIR "/arb.conf"
#define ARB_REQ    "/tmp/dsomod-arb.req"
#define ARB_STATE  "/tmp/dsomod-arb.state"
#define ARB_LOCK   "/tmp/dsomod-arb.lock"
#define REST_MS    1200                     /* a shape is written after the item rests */
#define CSV_MAX    (8L << 20)
#define CSV_VALUES 1000000
#define MIN_SPP    40                       /* capture: samples per period */
#define PREVIEW_S  10
#define TYPE_SETTLE_MS 1500                 /* after :DDS:TYPE, before the block */

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static volatile sig_atomic_t g_term;
static void on_term(int s) { (void)s; g_term = 1; }

static void nap_ms(long ms)
{
    long end = now_ms() + ms;
    while (!g_term) {
        long left = end - now_ms();
        if (left <= 0) break;
        struct timespec t = { 0, (left > 100 ? 100 : left) * 1000000L };
        nanosleep(&t, NULL);
    }
}

/* ------------------------------------------------------------- shapes */
typedef double (*shape_fn)(double x);
static double sh_sinc(double x) { double u = (x - 0.5) * 16; return fabs(u) < 1e-9 ? 1 : sin(M_PI * u) / (M_PI * u); }
static double sh_gauss(double x) { double u = (x - 0.5) / 0.1; return exp(-u * u / 2); }
static double sh_lorentz(double x) { double u = (x - 0.5) / 0.05; return 1 / (1 + u * u); }
static double sh_expfall(double x) { return exp(-x / 0.2); }
static double sh_halfrect(double x) { double s = sin(2 * M_PI * x); return s > 0 ? s : 0; }
static double sh_fullrect(double x) { return fabs(sin(M_PI * x)); }
static double sh_trapezoid(double x) { return x < 0.1 ? x / 0.1 : x < 0.5 ? 1 : x < 0.6 ? (0.6 - x) / 0.1 : 0; }
static double sh_stairs(double x) { return floor(x * 8) / 7; }
static double sh_damped(double x) { return exp(-5 * x) * sin(2 * M_PI * 10 * x); }
static double bump(double x, double a, double m, double s) { double u = (x - m) / s; return a * exp(-u * u / 2); }
static double sh_cardiac(double x)
{
    return bump(x, 0.12, 0.20, 0.025) + bump(x, -0.10, 0.33, 0.008) + bump(x, 1.0, 0.35, 0.010) +
           bump(x, -0.20, 0.37, 0.010) + bump(x, 0.25, 0.60, 0.040);
}
static double sh_am(double x) { return (1 + 0.5 * sin(2 * M_PI * x)) * sin(2 * M_PI * 10 * x); }
static double sh_sineh3(double x) { return sin(2 * M_PI * x) + 0.1 * sin(6 * M_PI * x); }

/* key: the Arb Shape item's value and SHAPEn; name: what the item shows */
static const struct { const char *key, *name, *what; shape_fn f; } SHAPES[] = {
    { "sinc",      "Sinc",      "sin(pi u)/(pi u), u = 16 (x - 0.5): 7 side lobes each side", sh_sinc },
    { "gauss",     "Gauss",     "Gaussian pulse, sigma 0.1 period", sh_gauss },
    { "lorentz",   "Lorentz",   "Lorentzian pulse, half width 0.05 period", sh_lorentz },
    { "expfall",   "Exp Fall",  "exp(-x / 0.2), x = 0..1", sh_expfall },
    { "halfrect",  "Half Rect", "half-wave rectified sine", sh_halfrect },
    { "fullrect",  "Full Rect", "full-wave rectified sine, one hump per period", sh_fullrect },
    { "trapezoid", "Trapezoid", "rise 10 %, high 40 %, fall 10 %, low 40 %", sh_trapezoid },
    { "stairs",    "Stairs",    "8 steps up", sh_stairs },
    { "damped",    "Damped",    "10 sine cycles falling as exp(-5 x)", sh_damped },
    { "cardiac",   "Cardiac",   "ECG-like beat: P, Q, R, S, T as Gaussian bumps", sh_cardiac },
    { "am",        "AM",        "10 sine cycles, 50 % amplitude modulated", sh_am },
    { "sineh3",    "Sine+H3",   "sine with 10 % third harmonic (H3 -20 dBc)", sh_sineh3 },
};
#define NSHAPES ((int)(sizeof SHAPES / sizeof *SHAPES))

static int shape_find(const char *k)
{
    for (int i = 0; i < NSHAPES; i++)
        if (!strcasecmp(k, SHAPES[i].key) || !strcasecmp(k, SHAPES[i].name)) return i;
    return -1;
}

/* ------------------------------------------------------------- formula */
/* x, pi, e; + - * / % ^, comparisons (1 or 0); functions of one argument:
 * sin cos tan asin acos atan sinh cosh tanh exp log ln log10 sqrt abs sgn
 * floor ceil round frac sinc gauss rect tri saw sq; of two: min max pow
 * atan2; rnd() is -1..1, the same sequence each time */
typedef struct { const char *p, *at; double x; const char *err; uint32_t rnd; } ex_t;

static double ex_expr(ex_t *e);
static void ex_ws(ex_t *e) { while (*e->p == ' ' || *e->p == '\t') e->p++; }
static int ex_eat(ex_t *e, const char *t)
{
    ex_ws(e);
    size_t n = strlen(t);
    if (strncmp(e->p, t, n)) return 0;
    e->p += n;
    return 1;
}
static double ex_fail(ex_t *e, const char *why)
{
    if (!e->err) { e->err = why; e->at = e->p; }
    return 0;
}

static double frac(double v) { return v - floor(v); }

static double ex_call(ex_t *e, const char *f, const double *a, int na)
{
    static const char *const ONE[] = {
        "sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "exp", "log", "ln",
        "log10", "sqrt", "abs", "sgn", "floor", "ceil", "round", "frac", "sinc", "gauss", "rect",
        "tri", "saw", "sq" };
    static const char *const TWO[] = { "min", "max", "pow", "atan2" };
    int want = strcmp(f, "rnd") ? -1 : 0;
    for (unsigned i = 0; i < sizeof ONE / sizeof *ONE; i++) if (!strcmp(f, ONE[i])) want = 1;
    for (unsigned i = 0; i < sizeof TWO / sizeof *TWO; i++) if (!strcmp(f, TWO[i])) want = 2;
    if (want < 0) return ex_fail(e, "unknown function");
    if (na != want) return ex_fail(e, "wrong number of arguments");
    double u = a[0], v = a[1];
    if (!strcmp(f, "sin")) return sin(u);
    if (!strcmp(f, "cos")) return cos(u);
    if (!strcmp(f, "tan")) return tan(u);
    if (!strcmp(f, "asin")) return asin(u);
    if (!strcmp(f, "acos")) return acos(u);
    if (!strcmp(f, "atan")) return atan(u);
    if (!strcmp(f, "sinh")) return sinh(u);
    if (!strcmp(f, "cosh")) return cosh(u);
    if (!strcmp(f, "tanh")) return tanh(u);
    if (!strcmp(f, "exp")) return exp(u);
    if (!strcmp(f, "log") || !strcmp(f, "ln")) return log(u);
    if (!strcmp(f, "log10")) return log10(u);
    if (!strcmp(f, "sqrt")) return sqrt(u);
    if (!strcmp(f, "abs")) return fabs(u);
    if (!strcmp(f, "sgn")) return (u > 0) - (u < 0);
    if (!strcmp(f, "floor")) return floor(u);
    if (!strcmp(f, "ceil")) return ceil(u);
    if (!strcmp(f, "round")) return round(u);
    if (!strcmp(f, "frac")) return frac(u);
    if (!strcmp(f, "sinc")) return fabs(u) < 1e-12 ? 1 : sin(M_PI * u) / (M_PI * u);
    if (!strcmp(f, "gauss")) return exp(-u * u / 2);
    if (!strcmp(f, "rect")) return fabs(u) < 0.5 ? 1 : 0;
    if (!strcmp(f, "tri")) return fabs(u) < 1 ? 1 - fabs(u) : 0;
    if (!strcmp(f, "saw")) return 2 * frac(u) - 1;
    if (!strcmp(f, "sq")) return frac(u) < 0.5 ? 1 : -1;
    if (!strcmp(f, "min")) return u < v ? u : v;
    if (!strcmp(f, "max")) return u > v ? u : v;
    if (!strcmp(f, "pow")) return pow(u, v);
    if (!strcmp(f, "atan2")) return atan2(u, v);
    e->rnd = e->rnd * 1664525u + 1013904223u;                  /* rnd() */
    return (e->rnd >> 8) / 8388608.0 - 1;
}

static double ex_atom(ex_t *e)
{
    ex_ws(e);
    if (e->err) return 0;
    const char *c = e->p;
    if (isdigit((unsigned char)*c) || (*c == '.' && isdigit((unsigned char)c[1]))) {
        char *end;
        double v = strtod(c, &end);
        e->p = end;
        return v;
    }
    if (*c == '(') {
        e->p++;
        double v = ex_expr(e);
        return ex_eat(e, ")") ? v : ex_fail(e, "')' expected");
    }
    if (isalpha((unsigned char)*c)) {
        char name[16];
        int n = 0;
        while (isalnum((unsigned char)*e->p) || *e->p == '_') {
            if (n < 15) name[n++] = (char)tolower((unsigned char)*e->p);
            e->p++;
        }
        name[n] = 0;
        if (!strcmp(name, "x")) return e->x;
        if (!strcmp(name, "pi")) return M_PI;
        if (!strcmp(name, "e")) return M_E;
        if (!ex_eat(e, "(")) { e->p = c; return ex_fail(e, "unknown name"); }
        double a[2] = { 0, 0 };
        int na = 0;
        if (!ex_eat(e, ")")) {
            do {
                if (na == 2) return ex_fail(e, "too many arguments");
                a[na++] = ex_expr(e);
            } while (!e->err && ex_eat(e, ","));
            if (!ex_eat(e, ")")) return ex_fail(e, "')' expected");
        }
        if (e->err) return 0;
        const char *keep = e->p;
        e->p = c;
        double v = ex_call(e, name, a, na);
        if (!e->err) e->p = keep;
        return v;
    }
    return ex_fail(e, *c ? "a value expected" : "the formula ends too early");
}

static double ex_unary(ex_t *e);
static double ex_pow(ex_t *e)
{
    double b = ex_atom(e);
    return ex_eat(e, "^") ? pow(b, ex_unary(e)) : b;
}
static double ex_unary(ex_t *e)
{
    if (ex_eat(e, "-")) return -ex_unary(e);
    if (ex_eat(e, "+")) return ex_unary(e);
    return ex_pow(e);
}
static double ex_mul(ex_t *e)
{
    double v = ex_unary(e);
    while (!e->err) {
        if (ex_eat(e, "*")) v *= ex_unary(e);
        else if (ex_eat(e, "/")) v /= ex_unary(e);
        else if (ex_eat(e, "%")) { double d = ex_unary(e); v = d != 0 ? v - d * floor(v / d) : NAN; }
        else break;
    }
    return v;
}
static double ex_add(ex_t *e)
{
    double v = ex_mul(e);
    while (!e->err) {
        if (ex_eat(e, "+")) v += ex_mul(e);
        else if (ex_eat(e, "-")) v -= ex_mul(e);
        else break;
    }
    return v;
}
static double ex_expr(ex_t *e)
{
    double v = ex_add(e);
    if (ex_eat(e, "<=")) return v <= ex_add(e);
    if (ex_eat(e, ">=")) return v >= ex_add(e);
    if (ex_eat(e, "==")) return v == ex_add(e);
    if (ex_eat(e, "!=")) return v != ex_add(e);
    if (ex_eat(e, "<")) return v < ex_add(e);
    if (ex_eat(e, ">")) return v > ex_add(e);
    return v;
}

static int formula(const char *s, double *out, char *err, size_t el)
{
    ex_t e;
    memset(&e, 0, sizeof e);
    e.rnd = 12345;
    for (int i = 0; i < ARB_N; i++) {
        e.p = s; e.x = i / (double)ARB_N; e.err = NULL;
        double v = ex_expr(&e);
        ex_ws(&e);
        if (!e.err && *e.p) ex_fail(&e, "unexpected text");
        if (e.err) { snprintf(err, el, "formula: %s at \"%.16s\"", e.err, e.at); return -1; }
        if (!isfinite(v)) { snprintf(err, el, "formula: no value at x = %.5f", e.x); return -1; }
        out[i] = v;
    }
    return 0;
}

/* ------------------------------------------------------------- CSV */
/* the last number on each line ('.' decimal point; separators , ; tab space) */
static int csv_read(const char *path, double **vals, int *nv, char *err, size_t el)
{
    *vals = NULL; *nv = 0;
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, el, "cannot open %s: %s", path, strerror(errno)); return -1; }
    struct stat st;
    if (!fstat(fileno(f), &st) && st.st_size > CSV_MAX) {
        fclose(f);
        snprintf(err, el, "%s: larger than 8 MB", path);
        return -1;
    }
    double *v = NULL;
    int n = 0, cap = 0;
    char line[4096];
    while (fgets(line, sizeof line, f)) {
        double last = 0;
        int have = 0;
        for (char *p = line; *p; ) {
            int start = p == line || strchr(" \t,;\"'", p[-1]);
            int num = isdigit((unsigned char)*p) ||
                      ((*p == '-' || *p == '+' || *p == '.') &&
                       (isdigit((unsigned char)p[1]) || (p[1] == '.' && isdigit((unsigned char)p[2]))));
            if (start && num) {
                char *end;
                double d = strtod(p, &end);
                if (end > p) {
                    if (isfinite(d)) { last = d; have = 1; }
                    p = end;
                    continue;
                }
            }
            p++;
        }
        if (!have) continue;
        if (n == CSV_VALUES) { free(v); fclose(f); snprintf(err, el, "more than %d values", CSV_VALUES); return -1; }
        if (n == cap) {
            cap = cap ? cap * 2 : 4096;
            double *nb = realloc(v, (size_t)cap * sizeof *v);
            if (!nb) { free(v); fclose(f); snprintf(err, el, "out of memory"); return -1; }
            v = nb;
        }
        v[n++] = last;
    }
    fclose(f);
    if (n < 2) { free(v); snprintf(err, el, "%s: fewer than 2 values", path); return -1; }
    *vals = v; *nv = n;
    return 0;
}

/* n values, one period -> ARB_N: linear between the values (periodic) when
 * there are fewer, the average of each stretch when there are more */
static void resample(const double *a, int n, double *out)
{
    for (int i = 0; i < ARB_N; i++) {
        if (n <= ARB_N) {
            double pos = (double)i * n / ARB_N;
            int j = (int)pos;
            double fr = pos - j;
            out[i] = a[j % n] * (1 - fr) + a[(j + 1) % n] * fr;
        } else {
            long lo = (long)i * n / ARB_N, hi = (long)(i + 1) * n / ARB_N;
            if (hi <= lo) hi = lo + 1;
            double s = 0;
            for (long j = lo; j < hi; j++) s += a[j];
            out[i] = s / (double)(hi - lo);
        }
    }
}

/* -1..1 (raw) or min..max -> -ARB_FULL..ARB_FULL; *clipped: values cut at +-1 */
static int to_samples(const double *v, int raw, int16_t *s, int *clipped, char *err, size_t el)
{
    double mn = v[0], mx = v[0];
    for (int i = 1; i < ARB_N; i++) { if (v[i] < mn) mn = v[i]; if (v[i] > mx) mx = v[i]; }
    *clipped = 0;
    if (!raw && mx - mn < 1e-12) { snprintf(err, el, "the wave is flat (all values %g)", mn); return -1; }
    for (int i = 0; i < ARB_N; i++) {
        double u = raw ? v[i] : 2 * (v[i] - mn) / (mx - mn) - 1;
        if (u > 1) { u = 1; (*clipped)++; }
        if (u < -1) { u = -1; (*clipped)++; }
        s[i] = (int16_t)lrint(u * ARB_FULL);
    }
    return 0;
}

/* ------------------------------------------------------------- slot files */
static void slot_path(int n, char *p, size_t pn) { snprintf(p, pn, ARB_DIR "/%d.arb", n); }

/* s -> the slot's bytes: u16 little endian, u = s + 2048 */
static void samples_bytes(const int16_t *s, uint8_t *b)
{
    for (int i = 0; i < ARB_N; i++) {
        uint16_t u = (uint16_t)(s[i] + ARB_ZERO);
        b[2 * i] = (uint8_t)u;
        b[2 * i + 1] = (uint8_t)(u >> 8);
    }
}

static uint32_t samples_crc(const int16_t *s)
{
    uint8_t b[2 * ARB_N];
    samples_bytes(s, b);
    return zcrc32(0, b, sizeof b);
}

/* 0 read, 1 no file, -1 not phoenix's format */
static int slot_read(int n, int16_t *s)
{
    char p[64];
    slot_path(n, p, sizeof p);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? 1 : -1;
    static uint8_t b[ARB_FSIZE + 1];
    ssize_t got = 0, k;
    while (got < (ssize_t)sizeof b && (k = read(fd, b + got, sizeof b - (size_t)got)) > 0) got += k;
    close(fd);
    uint32_t ver = b[4] | b[5] << 8 | b[6] << 16 | (uint32_t)b[7] << 24;
    if (got != ARB_FSIZE || memcmp(b, "arb", 4) || ver != 0x1100) return -1;
    for (int i = 0; i < ARB_N; i++) s[i] = (int16_t)((b[ARB_HDR + 2 * i] | b[ARB_HDR + 2 * i + 1] << 8) - ARB_ZERO);
    return 0;
}

/* what the slot holds, in a few words; 1: what dsomod wrote */
static int slot_describe(int n, char *out, size_t on)
{
    static int16_t s[ARB_N];
    int r = slot_read(n, s);
    if (r > 0) { snprintf(out, on, "no file (never written)"); return 0; }
    if (r < 0) { snprintf(out, on, "file not in phoenix's format"); return 0; }
    conf_t c = {0};
    conf_load(&c, ARB_CONF);
    char k[8];
    snprintf(k, sizeof k, "CRC%d", n);
    const char *crc = conf_get(&c, k, "");
    char mine[16];
    snprintf(mine, sizeof mine, "%08x", (unsigned)samples_crc(s));
    if (!strcmp(crc, mine)) {
        snprintf(k, sizeof k, "SRC%d", n);
        snprintf(out, on, "%s", conf_get(&c, k, "dsomod"));
        return 1;
    }
    snprintf(out, on, "not written by dsomod (phoenix Recall or USB)");
    return 0;
}

/* ------------------------------------------------------------- preview */
static uint16_t map01(double v)
{
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    return (uint16_t)(v * 65535 + 0.5);
}

/* the 4096 samples as 200 columns of min and max, at the top of the wave
 * area, left of where the side menu covers it */
static void preview(int slot, const int16_t *s, const char *l1, const char *l2, uint32_t c2)
{
    ovl_t *o = ovl_map();
    if (!o) return;
    ovl_panel_t *q = ovl_begin(o, OVL_P_ARB);
    uint32_t seq = q->seq;
    memset(q, 0, sizeof *q);
    q->seq = seq;
    ovl_line(q, 0, ovl_col(OC_TITLE), "ARB%d  %.40s", slot, l1);
    if (l2 && *l2) ovl_line(q, 1, c2, "%.46s", l2);
    q->style = OVL_ST_TITLE | OVL_ST_PROP;
    q->x = 300; q->y = 40; q->w = 500; q->h = 440;
    q->box = OVL_BOX_SOLID; q->box_rgb = ovl_col(OC_BOX); q->frame_rgb = ovl_col(OC_FRAME); q->grid_rgb = ovl_col(OC_GRID);
    q->grid_x = 8; q->grid_y = 4;
    q->series[0].rgb = ovl_col(OC_S3);
    int k = 0;
    double last = 0;
    for (int c = 0; c < 200; c++) {
        int a = c * ARB_N / 200, b = (c + 1) * ARB_N / 200, mn = 32767, mx = -32768;
        for (int i = a; i < b; i++) { if (s[i] < mn) mn = s[i]; if (s[i] > mx) mx = s[i]; }
        int first = fabs(last - mn) <= fabs(last - mx) ? mn : mx, second = first == mn ? mx : mn;
        uint16_t x = map01(c / 199.0);
        q->series[0].x[k] = x; q->series[0].y[k++] = map01((ARB_FULL - first) / (2.0 * ARB_FULL));
        q->series[0].x[k] = x; q->series[0].y[k++] = map01((ARB_FULL - second) / (2.0 * ARB_FULL));
        last = second;
    }
    q->series[0].n = (uint16_t)k;
    q->nseries = 1;
    static const char *const L[3] = { "+Amp/2", "0", "-Amp/2" };
    for (int i = 0; i < 3; i++) {
        q->label[i].x = 0; q->label[i].y = map01(i / 2.0); q->label[i].rgb = ovl_col(OC_DIM);
        snprintf(q->label[i].text, sizeof q->label[i].text, "%s", L[i]);
    }
    q->label[3].x = 65535; q->label[3].y = 65535; q->label[3].rgb = ovl_col(OC_DIM);
    snprintf(q->label[3].text, sizeof q->label[3].text, "1 period");
    q->nlabels = 4;
    q->ttl = PREVIEW_S; q->show = 1;
    ovl_end(o, OVL_P_ARB);
}

/* ------------------------------------------------------------- SCPI */
static int ask(const char *cmd, char *out, size_t n)    /* trimmed answer; 0 ok */
{
    char *a = NULL;
    size_t len = 0;
    out[0] = 0;
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 5000);
    if (rc) return rc;
    while (len && (a[len - 1] == '\n' || a[len - 1] == '\r' || a[len - 1] == ' ')) len--;
    if (len >= n) len = n - 1;
    if (a) memcpy(out, a, len);
    out[len] = 0;
    free(a);
    return 0;
}

static int setf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int setf(const char *fmt, ...)
{
    char cmd[128], a[8];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    return ask(cmd, a, sizeof a);
}

/* ------------------------------------------------------------- writing */
typedef struct {                         /* frequency, amplitude, offset to set (capture) */
    int set;
    double f, vpp, mid;
} gen_t;

static void conf_slot(int slot, const char *shape, uint32_t crc, const char *src)
{
    conf_t c = {0};
    conf_load(&c, ARB_CONF);
    char k[8], v[96];
    snprintf(k, sizeof k, "SHAPE%d", slot); conf_set(&c, k, shape);
    snprintf(k, sizeof k, "CRC%d", slot); snprintf(v, sizeof v, "%08x", (unsigned)crc); conf_set(&c, k, v);
    snprintf(v, sizeof v, "%s", src);
    for (char *p = v; *p; p++) if (*p == '\n' || *p == '\r' || *p == '#') *p = ' ';
    snprintf(k, sizeof k, "SRC%d", slot); conf_set(&c, k, v);
    if (conf_int(&c, "SLOT", 1) == slot) conf_set(&c, "SHAPE", shape);
    conf_save(&c, ARB_CONF, "# dsomod arb (Wave Gen > Arb Slot / Arb Shape; docs/AWG.md)\n");
}

/* the Arb Shape item shows the slot's shape again (a request failed) */
static void conf_shape_back(int slot)
{
    conf_t c = {0};
    conf_load(&c, ARB_CONF);
    if (conf_int(&c, "SLOT", 1) != slot) return;
    char k[8];
    snprintf(k, sizeof k, "SHAPE%d", slot);
    char v[24];
    snprintf(v, sizeof v, "%s", conf_get(&c, k, "-"));
    if (!strcmp(conf_get(&c, "SHAPE", "-"), v)) return;
    conf_set(&c, "SHAPE", v);
    conf_save(&c, ARB_CONF, "# dsomod arb (Wave Gen > Arb Slot / Arb Shape; docs/AWG.md)\n");
}

static void fmt_v(char *b, size_t n, double v)
{
    if (fabs(v) < 5e-4) v = 0;                 /* no "-0 mV" */
    if (fabs(v) < 1) snprintf(b, n, "%.0f mV", v * 1000); else snprintf(b, n, "%.3g V", v);
}

/* s into slot: Wave becomes ARBn, the block goes to phoenix, the file it
 * saves is checked; msg: one line for the toast. 0 ok. */
static int slot_write(int slot, const int16_t *s, const char *shape, const char *src,
                      const gen_t *g, int show, char *msg, size_t mn)
{
    char a[64], want[8];
    snprintf(want, sizeof want, "ARB%d", slot);
    char model[32];
    if (model_no_gen(model, sizeof model)) {
        snprintf(msg, mn, "%s: the %s has no signal generator (D models only)", want, model);
        return -1;
    }
    if (bode_busy()) { snprintf(msg, mn, "%s: a Bode sweep is using the generator", want); return -1; }
    int rc = ask("#CAPS", a, sizeof a);
    if (rc) { snprintf(msg, mn, "%s: %s", want, scpi_strerror(rc)); return -1; }
    if (!strstr(a, "arb")) {
        snprintf(msg, mn, "%s: this nograb.so cannot send waveforms (update dsomod)", want);
        return -1;
    }
    if (ask(":DDS:TYPE?", a, sizeof a) || !a[0]) {
        snprintf(msg, mn, "%s: no answer from the generator (:DDS:TYPE?)", want);
        return -1;
    }
    if (strcasecmp(a, want)) {
        setf(":DDS:TYPE %s", want);
        if (ask(":DDS:TYPE?", a, sizeof a) || strcasecmp(a, want)) {
            snprintf(msg, mn, "%s: phoenix did not switch Wave to %s", want, want);
            return -1;
        }
        /* phoenix loads the new Wave into the generator after the command
         * has returned; a block sent while it does so mixed the two loads
         * in the emulator (2 of 3 times): wait for it */
        nap_ms(TYPE_SETTLE_MS);
    }
    static uint8_t b[2 * ARB_N];
    samples_bytes(s, b);
    int fd = scpi_open();
    if (fd < 0) { snprintf(msg, mn, "%s: %s", want, scpi_strerror(fd)); return -1; }
    char *ans = NULL;
    size_t al = 0;
    rc = scpi_ask_block(fd, ":DDS:ARB:DAC16:BIN", b, sizeof b, &ans, &al, 8000);
    close(fd);
    free(ans);
    if (rc) { snprintf(msg, mn, "%s: %s", want, scpi_strerror(rc)); return -1; }

    static int16_t rd[ARB_N];
    int same = 0;
    for (int t = 0; t < 10 && !same; t++) {
        if (t) nap_ms(100);
        same = !slot_read(slot, rd) && !memcmp(rd, s, sizeof rd);
    }
    if (!same) { snprintf(msg, mn, "%s: phoenix did not save the slot (" ARB_DIR ")", want); return -1; }
    uint32_t crc = samples_crc(s);
    conf_slot(slot, shape, crc, src);

    char extra[96] = "";
    if (g && g->set) {
        setf(":DDS:FREQ %.6g", g->f);
        setf(":DDS:AMP %.4g", g->vpp);
        setf(":DDS:OFFSet %.4g", g->mid);
        char f[24], v[24], o[24];
        ask(":DDS:FREQ?", f, sizeof f); ask(":DDS:AMP?", v, sizeof v); ask(":DDS:OFFSet?", o, sizeof o);
        double fv = atof(f), vv = atof(v), ov = atof(o);
        char fs[24], vs[24], os[24];
        if (fv >= 1e3) snprintf(fs, sizeof fs, "%.4g kHz", fv / 1e3); else snprintf(fs, sizeof fs, "%.4g Hz", fv);
        fmt_v(vs, sizeof vs, vv); fmt_v(os, sizeof os, ov);
        snprintf(extra, sizeof extra, ", %.20s %.20spp offset %.20s", fs, vs, os);
    }
    ask(":DDS:SWITch?", a, sizeof a);
    int off = !strcasecmp(a, "OFF") || !strcmp(a, "0");
    snprintf(msg, mn, "%s: %.40s%s%s", want, src, extra, off ? " (output off)" : "");
    if (show) {
        char l2[64];
        snprintf(l2, sizeof l2, "written, Wave = %s%s", want, off ? ", output off" : "");
        preview(slot, s, src, l2, ovl_col(OC_OK));
    }
    return 0;
}

/* ------------------------------------------------------------- capture */
/* Rising crossings of the middle level (max + min) / 2, armed once the
 * signal has been an eighth of its peak-to-peak below it: a sine crosses
 * once a period, and so does a pulse (dsp_est_freq uses the mean and a
 * quarter, which a short pulse never reaches). first/last: the first and
 * last crossing (interpolated sample positions); returns the periods
 * between them, 0 if fewer than two crossings. */
static int mid_crossings(const int8_t *x, int n, int mn, int mx, double *first, double *last)
{
    double mid = (mx + mn) / 2.0, hy = (mx - mn) / 8.0;
    int armed = 0, periods = -1;
    for (int i = 1; i < n; i++) {
        if (x[i] < mid - hy) armed = 1;
        else if (armed && x[i - 1] < mid && x[i] >= mid) {
            double t = i - 1 + (mid - x[i - 1]) / (double)(x[i] - x[i - 1]);
            if (++periods == 0) *first = t;
            *last = t;
            armed = 0;
        }
    }
    return periods > 0 ? periods : 0;
}

/* periods of channel ch (1, 2) from the record, as values (ADC codes) */
static int capture(int ch, int periods, double *out, gen_t *g, char *err, size_t el)
{
    rec_t r;
    if (wave_record(&r, err, el)) return -1;
    const int8_t *x = r.x[ch - 1];
    if (!x) { wave_record_free(&r); snprintf(err, el, "CH%d is off", ch); return -1; }
    int n = r.n, mn = 127, mx = -128, clip = 0;
    for (int i = 0; i < n; i++) {
        if (x[i] < mn) mn = x[i];
        if (x[i] > mx) mx = x[i];
        if (x[i] >= HARM_CLIP || x[i] <= -HARM_CLIP) clip++;
    }
    double first = 0, last = 0, T = 0;
    int np = mx - mn >= 16 ? mid_crossings(x, n, mn, mx, &first, &last) : 0;
    if (np) T = (last - first) / np;
    int rc = -1;
    if (mx - mn < 16) snprintf(err, el, "CH%d under 0.64 div: use a smaller V/div", ch);
    else if (clip) snprintf(err, el, "CH%d is clipped: use a larger V/div", ch);
    else if (!np) snprintf(err, el, "no periodic signal on CH%d (under 2 periods?)", ch);
    else if (T < MIN_SPP) snprintf(err, el, "%.0f samples per period: use a faster time base", T);
    else if (first + periods * T > n - 1) {
        snprintf(err, el, "fewer than %d period%s after a rising edge: slower time base",
                 periods, periods > 1 ? "s" : "");
    } else {
        double vmin = 1e9, vmax = -1e9;
        for (int i = 0; i < ARB_N; i++) {
            double pos = first + i * periods * T / ARB_N;
            int j = (int)pos;
            double fr = pos - j;
            out[i] = x[j] * (1 - fr) + x[j + 1] * fr;
            if (out[i] < vmin) vmin = out[i];
            if (out[i] > vmax) vmax = out[i];
        }
        double vd = r.vdiv[ch - 1] / 25.0;
        g->set = 1;
        g->f = r.fs / T / periods;
        g->vpp = (vmax - vmin) * vd;
        g->mid = ((vmax + vmin) / 2 - r.off[ch - 1]) * vd;
        if (fabs(g->mid) < 5e-4) g->mid = 0;   /* phoenix would show "-0mV" */
        rc = 0;
    }
    wave_record_free(&r);
    return rc;
}

/* ------------------------------------------------------------- requests */
typedef struct { long seq, t; int slot; char src[160]; } req_t;

static int write_kv_file(const char *path, const char *text)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", path, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fputs(text, f);
    if (fclose(f) || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

static int req_read(req_t *r)
{
    memset(r, 0, sizeof *r);
    FILE *f = fopen(ARB_REQ, "r");
    if (!f) return -1;
    char line[200];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "SEQ=", 4)) r->seq = atol(line + 4);
        else if (!strncmp(line, "T=", 2)) r->t = atol(line + 2);
        else if (!strncmp(line, "SLOT=", 5)) r->slot = atoi(line + 5);
        else if (!strncmp(line, "SRC=", 4)) snprintf(r->src, sizeof r->src, "%.159s", line + 4);
    }
    fclose(f);
    return r->slot >= 1 && r->slot <= 4 ? 0 : -1;
}

static long state_done(void)
{
    conf_t c = {0};
    conf_load(&c, ARB_STATE);
    return conf_int(&c, "DONE", 0);
}

static void state_write(long done, const char *last)
{
    char t[300];
    snprintf(t, sizeof t, "# dsomod arb job (arb.c)\nDONE=%ld\nPID=%d\nLAST=%.200s\n", done, (int)getpid(), last);
    write_kv_file(ARB_STATE, t);
}

static int job_alive(void)
{
    int fd = open(ARB_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

static int start_job(void)
{
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "arb", "job", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    return 0;
}

/* a request replaces the one before it (it is written after rest_ms) */
static int request(int slot, const char *src, int rest_ms)
{
    req_t old;
    long seq = req_read(&old) ? 0 : old.seq, done = state_done();
    if (seq < done) seq = done;
    char t[300];
    snprintf(t, sizeof t, "# dsomod arb request (arb.c)\nSEQ=%ld\nT=%ld\nSLOT=%d\nSRC=%.160s\n",
             seq + 1, now_ms() + rest_ms, slot, src);
    if (write_kv_file(ARB_REQ, t)) return -1;
    if (!job_alive() && start_job()) return -1;
    return 0;
}

/* a console or web write lets go of the job's lock: a menu request made
 * meanwhile found the lock taken and its job left it, so start one */
static void unlock_kick(int lk)
{
    close(lk);
    req_t r;
    if (!req_read(&r) && r.seq > state_done() && !job_alive()) start_job();
}

/* the job: one request, from the menu */
static int run_request(const req_t *r, char *msg, size_t mn)
{
    static double v[ARB_N];
    static int16_t s[ARB_N];
    char err[200] = "", src[96];
    const char *shape = "-";
    gen_t g = {0};
    int clipped = 0;
    if (!strncmp(r->src, "shape:", 6)) {
        int k = shape_find(r->src + 6);
        if (k < 0) { snprintf(msg, mn, "ARB%d: unknown shape %.40s", r->slot, r->src + 6); return -1; }
        for (int i = 0; i < ARB_N; i++) v[i] = SHAPES[k].f(i / (double)ARB_N);
        shape = SHAPES[k].key;
        snprintf(src, sizeof src, "%s", SHAPES[k].name);
    } else if (!strncmp(r->src, "capture:", 8)) {
        int ch = atoi(r->src + 8) == 2 ? 2 : 1;
        if (capture(ch, 1, v, &g, err, sizeof err)) { snprintf(msg, mn, "ARB%d: %.150s", r->slot, err); return -1; }
        snprintf(src, sizeof src, "CH%d, 1 period", ch);
    } else if (!strncmp(r->src, "file:", 5)) {
        double *a;
        int n;
        if (csv_read(r->src + 5, &a, &n, err, sizeof err)) { snprintf(msg, mn, "ARB%d: %.150s", r->slot, err); return -1; }
        resample(a, n, v);
        free(a);
        const char *base = strrchr(r->src + 5, '/');
        snprintf(src, sizeof src, "%s, %d values", base ? base + 1 : r->src + 5, n);
    } else {
        snprintf(msg, mn, "ARB%d: unknown request", r->slot);
        return -1;
    }
    if (to_samples(v, 0, s, &clipped, err, sizeof err)) { snprintf(msg, mn, "ARB%d: %.150s", r->slot, err); return -1; }
    return slot_write(r->slot, s, shape, src, &g, 1, msg, mn);
}

static int job(void)
{
    int lk = open(ARB_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) return 0;     /* the job that runs sees the request */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    long done = state_done();
    while (!g_term) {
        req_t r;
        if (req_read(&r) || r.seq <= done) {
            /* nothing to do: let go of the lock, then look once more, so a
             * request written meanwhile is seen here or by a new job */
            flock(lk, LOCK_UN);
            if (req_read(&r) || r.seq <= done || flock(lk, LOCK_EX | LOCK_NB)) break;
            continue;
        }
        long wait = r.t - now_ms();
        if (wait > 0) { nap_ms(wait > 200 ? 200 : wait); continue; }   /* (it may be replaced) */
        done = r.seq;
        state_write(done, "writing");
        char msg[200];
        if (!strcmp(r.src, "none")) snprintf(msg, sizeof msg, "ARB%d: cancelled", r.slot);
        else if (run_request(&r, msg, sizeof msg)) { conf_shape_back(r.slot); toast_post(msg); }
        else toast_post(msg);
        state_write(done, msg);
    }
    close(lk);
    return 0;
}

/* ------------------------------------------------------------- menu */
static int conf_slot_now(void)
{
    conf_t c = {0};
    conf_load(&c, ARB_CONF);
    long s = conf_int(&c, "SLOT", 1);
    return s >= 1 && s <= 4 ? (int)s : 1;
}

static int conf_put(const char *k1, const char *v1, const char *k2, const char *v2)
{
    conf_t c = {0};
    conf_load(&c, ARB_CONF);
    conf_set(&c, k1, v1);
    if (k2) conf_set(&c, k2, v2);
    return conf_save(&c, ARB_CONF, "# dsomod arb (Wave Gen > Arb Slot / Arb Shape; docs/AWG.md)\n");
}

/* the Wave Gen items; they return at once and use no SCPI (the job does) */
int arb_native(const char *what, const char *v)
{
    int slot = conf_slot_now();
    char d[96];
    if (!strcmp(what, "slot")) {
        int n = v && v[0] >= '1' && v[0] <= '4' && !v[1] ? v[0] - '0' : 0;
        if (!n) { puts("usage: dsomod native arb-slot 1-4"); return 2; }
        conf_t c = {0};
        conf_load(&c, ARB_CONF);
        char k[8], sh[24];
        snprintf(k, sizeof k, "SHAPE%d", n);
        /* the shape item shows the slot's shape only while the file is still
         * what dsomod wrote */
        int mine = slot_describe(n, d, sizeof d);
        snprintf(sh, sizeof sh, "%s", mine ? conf_get(&c, k, "-") : "-");
        if (conf_put("SLOT", v, "SHAPE", sh)) { puts("Arb: cannot save " ARB_CONF); return 1; }
        printf("ARB%d: %s\n", n, d);
        return 0;
    }
    if (!strcmp(what, "shape")) {
        if (!v || (strcmp(v, "-") && shape_find(v) < 0)) { puts("usage: dsomod native arb-shape -|SHAPE"); return 2; }
        int k = strcmp(v, "-") ? shape_find(v) : -1;
        if (conf_put("SHAPE", k < 0 ? "-" : SHAPES[k].key, NULL, NULL)) { puts("Arb: cannot save " ARB_CONF); return 1; }
        if (k < 0) {
            req_t r;
            if (!req_read(&r) && r.seq > state_done() && r.slot == slot) request(slot, "none", 0);
            printf("ARB%d left as it is\n", slot);
            return 0;
        }
        char src[48];
        snprintf(src, sizeof src, "shape:%s", SHAPES[k].key);
        if (!scpi_available()) { conf_shape_back(slot); puts("Arb: phoenix's SCPI hook is not running"); return 1; }
        if (request(slot, src, REST_MS)) { conf_shape_back(slot); puts("Arb: cannot start"); return 1; }
        printf("ARB%d: %s ...\n", slot, SHAPES[k].name);
        return 0;
    }
    if (!strcmp(what, "capture")) {
        if (!scpi_available()) { puts("Arb: phoenix's SCPI hook is not running"); return 1; }
        if (request(slot, "capture:1", 0)) { puts("Arb: cannot start"); return 1; }
        conf_put("SHAPE", "-", NULL, NULL);
        printf("ARB%d: one period of CH1 ...\n", slot);
        return 0;
    }
    if (!strcmp(what, "usb")) {
        char p[64], src[80];
        snprintf(p, sizeof p, USB_ROOT "/arb%d.csv", slot);
        if (!usb_mounted()) { puts("Arb: no USB stick"); return 1; }
        if (!file_exists(p)) { printf("ARB%d: no arb%d.csv on the USB stick\n", slot, slot); return 1; }
        if (!scpi_available()) { puts("Arb: phoenix's SCPI hook is not running"); return 1; }
        snprintf(src, sizeof src, "file:%s", p);
        if (request(slot, src, 0)) { puts("Arb: cannot start"); return 1; }
        conf_put("SHAPE", "-", NULL, NULL);
        printf("ARB%d: reading arb%d.csv ...\n", slot, slot);
        return 0;
    }
    puts("usage: dsomod native arb-slot N | arb-shape S | arb-capture | arb-usb");
    return 2;
}

/* ------------------------------------------------------------- web
 * web.c's /api/arb (the page's Arb tab). A slot travels as phoenix keeps
 * it: 4096 u16 little endian, u = 0..4095, 2048 = 0 V. Shapes and formulas
 * are made here, so they come out as from the menu and the console. */
int arb_shape_at(int i, const char **key, const char **name, const char **what)
{
    if (i < 0 || i >= NSHAPES) return 0;
    *key = SHAPES[i].key; *name = SHAPES[i].name; *what = SHAPES[i].what;
    return 1;
}

int arb_menu_slot(void) { return conf_slot_now(); }
int arb_busy(void) { return job_alive(); }

/* 0: the slot's bytes in b (when b), 1 no file, -1 not phoenix's format;
 * desc/mine as slot_describe (when desc) */
int arb_slot_get(int n, uint8_t *b, char *desc, size_t dn, int *mine)
{
    static int16_t s[ARB_N];
    int r = slot_read(n, s);
    if (!r && b) samples_bytes(s, b);
    if (desc) {
        int m = slot_describe(n, desc, dn);
        if (mine) *mine = m;
    }
    return r;
}

/* a shape (key or name) or else a formula of x into b: min..max scaled to
 * the full range, or raw (-1..1 as it is, *clipped values cut). 0 ok */
int arb_render(const char *shape, const char *expr, int raw, uint8_t *b, int *clipped,
               char *err, size_t el)
{
    static double v[ARB_N];
    static int16_t s[ARB_N];
    if (shape) {
        int k = shape_find(shape);
        if (k < 0) { snprintf(err, el, "unknown shape %.40s", shape); return -1; }
        for (int i = 0; i < ARB_N; i++) v[i] = SHAPES[k].f(i / (double)ARB_N);
    } else if (formula(expr ? expr : "", v, err, el)) return -1;
    int cl = 0;
    if (to_samples(v, raw, s, &cl, err, el)) return -1;
    if (clipped) *clipped = cl;
    samples_bytes(s, b);
    return 0;
}

/* b (the 8192 bytes of a slot) into ARBn, as the console writes: 0 written,
 * 1 another write holds the lock, 2 a sample above 4095, -1 failed. msg:
 * one line for the page */
int arb_put(int slot, const uint8_t *b, const char *name, char *msg, size_t mn)
{
    static int16_t s[ARB_N];
    for (int i = 0; i < ARB_N; i++) {
        unsigned u = b[2 * i] | (unsigned)b[2 * i + 1] << 8;
        if (u > 4095) { snprintf(msg, mn, "sample %d is %u: a slot holds 0..4095", i, u); return 2; }
        s[i] = (int16_t)((int)u - ARB_ZERO);
    }
    int lk = open(ARB_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (lk >= 0) close(lk);
        snprintf(msg, mn, "ARB%d: another write is running (the menu or the console); try again", slot);
        return 1;
    }
    if (!scpi_available()) {
        unlock_kick(lk);
        snprintf(msg, mn, "ARB%d: phoenix's SCPI hook is not running", slot);
        return -1;
    }
    char src[80];
    snprintf(src, sizeof src, "web: %.60s", name && *name ? name : "editor");
    for (char *p = src; *p; p++) if ((unsigned char)*p < 0x20 || *p == 0x7f) *p = ' ';
    int rc = slot_write(slot, s, "-", src, NULL, 1, msg, mn);
    unlock_kick(lk);
    return rc ? -1 : 0;
}

/* ------------------------------------------------------------- console */
static int slot_arg(const char *s)
{
    return s && s[0] >= '1' && s[0] <= '4' && !s[1] ? s[0] - '0' : 0;
}

static int status(void)
{
    conf_t c = {0};
    conf_load(&c, ARB_CONF);
    for (int n = 1; n <= 4; n++) {
        char d[96];
        slot_describe(n, d, sizeof d);
        printf("ARB%d: %s\n", n, d);
    }
    printf("menu: Arb Slot ARB%d, Arb Shape %s\n", conf_slot_now(), conf_get(&c, "SHAPE", "-"));
    conf_t s = {0};
    if (!conf_load(&s, ARB_STATE)) printf("last menu request: %s%s\n", conf_get(&s, "LAST", "-"),
                                          job_alive() ? " (job running)" : "");
    return 0;
}

static int export_slot(int n, const char *path)
{
    static int16_t s[ARB_N];
    int r = slot_read(n, s);
    if (r) { fprintf(stderr, "arb: ARB%d: %s\n", n, r > 0 ? "no file" : "not in phoenix's format"); return 1; }
    size_t l = strlen(path);
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "arb: %s: %s\n", path, strerror(errno)); return 1; }
    if (l > 4 && !strcasecmp(path + l - 4, ".arb")) {
        uint8_t h[ARB_HDR] = { 'a', 'r', 'b', 0, 0x00, 0x11, 0, 0 };
        static uint8_t b[2 * ARB_N];
        samples_bytes(s, b);
        fwrite(h, 1, sizeof h, f);
        fwrite(b, 1, sizeof b, f);
    } else {
        for (int i = 0; i < ARB_N; i++) fprintf(f, "%.5f\n", s[i] / (double)ARB_FULL);
    }
    if (fclose(f)) { fprintf(stderr, "arb: %s: write failed\n", path); return 1; }
    sync();
    printf("ARB%d -> %s\n", n, path);
    return 0;
}

static void usage(void)
{
    fprintf(stderr,
        "usage: dsomod arb status | shapes\n"
        "       dsomod arb write N SHAPE|-e EXPR|-f FILE [-r] [-q]\n"
        "       dsomod arb capture N [-c 1|2] [-p PERIODS] [-q]\n"
        "       dsomod arb export N FILE.csv|FILE.arb\n"
        "       dsomod arb show [N]\n");
}

/* write and capture from the console: in the foreground, with the job's lock */
static int console_write(int argc, char **argv, int cap)
{
    int slot = slot_arg(argc > 2 ? argv[2] : NULL);
    if (!slot) { usage(); return 2; }
    const char *shape_arg = NULL, *expr = NULL, *file = NULL;
    int raw = 0, quiet = 0, ch = 1, periods = 1;
    for (int i = 3; i < argc; i++) {
        if (!cap && !strcmp(argv[i], "-r")) raw = 1;
        else if (!strcmp(argv[i], "-q")) quiet = 1;
        else if (!cap && !strcmp(argv[i], "-e") && i + 1 < argc) expr = argv[++i];
        else if (!cap && !strcmp(argv[i], "-f") && i + 1 < argc) file = argv[++i];
        else if (cap && !strcmp(argv[i], "-c") && i + 1 < argc) ch = atoi(argv[++i]);
        else if (cap && !strcmp(argv[i], "-p") && i + 1 < argc) periods = atoi(argv[++i]);
        else if (!cap && !shape_arg && argv[i][0] != '-') shape_arg = argv[i];
        else { fprintf(stderr, "arb: unknown %s\n", argv[i]); return 2; }
    }
    if (cap && ((ch != 1 && ch != 2) || periods < 1 || periods > 100)) {
        fprintf(stderr, "arb capture: -c 1|2, -p 1-100\n");
        return 2;
    }
    if (!cap && (!!shape_arg + !!expr + !!file) != 1) { usage(); return 2; }

    int lk = open(ARB_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (lk >= 0) close(lk);
        fprintf(stderr, "arb: another write is running (the menu, the web page); try again\n");
        return 1;
    }
    static double v[ARB_N];
    static int16_t s[ARB_N];
    char err[200] = "", src[96], msg[200];
    const char *shape = "-";
    gen_t g = {0};
    int rc = 1, clipped = 0;
    if (cap) {
        if (capture(ch, periods, v, &g, err, sizeof err)) goto fail;
        snprintf(src, sizeof src, "CH%d, %d period%s", ch, periods, periods > 1 ? "s" : "");
    } else if (shape_arg) {
        int k = shape_find(shape_arg);
        if (k < 0) { snprintf(err, sizeof err, "unknown shape %s (dsomod arb shapes)", shape_arg); goto fail; }
        for (int i = 0; i < ARB_N; i++) v[i] = SHAPES[k].f(i / (double)ARB_N);
        shape = SHAPES[k].key;
        snprintf(src, sizeof src, "%s", SHAPES[k].name);
    } else if (expr) {
        if (formula(expr, v, err, sizeof err)) goto fail;
        snprintf(src, sizeof src, "formula %.80s", expr);
    } else {
        double *a;
        int n;
        if (csv_read(file, &a, &n, err, sizeof err)) goto fail;
        resample(a, n, v);
        free(a);
        const char *base = strrchr(file, '/');
        snprintf(src, sizeof src, "%.60s, %d values", base ? base + 1 : file, n);
    }
    if (to_samples(v, raw, s, &clipped, err, sizeof err)) goto fail;
    if (clipped) fprintf(stderr, "arb: %d values outside -1..1 were cut\n", clipped);
    rc = slot_write(slot, s, shape, src, &g, !quiet, msg, sizeof msg) ? 1 : 0;
    puts(msg);
    unlock_kick(lk);
    return rc;
fail:
    fprintf(stderr, "arb: %s\n", err);
    unlock_kick(lk);
    return 1;
}

int cmd_arb(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "status")) return status();
    if (!strcmp(c, "shapes")) {
        for (int i = 0; i < NSHAPES; i++) printf("%-10s %-10s %s\n", SHAPES[i].key, SHAPES[i].name, SHAPES[i].what);
        return 0;
    }
    if (!strcmp(c, "write")) return console_write(argc, argv, 0);
    if (!strcmp(c, "capture")) return console_write(argc, argv, 1);
    if (!strcmp(c, "job")) return job();
    if (!strcmp(c, "export")) {
        int n = slot_arg(argc > 2 ? argv[2] : NULL);
        if (!n || argc < 4) { usage(); return 2; }
        return export_slot(n, argv[3]);
    }
    if (!strcmp(c, "show")) {
        int n = argc > 2 ? slot_arg(argv[2]) : conf_slot_now();
        if (!n) { usage(); return 2; }
        static int16_t s[ARB_N];
        int r = slot_read(n, s);
        if (r) { fprintf(stderr, "arb: ARB%d: %s\n", n, r > 0 ? "no file" : "not in phoenix's format"); return 1; }
        char d[96];
        slot_describe(n, d, sizeof d);
        preview(n, s, d, "the slot's file", ovl_col(OC_AXIS));
        printf("ARB%d: %s; shown for %d s\n", n, d, PREVIEW_S);
        return 0;
    }
    usage();
    return 2;
}
