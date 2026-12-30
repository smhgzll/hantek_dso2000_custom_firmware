/* theme.c - "dsomod theme": pick, check, import and export display themes.
 *
 * The themes themselves are applied inside phoenix by nograb.so (ptheme.c);
 * this only writes /etc/dsomod/theme.conf and the theme files, and restarts
 * phoenix when the theme changes (a theme's pictures and widget colours are
 * read when phoenix starts). WAVE, GRID, PERF and PACE change live.
 * Format: docs/THEME_SPECIFICATION.md. */
#include "dsomod.h"
#include "theme.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* the themes of the 60-dsomod mod, in the order of the Display menu item */
static const char *const ORDER[] = {
    "stock", "neon-lab", "ocean-blue", "candy-scope", "retro-crt", "amber-classic", "amber-phosphor",
    "daylight", "spectrum-hd", "stacked-lanes", "custom",
};
#define N_ORDER ((int)(sizeof ORDER / sizeof ORDER[0]))
#define MAX_THEMES 40

typedef struct {
    char id[32], name[40];
    int local;                 /* in /etc/dsomod/themes */
    char path[96];
} tinfo_t;

static int valid_id(const char *s)
{
    int n = 0;
    for (; s[n]; n++)
        if (!((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= '0' && s[n] <= '9') || s[n] == '-' || s[n] == '_'))
            return 0;
    return n > 0 && n < 32;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    if (e - s >= 2 && *s == '"' && e[-1] == '"') { e[-1] = 0; s++; }
    return s;
}

static int in_list(const char *v, const char *const *names, int n)
{
    for (int i = 0; i < n; i++) if (!strcasecmp(v, names[i])) return i;
    return -1;
}

/* checks a theme file; problems go to err (one per line). The name it gives
 * goes to name. Returns the number of problems, -1 if it cannot be read. */
static int check_file(const char *path, char *name, size_t nsz, char *err, size_t esz)
{
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, esz, "cannot read %s: %s\n", path, strerror(errno)); return -1; }
    char line[256];
    int ln = 0, bad = 0, any = 0;
    size_t eo = 0;
    if (name) *name = 0;
    if (esz) *err = 0;
#define PROBLEM(...) do { bad++; if (eo < esz) eo += (size_t)snprintf(err + eo, esz - eo, __VA_ARGS__); } while (0)
    struct stat st;
    if (fstat(fileno(f), &st) == 0 && st.st_size > 4000) PROBLEM("file larger than 4000 bytes\n");
    while (fgets(line, sizeof line, f)) {
        ln++;
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        char *eq = strchr(s, '=');
        if (!eq) { PROBLEM("line %d: no '='\n", ln); continue; }
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        char *hash = strchr(v, '#');                  /* a comment after the value */
        if (hash && hash != v) { *hash = 0; v = trim(v); }
        int known = 0;
        for (int i = 0; i < TC_N; i++)
            if (!strcasecmp(k, THEME_COLOR_KEYS[i])) {
                known = 1;
                const char *h = *v == '#' ? v + 1 : v;
                if (strlen(h) != 6 || strspn(h, "0123456789abcdefABCDEF") != 6)
                    PROBLEM("line %d: %s must be a colour RRGGBB\n", ln, k);
                else any = 1;
            }
        if (known) continue;
        if (!strcasecmp(k, "name")) {
            if (!*v || strlen(v) > 31 || strpbrk(v, "<>&\"\\"))
                PROBLEM("line %d: name: 1 to 31 characters, no < > & \" \\\n", ln);
            else if (name) snprintf(name, nsz, "%s", v);
        } else if (!strcasecmp(k, "grid_style")) {
            if (in_list(v, THEME_GRID_STYLES, GS_N) < 0) PROBLEM("line %d: grid_style: stock solid dotted fine minimal axes crt lanes hidden\n", ln);
        } else if (!strcasecmp(k, "wave")) {
            if (in_list(v, THEME_WAVES, WV_N) < 0) PROBLEM("line %d: wave: classic soft glow phosphor\n", ln);
        } else if (!strcasecmp(k, "palette")) {
            if (in_list(v, THEME_PALETTES, PL_N) < 0) PROBLEM("line %d: palette: mono thermal rainbow\n", ln);
        } else if (!strcasecmp(k, "logo")) {
            if (in_list(v, THEME_LOGOS, LG_N) < 0) PROBLEM("line %d: logo: dsomod stock\n", ln);
        } else if (!strcasecmp(k, "engine")) {
            if (in_list(v, THEME_ENGINES, EN_N) < 0) PROBLEM("line %d: engine: stock dsomod\n", ln);
        } else if (!strcasecmp(k, "ui")) {
            if (in_list(v, THEME_UIS, UI_N) < 0) PROBLEM("line %d: ui: stock cards\n", ln);
        } else if (!strcasecmp(k, "panels")) {
            if (in_list(v, THEME_PANELS, PN_N) < 0) PROBLEM("line %d: panels: gradient flat soft glass\n", ln);
        } else if (!strcasecmp(k, "icons")) {
            if (in_list(v, THEME_ICONS, IC_N) < 0) PROBLEM("line %d: icons: mono color\n", ln);
        } else if (!strcasecmp(k, "lane_colors")) {
            uint32_t lc[THEME_LANES];
            if (theme_parse_colors(v, lc, THEME_LANES) < 1)
                PROBLEM("line %d: lane_colors: 1 to 8 colours RRGGBB, separated by commas\n", ln);
        } else if (!strcasecmp(k, "glow") || !strcasecmp(k, "decay") || !strcasecmp(k, "radius") ||
                   !strcasecmp(k, "card_tint") || !strcasecmp(k, "scanlines") || !strcasecmp(k, "lane_height")) {
            char *e;
            long n = strtol(v, &e, 10);
            long max = !strcasecmp(k, "glow") || !strcasecmp(k, "card_tint") || !strcasecmp(k, "scanlines") ? 100 :
                       !strcasecmp(k, "radius") ? 16 : !strcasecmp(k, "lane_height") ? 50 : 200;
            if (!*v || *e || n < 0 || n > max) PROBLEM("line %d: %s: a number 0 to %ld\n", ln, k, max);
        } else if (!strcasecmp(k, "line_width")) {
            /* pixels, 0.5 to 4.0, at most two decimals */
            char *e;
            long ip = strtol(v, &e, 10), fp = 0;
            int ok = *v >= '0' && *v <= '9';
            if (ok && *e == '.') {
                const char *d = e + 1;
                int nd = 0;
                while (*d >= '0' && *d <= '9' && nd < 3) { fp = fp * 10 + (*d - '0'); d++; nd++; }
                if (nd == 1) fp *= 10;
                ok = nd >= 1 && nd <= 2 && !*d;
            } else if (ok) ok = !*e;
            long q = ip * 100 + fp;
            if (!ok || q < 50 || q > 400) PROBLEM("line %d: line_width: 0.5 to 4.0 (pixels)\n", ln);
        } else {
            PROBLEM("line %d: unknown key %s\n", ln, k);
        }
    }
#undef PROBLEM
    fclose(f);
    if (!any && !bad && eo < esz) { snprintf(err + eo, esz - eo, "no colours: the theme changes nothing\n"); bad++; }
    return bad;
}

static void theme_path(const char *id, int local, char *out, size_t n)
{
    snprintf(out, n, "%s/%s.theme", local ? THEME_DIR_LOCAL : THEME_DIR_STOCK, id);
}

/* id -> the file used: the local one first */
static int find_theme(const char *id, char *path, size_t n, int *local)
{
    if (!valid_id(id)) return -1;
    for (int l = 1; l >= 0; l--) {
        theme_path(id, l, path, n);
        if (access(path, R_OK) == 0) { if (local) *local = l; return 0; }
    }
    return -1;
}

static void read_name(const char *path, char *name, size_t n, const char *def)
{
    snprintf(name, n, "%s", def);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line), *eq = strchr(s, '=');
        if (!eq || *s == '#') continue;
        *eq = 0;
        if (!strcasecmp(trim(s), "name")) { snprintf(name, n, "%s", trim(eq + 1)); break; }
    }
    fclose(f);
}

static int add_theme(tinfo_t *t, int n, const char *id)
{
    for (int i = 0; i < n; i++) if (!strcmp(t[i].id, id)) return n;
    if (n >= MAX_THEMES) return n;
    tinfo_t *x = &t[n];
    memset(x, 0, sizeof *x);
    snprintf(x->id, sizeof x->id, "%s", id);
    if (find_theme(id, x->path, sizeof x->path, &x->local)) {
        if (strcmp(id, "custom")) return n;          /* custom is listed before it exists */
        x->path[0] = 0;
        x->local = 1;
    }
    read_name(x->path, x->name, sizeof x->name, !strcmp(id, "custom") ? "Custom" : id);
    return n + 1;
}

static int cmp_id(const void *a, const void *b) { return strcmp(((const tinfo_t *)a)->id, ((const tinfo_t *)b)->id); }

static int list_themes(tinfo_t *t)
{
    int n = 0;
    for (int i = 0; i < N_ORDER; i++) n = add_theme(t, n, ORDER[i]);
    int first = n;
    const char *dirs[2] = { THEME_DIR_LOCAL, THEME_DIR_STOCK };
    for (int d = 0; d < 2; d++) {
        DIR *dp = opendir(dirs[d]);
        struct dirent *e;
        while (dp && (e = readdir(dp))) {
            size_t l = strlen(e->d_name);
            if (l < 7 || l > 37 || strcmp(e->d_name + l - 6, ".theme")) continue;
            char id[32];
            snprintf(id, sizeof id, "%.*s", (int)(l - 6), e->d_name);
            if (valid_id(id)) n = add_theme(t, n, id);
        }
        if (dp) closedir(dp);
    }
    qsort(t + first, (size_t)(n - first), sizeof *t, cmp_id);
    return n;
}

static void current(conf_t *c, const char **id, const char **wave, const char **grid, const char **perf)
{
    memset(c, 0, sizeof *c);
    conf_load(c, THEME_CONF);
    *id = conf_get(c, "THEME", THEME_STOCK);
    if (!**id) *id = THEME_STOCK;
    *wave = conf_get(c, "WAVE", "theme");
    *grid = conf_get(c, "GRID", "theme");
    *perf = conf_get(c, "PERF", "balanced");
}

static int save_key(const char *k, const char *v)
{
    conf_t c = {0};
    conf_load(&c, THEME_CONF);
    conf_set(&c, k, v);
    mkdir("/etc/dsomod", 0755);
    return conf_save(&c, THEME_CONF, "# dsomod display theme (dsomod theme; docs/THEME_SPECIFICATION.md)\n");
}

/* Display > Renderer: stock, dsomod or theme (dsomod bench) */
int theme_engine_set(const char *v) { return save_key("ENGINE", v); }

/* restart phoenix from a detached process, after the caller (maybe a menu
 * item running on phoenix's own UI thread) has returned */
static void restart_later(void)
{
    fflush(NULL);
    pid_t p = fork();
    if (p < 0) return;
    if (p > 0) { waitpid(p, NULL, 0); return; }
    setsid();
    if (fork() != 0) _exit(0);
    int fd = open("/dev/null", O_RDWR);
    if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
    usleep(1500000);                    /* the menu's message shows first */
    phoenix_stop();
    phoenix_start();
    _exit(0);
}

static int copy_file(const char *from, const char *to)
{
    FILE *a = fopen(from, "r");
    if (!a) return -1;
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    FILE *b = fopen(tmp, "w");
    if (!b) { fclose(a); return -1; }
    char buf[1024];
    size_t n;
    int bad = 0;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) if (fwrite(buf, 1, n, b) != n) bad = 1;
    fclose(a);
    if (fclose(b) || bad || rename(tmp, to)) { unlink(tmp); return -1; }
    sync();
    return 0;
}

/* /etc/dsomod/themes/custom.theme from the theme in use (or Neon Lab) */
static int make_custom(const char *from_id, char *msg, size_t n)
{
    char src[96], dst[96];
    theme_path("custom", 1, dst, sizeof dst);
    if (access(dst, R_OK) == 0) return 0;
    if (!strcmp(from_id, THEME_STOCK) || !strcmp(from_id, "custom") || find_theme(from_id, src, sizeof src, NULL))
        theme_path("neon-lab", 0, src, sizeof src);
    mkdir(THEME_DIR_LOCAL, 0755);
    FILE *a = fopen(src, "r"), *b = a ? fopen(dst, "w") : NULL;
    if (!a || !b) { if (a) fclose(a); snprintf(msg, n, "cannot make %s", dst); return -1; }
    fprintf(b, "# dsomod theme: Custom (made from %s; edit it here, on the web page or import one)\n", src);
    char line[256];
    while (fgets(line, sizeof line, a)) {
        char cp[256];
        snprintf(cp, sizeof cp, "%s", line);
        char *s = trim(cp), *eq = strchr(s, '=');
        if (*s == '#') continue;
        if (eq) { *eq = 0; if (!strcasecmp(trim(s), "name")) { fputs("name = Custom\n", b); continue; } }
        fputs(line, b);
    }
    fclose(a);
    if (fclose(b)) return -1;
    sync();
    return 0;
}

static int theme_set(const char *id, int restart, int menu)
{
    char path[96], msg[160] = "", name[40];
    conf_t c; const char *cur, *w, *g, *p;
    current(&c, &cur, &w, &g, &p);
    if (!strcmp(id, "custom") && make_custom(cur, msg, sizeof msg)) { printf("%s\n", msg); return 1; }
    if (strcmp(id, THEME_STOCK) && find_theme(id, path, sizeof path, NULL)) {
        printf("no theme %s (dsomod theme list)\n", id);
        return 2;
    }
    if (strcmp(id, THEME_STOCK)) {
        char err[512];
        if (check_file(path, NULL, 0, err, sizeof err)) {
            printf("%s: %s", id, err);
            if (menu) printf("\n");
            return 1;
        }
    }
    if (save_key("THEME", id)) { printf("cannot write %s\n", THEME_CONF); return 1; }
    /* colors.conf would win over the theme's colours: keep it aside */
    int moved = access(COLORS_CONF, F_OK) == 0 && rename(COLORS_CONF, COLORS_CONF ".bak") == 0;
    if (moved) sync();
    if (strcmp(id, THEME_STOCK)) read_name(path, name, sizeof name, id); else snprintf(name, sizeof name, "Stock Classic");
    int up = phoenix_pid() > 0;
    if (restart && up) restart_later();
    printf("Theme %s%s%s\n", name,
           restart && up ? ": the screen restarts" : up ? ": shown at phoenix's next start" : "",
           moved ? " (colors.conf kept as colors.conf.bak)" : "");
    return 0;
}

static void json_str(const char *s)
{
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') printf("\\%c", *s);
        else if ((unsigned char)*s < 32) printf("\\u%04x", *s);
        else putchar(*s);
    }
    putchar('"');
}

/* the theme's keys as a JSON object */
static void json_theme_keys(const char *path)
{
    FILE *f = path[0] ? fopen(path, "r") : NULL;
    printf("{");
    int first = 1;
    char line[256];
    while (f && fgets(line, sizeof line, f)) {
        char *s = trim(line), *eq = strchr(s, '=');
        if (!eq || *s == '#') continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1), *h = strchr(v, '#');
        if (h && h != v) { *h = 0; v = trim(v); }
        if (*v == '#') v++;
        int ok = 0;
        for (int i = 0; i < TC_N; i++) if (!strcasecmp(k, THEME_COLOR_KEYS[i])) ok = 1;
        if (!ok && strcasecmp(k, "grid_style") && strcasecmp(k, "wave") && strcasecmp(k, "palette") &&
            strcasecmp(k, "glow") && strcasecmp(k, "decay") && strcasecmp(k, "logo") && strcasecmp(k, "engine") &&
            strcasecmp(k, "ui") && strcasecmp(k, "radius") && strcasecmp(k, "line_width") &&
            strcasecmp(k, "panels") && strcasecmp(k, "icons") && strcasecmp(k, "card_tint") &&
            strcasecmp(k, "scanlines") && strcasecmp(k, "lane_colors") && strcasecmp(k, "lane_height")) continue;
        printf("%s", first ? "" : ",");
        first = 0;
        json_str(k); putchar(':'); json_str(v);
    }
    if (f) fclose(f);
    printf("}");
}

/* the logic lanes' look for dsomod's own screens (theme.h), colours as the
 * panel shows them (0xRRGGBB): from the theme in use; without one (stock)
 * the default colours below and on = 0 */
void theme_lanes_load(theme_lanes_t *l)
{
    static const uint32_t def[TC_N] = {
        0x0B1020, 0x0F1830, 0x080C18, 0x19243B, 0x2A3A5C, 0xD8E6F5, 0x0B1020, 0xD8E6F5,
        0x7C8DA8, 0x293950, 0x3E5478, 0xFFE363, 0x38E5FF, 0xFF70CC, 0x48EFA1, 0xFF5C7A, 0x9B8CFF,
    };
    uint32_t c[TC_N], lc[THEME_LANES], set = 0;
    int nlc = 0, h = 0;
    memcpy(c, def, sizeof c);
    memset(l, 0, sizeof *l);
    conf_t cf;
    const char *id, *wave, *grid, *perf;
    current(&cf, &id, &wave, &grid, &perf);
    char path[128];
    FILE *f = strcmp(id, THEME_STOCK) && find_theme(id, path, sizeof path, NULL) == 0 ? fopen(path, "r") : NULL;
    char line[256];
    while (f && fgets(line, sizeof line, f)) {
        char *t = trim(line), *eq = strchr(t, '=');
        if (!eq || *t == '#') continue;
        *eq = 0;
        char *k = trim(t), *v = trim(eq + 1), *hash = strchr(v, '#');
        if (hash && hash != v) { *hash = 0; v = trim(v); }
        uint32_t one;
        for (int i = 0; i < TC_N; i++)
            if (!strcasecmp(k, THEME_COLOR_KEYS[i]) && theme_parse_colors(v, &one, 1) == 1) {
                c[i] = one;
                set |= 1u << i;
            }
        if (!strcasecmp(k, "lane_colors")) { int n = theme_parse_colors(v, lc, THEME_LANES); nlc = n > 0 ? n : 0; }
        else if (!strcasecmp(k, "lane_height")) { h = atoi(v); h = h < 0 ? 0 : h > 50 ? 50 : h; }
    }
    int had = f != NULL;
    if (f) fclose(f);
    theme_lanes_fill(l, c, set, lc, nlc, h);
    l->on = had;
}

static int theme_json(void)
{
    tinfo_t t[MAX_THEMES];
    int n = list_themes(t);
    conf_t c; const char *id, *w, *g, *p;
    current(&c, &id, &w, &g, &p);
    printf("{\"theme\":"); json_str(id);
    printf(",\"wave\":"); json_str(w);
    printf(",\"grid\":"); json_str(g);
    printf(",\"perf\":"); json_str(p);
    printf(",\"themes\":[");
    for (int i = 0; i < n; i++) {
        printf("%s{\"id\":", i ? "," : ""); json_str(t[i].id);
        printf(",\"name\":"); json_str(t[i].name);
        printf(",\"local\":%d,\"exists\":%d,\"keys\":", t[i].local, t[i].path[0] != 0);
        json_theme_keys(t[i].path);
        printf("}");
    }
    char st[512] = "";
    FILE *f = fopen(THEME_STATS, "r");
    if (f) { if (!fgets(st, sizeof st, f)) st[0] = 0; fclose(f); }
    char *nl = strchr(st, '\n'); if (nl) *nl = 0;
    printf("],\"stats\":"); json_str(st);
    printf("}\n");
    return 0;
}

/* a checked file -> /etc/dsomod/themes/ID.theme */
static int theme_import(const char *file, const char *want_id)
{
    char id[32], err[1024], name[40], dst[96];
    if (want_id) snprintf(id, sizeof id, "%s", want_id);
    else {
        const char *b = strrchr(file, '/');
        b = b ? b + 1 : file;
        size_t l = strlen(b);
        if (l > 6 && !strcmp(b + l - 6, ".theme")) l -= 6;
        snprintf(id, sizeof id, "%.*s", (int)(l > 31 ? 31 : l), b);
        for (char *s = id; *s; s++) *s = (char)(*s == ' ' ? '-' : tolower((unsigned char)*s));
    }
    if (!valid_id(id) || !strcmp(id, THEME_STOCK)) { printf("bad theme id %s: a-z 0-9 - _, up to 31, not stock\n", id); return 2; }
    int bad = check_file(file, name, sizeof name, err, sizeof err);
    if (bad) { printf("%s", err); return 1; }
    mkdir(THEME_DIR_LOCAL, 0755);
    theme_path(id, 1, dst, sizeof dst);
    if (copy_file(file, dst)) { printf("cannot write %s\n", dst); return 1; }
    char sp[96];
    theme_path(id, 0, sp, sizeof sp);
    printf("theme %s (%s) imported to %s%s\n", id, name[0] ? name : id, dst,
           access(sp, R_OK) == 0 ? "; it is used instead of the stock theme of that id" : "");
    return 0;
}

static int theme_export(const char *id, const char *dir)
{
    char src[96], dst[160];
    if (find_theme(id, src, sizeof src, NULL)) { printf("no theme %s\n", id); return 2; }
    if (!dir) {
        if (!usb_mounted()) { printf("no USB stick: give a folder (dsomod theme export ID DIR)\n"); return 1; }
        dir = USB_ROOT;
    }
    snprintf(dst, sizeof dst, "%s/%s.theme", dir, id);
    if (copy_file(src, dst)) { printf("cannot write %s\n", dst); return 1; }
    printf("%s written\n", dst);
    return 0;
}

/* Display > Save Colors / Load Colors: the look in use as one file on the USB
 * stick, and back from there as the theme "custom". */
#define USB_COLORS "dsomod-colors.theme"
static const char *const COLOR_KEYS[] = { "ch1", "ch2", "math", "grid", "bg" };    /* COLOR_SLOTS' order */

static int colors_to_usb(void)
{
    char src[96] = "", dst[160], tmp[176];
    if (!usb_mounted()) { printf("Save Colors: no USB stick\n"); return 1; }
    conf_t c, own = {0}; const char *id, *w, *g, *p;
    current(&c, &id, &w, &g, &p);
    conf_load(&own, COLORS_CONF);
    int stock = !strcmp(id, THEME_STOCK) || find_theme(id, src, sizeof src, NULL);
    snprintf(dst, sizeof dst, "%s/%s", USB_ROOT, USB_COLORS);
    snprintf(tmp, sizeof tmp, "%s.tmp", dst);
    FILE *a = stock ? NULL : fopen(src, "r"), *b = fopen(tmp, "w");
    int bad = !b || (!stock && !a);
    if (!bad) {
        fprintf(b, "# dsomod: the display's colours. Change them on a computer, then on the scope\n"
                   "# Display > page 3 > Load Colors. Colours are RRGGBB. Every key, and more of them:\n"
                   "# docs/THEME_SPECIFICATION.md in the dsomod repository.\n");
        /* phoenix's own look is no theme file: these keys leave all but the colours as they are */
        if (stock) fprintf(b, "name = My Colors\nui = stock\nengine = stock\nlogo = stock\nwave = classic\ngrid_style = stock\n");
        for (int i = 0; stock && i < N_COLOR_SLOTS; i++) {
            uint32_t v;
            colors_get(&own, i, &v);
            fprintf(b, "%-5s= %06X\n", COLOR_KEYS[i], v);
        }
        char line[256];
        while (a && fgets(line, sizeof line, a)) {
            char cp[256];
            snprintf(cp, sizeof cp, "%s", line);
            char *t = trim(cp), *eq = strchr(t, '=');
            int done = *t == '#';                               /* the theme's own comments stay at home */
            if (eq && !done) {
                *eq = 0;
                uint32_t v;
                for (int i = 0; i < N_COLOR_SLOTS && !done; i++)
                    if (!strcasecmp(trim(t), COLOR_KEYS[i]) && colors_get(&own, i, &v)) {     /* colors.conf wins on the screen too */
                        fprintf(b, "%-10s = %06X\n", COLOR_KEYS[i], v);
                        done = 1;
                    }
            }
            if (!done) fputs(line, b);
        }
        bad = ferror(b) || fflush(b) || fsync(fileno(b));
    }
    if (a) fclose(a);
    if (b && fclose(b)) bad = 1;
    if (bad || rename(tmp, dst)) { if (b) unlink(tmp); printf("Save Colors: cannot write to the USB stick\n"); return 1; }
    sync();
    printf("Colors saved: %s\n", USB_COLORS);
    return 0;
}

static int colors_from_usb(int menu)
{
    char src[160], dst[96], old[112], err[1024], name[40];
    if (!usb_mounted()) { printf("Load Colors: no USB stick\n"); return 1; }
    snprintf(src, sizeof src, "%s/%s", USB_ROOT, USB_COLORS);
    if (access(src, R_OK)) { printf("Load Colors: no %s on the USB stick\n", USB_COLORS); return 1; }
    if (check_file(src, name, sizeof name, err, sizeof err)) {
        if (menu) err[strcspn(err, "\n")] = 0;                  /* one message on the screen: the first fault */
        printf("Load Colors: %s%s", err, menu ? "\n" : "");
        return 1;
    }
    mkdir(THEME_DIR_LOCAL, 0755);
    theme_path("custom", 1, dst, sizeof dst);
    snprintf(old, sizeof old, "%s.bak", dst);
    if (access(dst, F_OK) == 0) rename(dst, old);
    if (copy_file(src, dst)) { rename(old, dst); printf("Load Colors: cannot write %s\n", dst); return 1; }
    return theme_set("custom", 1, menu);
}

static void usage(void)
{
    fprintf(stderr,
        "usage: dsomod theme [list]            the themes; * = in use\n"
        "       dsomod theme set ID [--no-restart]  use a theme (phoenix restarts, about 10 s)\n"
        "       dsomod theme wave classic|soft|glow|phosphor|theme   trace look, live\n"
        "       dsomod theme grid stock|solid|dotted|fine|minimal|axes|crt|lanes|hidden|theme\n"
        "       dsomod theme perf performance|balanced|quality  effects' time budget, live\n"
        "       dsomod theme pace smooth|economy|stock  how often captures are drawn, live\n"
        "       dsomod theme readout frame|150|300|500|1000   ms between two values of a measurement, live\n"
        "       dsomod theme fps on|off                 pictures a second in the corner of the wave area\n"
        "       dsomod theme engine dsomod|stock|theme  who draws traces, text and cards, live\n"
        "       dsomod theme show ID | check FILE | import FILE [ID] | export ID [DIR] | remove ID\n"
        "       dsomod theme to-usb | from-usb          the look in use as " USB_COLORS " on the stick, and back\n"
        "       dsomod theme stats | json\n"
        "Themes: " THEME_DIR_STOCK ", " THEME_DIR_LOCAL " (yours). docs/THEME_SPECIFICATION.md\n");
}

int cmd_theme(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "list";
    if (!strcmp(sub, "list")) {
        tinfo_t t[MAX_THEMES];
        int n = list_themes(t);
        conf_t c; const char *id, *w, *g, *p;
        current(&c, &id, &w, &g, &p);
        for (int i = 0; i < n; i++)
            printf("%c %-14s %-16s %s\n", !strcmp(t[i].id, id) ? '*' : ' ', t[i].id, t[i].name,
                   !t[i].path[0] ? "(made from the theme in use when picked)" : t[i].local ? "local" : "");
        printf("wave %s, grid %s, effects %s\n", w, g, p);
        return 0;
    }
    if (!strcmp(sub, "set") && argc >= 3) {
        int restart = 1, menu = 0;
        for (int i = 3; i < argc; i++) {
            if (!strcmp(argv[i], "--no-restart")) restart = 0;
            else if (!strcmp(argv[i], "--menu")) menu = 1;
        }
        return theme_set(argv[2], restart, menu);
    }
    if ((!strcmp(sub, "wave") || !strcmp(sub, "grid") || !strcmp(sub, "perf") || !strcmp(sub, "engine") || !strcmp(sub, "pace") ||
         !strcmp(sub, "readout") || !strcmp(sub, "fps")) &&
        argc >= 3) {
        const char *v = argv[2];
        int ok = !strcmp(sub, "perf") ? in_list(v, THEME_PERFS, PF_N) >= 0
               : !strcmp(sub, "pace") ? in_list(v, THEME_PACES, PC_N) >= 0
               : !strcmp(sub, "readout") ? in_list(v, THEME_READOUTS, RO_N) >= 0
               : !strcmp(sub, "fps") ? !strcmp(v, "on") || !strcmp(v, "off")
               : !strcmp(v, "theme") || (!strcmp(sub, "wave") ? in_list(v, THEME_WAVES, WV_N) >= 0
                                         : !strcmp(sub, "engine") ? in_list(v, THEME_ENGINES, EN_N) >= 0
                                                                  : in_list(v, THEME_GRID_STYLES, GS_N) >= 0);
        if (!ok) { usage(); return 2; }
        char k[8];
        snprintf(k, sizeof k, "%s", sub);
        for (char *s = k; *s; s++) *s = (char)toupper((unsigned char)*s);
        if (save_key(k, v)) { printf("cannot write %s\n", THEME_CONF); return 1; }
        printf("%s %s%s\n", !strcmp(sub, "wave") ? "Wave look" : !strcmp(sub, "grid") ? "Grid style"
                             : !strcmp(sub, "engine") ? "Renderer" : !strcmp(sub, "pace") ? "Refresh"
                             : !strcmp(sub, "readout") ? "Readouts" : !strcmp(sub, "fps") ? "FPS" : "Effects",
               v, !strcmp(v, "theme") ? ": as the theme says" : "");
        return 0;
    }
    if (!strcmp(sub, "show") && argc >= 3) {
        char path[96];
        if (find_theme(argv[2], path, sizeof path, NULL)) { printf("no theme %s\n", argv[2]); return 2; }
        FILE *f = fopen(path, "r");
        char line[256];
        while (f && fgets(line, sizeof line, f)) fputs(line, stdout);
        if (f) fclose(f);
        return 0;
    }
    if (!strcmp(sub, "check") && argc >= 3) {
        char err[2048], name[40];
        int bad = check_file(argv[2], name, sizeof name, err, sizeof err);
        if (bad) { printf("%s", err); return 1; }
        printf("%s: a good theme (%s)\n", argv[2], name[0] ? name : "no name");
        return 0;
    }
    if (!strcmp(sub, "import") && argc >= 3) return theme_import(argv[2], argc >= 4 ? argv[3] : NULL);
    if (!strcmp(sub, "to-usb")) return colors_to_usb();
    if (!strcmp(sub, "from-usb")) return colors_from_usb(argc >= 3 && !strcmp(argv[2], "--menu"));
    if (!strcmp(sub, "export") && argc >= 3) return theme_export(argv[2], argc >= 4 ? argv[3] : NULL);
    if (!strcmp(sub, "remove") && argc >= 3) {
        char path[96];
        if (!valid_id(argv[2])) { usage(); return 2; }
        theme_path(argv[2], 1, path, sizeof path);
        if (unlink(path)) { printf("no local theme %s\n", argv[2]); return 1; }
        sync();
        conf_t c; const char *id, *w, *g, *p;
        current(&c, &id, &w, &g, &p);
        printf("theme %s removed%s\n", argv[2], !strcmp(id, argv[2]) ? " (still in use until phoenix restarts)" : "");
        return 0;
    }
    if (!strcmp(sub, "stats")) {
        FILE *f = fopen(THEME_STATS, "r");
        char line[512];
        if (!f || !fgets(line, sizeof line, f)) { printf("no timings yet: they are written every 5 s while an effect is on\n"); if (f) fclose(f); return 1; }
        fclose(f);
        fputs(line, stdout);
        return 0;
    }
    if (!strcmp(sub, "json")) return theme_json();
    usage();
    return 2;
}
