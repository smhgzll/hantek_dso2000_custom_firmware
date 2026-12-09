/* spec_scpi.c - the spectrum analyzer's SCPI commands and the web page's
 * JSON (docs/SPECTRUM_SCPI.md).
 *
 * scpi_call() hands every command here first (next to plugin_scpi), so
 * port 5025, the web page's SCPI box and "dsomod scpi" all know them.
 * phoenix has no :SPECtrum subsystem: what starts with :SPEC is answered
 * here and never reaches phoenix.
 *
 *   :SPECtrum:MODE OFF|CH1|CH2|BOTH          (MODE? too)
 *   :SPECtrum:<KEY> <value> | :SPECtrum:<KEY>?   any key of "dsomod spectrum keys"
 *   :SPECtrum:FREQuency:CENTer|SPAN|STARt|STOP, :BANDwidth:RESolution|VIDeo,
 *   :DISPlay:REFerence|SCALe, :TRACe<n>:MODE, :MARKer<n>:MODE|X   aliases
 *   :SPECtrum:MARKer<n>:Y?                  the marker's level (display unit)
 *   :SPECtrum:MARKer<n>:PEAK                 marker n to the highest peak
 *   :SPECtrum:DO <action>[,<argument>]       what "dsomod spectrum do" does
 *   :SPECtrum:RESult? [<KEY>]                the job's results (all: KEY=VALUE;...)
 *   :SPECtrum:TRACe<n>:DATA?                 trace n's levels, comma separated
 *   :SPECtrum:STATe?                         1 while the job runs
 *   :SPECtrum:KEYS?                          the keys
 *   :SPECtrum:ERRor?                         the last error ("0,No error" when none)
 *
 * A command that cannot be done leaves its reason for :SPECtrum:ERRor?.
 * Commands only write the state file or the command file and poke the job
 * (like the menu items): they never wait for an acquisition.
 */
#include "spec.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define SPEC_ERRFILE "/tmp/dsomod-spec.scpierr"

static void set_err(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void set_err(const char *fmt, ...)
{
    char b[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    FILE *f = fopen(SPEC_ERRFILE, "w");
    if (f) { fprintf(f, "%s\n", b); fclose(f); }
}

/* an answer: malloc'd with room for the caller's newline and NUL */
static int answer(char **ans, size_t *an, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static int answer(char **ans, size_t *an, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) return 1;
    char *b = malloc((size_t)n + 2);
    if (!b) return 1;
    va_start(ap, fmt);
    vsnprintf(b, (size_t)n + 1, fmt, ap);
    va_end(ap);
    *ans = b;
    *an = (size_t)n;
    return 1;
}

/* SCPI's short and long forms: "FREQuency" matches FREQ and FREQUENCY */
static int kw(const char *w, size_t n, const char *form)
{
    size_t shortn = 0;
    while (form[shortn] && isupper((unsigned char)form[shortn])) shortn++;
    size_t longn = strlen(form);
    if (n != shortn && n != longn) return 0;
    return !strncasecmp(w, form, n);
}

/* the last line KEY=... of SPEC_LAST */
static int last_get(const char *key, char *out, size_t n)
{
    FILE *f = fopen(SPEC_LAST, "r");
    if (!f) return -1;
    char line[256];
    size_t kl = strlen(key);
    int found = -1;
    while (fgets(line, sizeof line, f))
        if (!strncasecmp(line, key, kl) && line[kl] == '=') {
            line[strcspn(line, "\r\n")] = 0;
            snprintf(out, n, "%s", line + kl + 1);
            found = 0;
        }
    fclose(f);
    return found;
}

static char *last_all(size_t *len)
{
    FILE *f = fopen(SPEC_LAST, "r");
    if (!f) return NULL;
    size_t cap = 4096, n = 0;
    char *b = malloc(cap);
    char line[256];
    while (b && fgets(line, sizeof line, f)) {
        if (line[0] == '#' || !strncmp(line, "PID=", 4)) continue;
        line[strcspn(line, "\r\n")] = 0;
        size_t l = strlen(line);
        if (n + l + 3 > cap) {
            char *nb = realloc(b, cap * 2);
            if (!nb) break;
            b = nb; cap *= 2;
        }
        if (n) b[n++] = ';';
        memcpy(b + n, line, l);
        n += l;
    }
    fclose(f);
    if (b) b[n] = 0;
    *len = n;
    return b;
}

/* trace k (0-based among those the trace file holds: the traces that are
 * on in order, then reference and limits) as text */
static char *trace_text(int t, size_t *len, char *err, size_t el)
{
    FILE *f = fopen(SPEC_TRACE, "rb");
    if (!f) { snprintf(err, el, "no trace (the spectrum is off)"); return NULL; }
    uint8_t h[64];
    if (fread(h, 1, sizeof h, f) != sizeof h || memcmp(h, "DSPT", 4)) {
        fclose(f); snprintf(err, el, "bad trace file"); return NULL;
    }
    uint32_t np = h[8] | h[9] << 8 | h[10] << 16 | (uint32_t)h[11] << 24;
    uint32_t fl = h[12] | h[13] << 8 | h[14] << 16 | (uint32_t)h[15] << 24;
    if (np > SPEC_NPTS || !(fl & (1u << t))) { fclose(f); snprintf(err, el, "trace %d is off", t + 1); return NULL; }
    int idx = 0;
    for (int k = 0; k < t; k++) idx += (fl >> k) & 1;
    fseek(f, 64 + (long)idx * np * 4, SEEK_SET);
    float v[SPEC_NPTS];
    if (fread(v, 4, np, f) != np) { fclose(f); snprintf(err, el, "short trace file"); return NULL; }
    fclose(f);
    char *b = malloc((size_t)np * 12 + 4);
    if (!b) return NULL;
    size_t n = 0;
    for (uint32_t i = 0; i < np; i++) n += (size_t)sprintf(b + n, "%s%.2f", i ? "," : "", isfinite(v[i]) ? v[i] : -999.0);
    *len = n;
    return b;
}

static int post(const char *key, const char *val)
{
    char msg[128];
    if (spec_post(key, val, msg, sizeof msg)) { set_err("%s", msg[0] ? msg : "cannot set"); return -1; }
    return 0;
}

static int act(const char *line)
{
    char msg[128];
    if (spec_post("do", line, msg, sizeof msg)) { set_err("%s", msg); return -1; }
    return 0;
}

/* ":SPECtrum:..." -> 1 (and an answer for a query); 0 for anything else */
int spec_scpi(const char *cmd, size_t len, char **ans, size_t *an)
{
    *ans = NULL; *an = 0;
    char c[300];
    if (len >= sizeof c) return 0;
    memcpy(c, cmd, len);
    c[len] = 0;
    char *s = c;
    while (*s == ' ') s++;
    if (*s == ':') s++;
    size_t hl = strcspn(s, ": ?");
    if (!kw(s, hl, "SPECtrum")) return 0;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == ';')) *--e = 0;
    s += hl;
    int q = 0;
    /* the header (words up to a space) and the argument */
    char *arg = strchr(s, ' ');
    if (arg) { *arg++ = 0; while (*arg == ' ') arg++; } else arg = s + strlen(s);
    size_t L = strlen(s);
    if (L && s[L - 1] == '?') { q = 1; s[--L] = 0; }
    if (*arg == '"') { arg++; char *z = strchr(arg, '"'); if (z) *z = 0; }
    if (!feature_on("SPECTRUM")) {
        if (q) return answer(ans, an, "ERR the SPECTRUM feature is off (dsomod feature on SPECTRUM)");
        set_err("the SPECTRUM feature is off");
        return 1;
    }
    /* words of the header */
    char *w[4];
    size_t wn[4];
    int nw = 0;
    for (char *p = s; *p == ':' && nw < 4;) {
        p++;
        w[nw] = p;
        wn[nw] = strcspn(p, ":");
        p += wn[nw];
        nw++;
    }
    if (!nw) {
        if (q) return answer(ans, an, "%d", spec_busy());
        set_err("no command");
        return 1;
    }
    /* a numeric suffix: TRACe2, MARKer3 */
    int num = 1, had_num = 0;
    char w0[32];
    snprintf(w0, sizeof w0, "%.*s", (int)wn[0], w[0]);
    size_t b0 = strlen(w0);
    while (b0 && isdigit((unsigned char)w0[b0 - 1])) b0--;
    if (w0[b0] && b0) { num = atoi(w0 + b0); w0[b0] = 0; had_num = 1; }
    size_t l0 = strlen(w0);
    char key[24] = "", val[96];
    char err[128];

    if (nw == 1 && kw(w0, l0, "STATe") && q) return answer(ans, an, "%d", spec_busy());
    if (nw == 1 && kw(w0, l0, "ERRor") && q) {
        char b[160] = "";
        if (read_file(SPEC_ERRFILE, b, sizeof b) > 0) {
            b[strcspn(b, "\n")] = 0;
            unlink(SPEC_ERRFILE);
            return answer(ans, an, "-200,\"%s\"", b);
        }
        return answer(ans, an, "0,\"No error\"");
    }
    if (nw == 1 && kw(w0, l0, "KEYS") && q) {
        const char **names;
        int n = spec_keys(&names);
        size_t tot = 0;
        for (int i = 0; i < n; i++) tot += strlen(names[i]) + 1;
        char *b = malloc(tot + 2);
        if (!b) return 1;
        size_t k = 0;
        for (int i = 0; i < n; i++) k += (size_t)sprintf(b + k, "%s%s", i ? "," : "", names[i]);
        *ans = b; *an = k;
        return 1;
    }
    if (nw == 1 && kw(w0, l0, "DO")) {
        char line[128];
        snprintf(line, sizeof line, "%s", arg);
        char *comma = strchr(line, ',');
        if (comma) *comma = ' ';
        if (!line[0]) set_err("DO: an action");
        else act(line);
        return q ? answer(ans, an, "%d", spec_busy()) : 1;
    }
    if (nw == 1 && kw(w0, l0, "RESult") && q) {
        if (*arg) {
            char v[200];
            if (last_get(arg, v, sizeof v)) return answer(ans, an, "ERR no result %s", arg);
            return answer(ans, an, "%s", v);
        }
        size_t n = 0;
        char *b = last_all(&n);
        if (!b) return answer(ans, an, "ERR no results (the spectrum is off)");
        *ans = b; *an = n;
        return 1;
    }
    if (kw(w0, l0, "TRACe") && nw == 2 && !strncasecmp(w[1], "DATA", 4) && q) {
        if (num < 1 || num > SPEC_TRACES) return answer(ans, an, "ERR trace 1..4");
        size_t n;
        char *b = trace_text(num - 1, &n, err, sizeof err);
        if (!b) return answer(ans, an, "ERR %s", err);
        *ans = b; *an = n;
        return 1;
    }
    if (kw(w0, l0, "MARKer") && nw == 2) {
        if (num < 1 || num > SPEC_MARKERS) { if (q) return answer(ans, an, "ERR marker 1..8"); set_err("marker 1..8"); return 1; }
        size_t l1 = wn[1];
        if (kw(w[1], l1, "Y") && q) {
            char k[8], v[64];
            snprintf(k, sizeof k, "MK%d", num);
            if (last_get(k, v, sizeof v)) return answer(ans, an, "ERR marker %d is off", num);
            char *cm = strchr(v, ',');
            return answer(ans, an, "%s", cm ? cm + 1 : v);
        }
        if (kw(w[1], l1, "PEAK") && !q) {
            char nb[8];
            snprintf(nb, sizeof nb, "%d", num);
            if (!post("MKR", nb)) act("peak");
            return 1;
        }
        if (kw(w[1], l1, "X")) snprintf(key, sizeof key, "MK%d_F", num);
        else if (kw(w[1], l1, "MODE") || kw(w[1], l1, "STATe")) snprintf(key, sizeof key, "MK%d_MODE", num);
        else if (kw(w[1], l1, "TRACe")) snprintf(key, sizeof key, "MK%d_TRACE", num);
        else if (kw(w[1], l1, "REFerence")) snprintf(key, sizeof key, "MK%d_REF", num);
    } else if (kw(w0, l0, "TRACe") && nw == 2 && (kw(w[1], wn[1], "MODE") || kw(w[1], wn[1], "TYPE"))) {
        snprintf(key, sizeof key, "TRACE%d", num);
    } else if (nw == 2 && kw(w0, l0, "FREQuency")) {
        size_t l1 = wn[1];
        if (kw(w[1], l1, "CENTer")) snprintf(key, sizeof key, "CENTER");
        else if (kw(w[1], l1, "SPAN")) snprintf(key, sizeof key, "SPAN");
        else if (kw(w[1], l1, "STARt") || kw(w[1], l1, "STOP")) {
            /* start and stop: the centre and the span keep the other edge */
            spec_set_t st;
            spec_defaults(&st);
            if (spec_load(&st, SPEC_STATE)) spec_load(&st, SPEC_CONF);
            double lo = st.center - st.span / 2, hi = st.center + st.span / 2;
            int start = kw(w[1], l1, "STARt");
            if (q) return answer(ans, an, "%.10g", start ? lo : hi);
            char *z;
            double v = strtod(arg, &z);
            if (z == arg || !isfinite(v)) { set_err("FREQuency: a number"); return 1; }
            if (start) lo = v; else hi = v;
            if (hi <= lo || lo < 0) { set_err("start must be below stop"); return 1; }
            char b1[32], b2[32];
            snprintf(b1, sizeof b1, "%.10g", (lo + hi) / 2);
            snprintf(b2, sizeof b2, "%.10g", hi - lo);
            if (!post("SPAN", b2)) post("CENTER", b1);
            return 1;
        }
    } else if (nw == 2 && (kw(w0, l0, "BANDwidth") || kw(w0, l0, "BWIDth"))) {
        if (kw(w[1], wn[1], "RESolution")) snprintf(key, sizeof key, "RBW");
        else if (kw(w[1], wn[1], "VIDeo")) snprintf(key, sizeof key, "VBW");
    } else if (nw == 2 && kw(w0, l0, "DISPlay")) {
        if (kw(w[1], wn[1], "REFerence") || kw(w[1], wn[1], "RLEVel")) snprintf(key, sizeof key, "REF");
        else if (kw(w[1], wn[1], "SCALe") || kw(w[1], wn[1], "PDIVision")) snprintf(key, sizeof key, "DBDIV");
        else if (kw(w[1], wn[1], "VIEW")) snprintf(key, sizeof key, "VIEW");
    } else if (nw == 1) {
        static const struct { const char *form, *key; } AL[] = {
            { "APPlication", "APP" }, { "WINDow", "WIN" }, { "DETector", "DET" }, { "AVERage", "AVG" },
            { "SOURce", "SRC" }, { "MEASure", "MEAS" }, { "UNIT", "UNIT" }, { "VIEW", "VIEW" }, { "MODE", "MODE" },
            { "PROFile", "PROFILE" }, { "REFLevel", "REF" },
        };
        for (unsigned i = 0; i < sizeof AL / sizeof *AL && !key[0]; i++)
            if (kw(w0, l0, AL[i].form)) snprintf(key, sizeof key, "%s", AL[i].key);
        if (!key[0]) snprintf(key, sizeof key, "%s", w0);   /* any key by its name */
        if (had_num) {
            /* TRACE2, MK3_F and the like: the word as it came */
            snprintf(key, sizeof key, "%.*s", (int)wn[0], w[0]);
        }
    }
    if (!key[0]) {
        if (q) return answer(ans, an, "ERR unknown spectrum command");
        set_err("unknown spectrum command");
        return 1;
    }
    if (q) {
        spec_set_t st;
        spec_defaults(&st);
        if (spec_load(&st, SPEC_STATE)) spec_load(&st, SPEC_CONF);
        if (spec_get_key(&st, key, val, sizeof val)) return answer(ans, an, "ERR no setting %s", key);
        /* names in capitals, like SCPI */
        for (char *p = val; *p; p++) *p = (char)toupper((unsigned char)*p);
        if (!strcasecmp(key, "CALNAME") || !strcasecmp(key, "FILE")) spec_get_key(&st, key, val, sizeof val);
        return answer(ans, an, "%s", val);
    }
    if (!*arg) { set_err("%s: a value", key); return 1; }
    post(key, arg);
    return 1;
}

/* ------------------------------------------------------------- web JSON */
static void jstr(char **b, size_t *n, size_t *cap, const char *s);

static void put(char **b, size_t *n, size_t *cap, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void put(char **b, size_t *n, size_t *cap, const char *fmt, ...)
{
    if (!*b) return;
    va_list ap;
    for (;;) {
        va_start(ap, fmt);
        int k = vsnprintf(*b + *n, *cap - *n, fmt, ap);
        va_end(ap);
        if (k < 0) return;
        if (*n + (size_t)k < *cap) { *n += (size_t)k; return; }
        char *nb = realloc(*b, *cap * 2 + (size_t)k);
        if (!nb) { free(*b); *b = NULL; return; }
        *b = nb;
        *cap = *cap * 2 + (size_t)k;
    }
}

static void jstr(char **b, size_t *n, size_t *cap, const char *s)
{
    put(b, n, cap, "\"");
    for (; *s && *b; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') put(b, n, cap, "\\%c", ch);
        else if (ch < 0x20) put(b, n, cap, "\\u%04x", ch);
        else put(b, n, cap, "%c", ch);
    }
    put(b, n, cap, "\"");
}

/* GET /api/spec: {"feature":1,"busy":1,"settings":{KEY:"value",...},
 * "keys":[{"key":..,"type":"i|d|n|s","lo":..,"hi":..,"names":[..]}],
 * "last":{KEY:"value",...}} */
char *spec_json(void)
{
    size_t cap = 16384, n = 0;
    char *b = malloc(cap);
    if (!b) return NULL;
    b[0] = 0;
    spec_set_t st;
    spec_defaults(&st);
    if (spec_load(&st, SPEC_STATE)) spec_load(&st, SPEC_CONF);
    put(&b, &n, &cap, "{\"feature\":%d,\"busy\":%d,\"settings\":{", feature_on("SPECTRUM"), spec_busy());
    const char **names;
    int nk = spec_keys(&names);
    for (int i = 0; i < nk; i++) {
        char v[96];
        spec_get_key(&st, names[i], v, sizeof v);
        put(&b, &n, &cap, "%s\"%s\":", i ? "," : "", names[i]);
        jstr(&b, &n, &cap, v);
    }
    put(&b, &n, &cap, "},\"keys\":[");
    for (int i = 0; i < nk; i++) {
        const char *k;
        char ty;
        double lo, hi;
        const char *const *nm;
        int nn;
        spec_key_meta(i, &k, &ty, &lo, &hi, &nm, &nn);
        put(&b, &n, &cap, "%s{\"key\":\"%s\",\"type\":\"%c\"", i ? "," : "", k, ty);
        if (ty == 'n') {
            put(&b, &n, &cap, ",\"names\":[");
            for (int j = 0; j < nn; j++) { put(&b, &n, &cap, "%s", j ? "," : ""); jstr(&b, &n, &cap, nm[j]); }
            put(&b, &n, &cap, "]");
        } else if (ty != 's') put(&b, &n, &cap, ",\"lo\":%.10g,\"hi\":%.10g", lo, hi);
        put(&b, &n, &cap, "}");
    }
    put(&b, &n, &cap, "],\"last\":{");
    FILE *f = fopen(SPEC_LAST, "r");
    int first = 1;
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (line[0] == '#' || !strncmp(line, "PID=", 4)) continue;
            line[strcspn(line, "\r\n")] = 0;
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            put(&b, &n, &cap, "%s", first ? "" : ",");
            jstr(&b, &n, &cap, line);
            put(&b, &n, &cap, ":");
            jstr(&b, &n, &cap, eq + 1);
            first = 0;
        }
        fclose(f);
    }
    put(&b, &n, &cap, "}}");
    return b;
}
