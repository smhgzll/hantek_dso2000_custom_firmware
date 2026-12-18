/* menud.h - the menu.d files (docs/NATIVE_UI_INTEGRATION.md "Adding items"):
 * the reader shared by menuext.c (phoenix's own menus, in nograb.so) and
 * web.c (/api/menu, the web page's Screens), so both know the same items,
 * run the same commands and show the same choice.
 *
 * Everything is static: nograb.so and the dsomod binary each have their own.
 */
#ifndef MENUD_H
#define MENUD_H
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MD_FN static __attribute__((unused))

static const char *const MENU_DIRS[] = { "/usr/share/dsomod/menu.d", "/etc/dsomod/menu.d" };

#define MAX_UNITS   16             /* libanolis's item has room for 16 and no more:
                                    * it would write the text of a 17th behind it */
#define MAX_ARGS    16
#define OWN_PARENT  "utility_menu.xml"     /* phoenix's menu that may open an own one (Return) */

enum { T_BUTTON, T_CHOOSE, T_MENU, T_RETURN };

struct ext_item {
    char menu[48];                 /* phoenix's menu file, e.g. utility_menu.xml, or an own menu's name */
    char text[32];
    char open[16];                 /* T_MENU: the own menu it opens */
    int  type, nunits, nvalues;
    char (*units)[24];             /* choice labels shown (nunits of them) */
    char (*values)[24];            /* value of each label ({} in exec, state file) */
    char state_file[96], state_key[32], state_default[24], state_nofile[24];
    char exec[256];
    char feature[24];              /* the experimental feature it belongs to, or "" */
    int  after1;                   /* "after = N" + 1: after phoenix's own N-th item; 0: at the end */
    int  off;                      /* that feature is off */
    char src[48];                  /* config file, for the log */
};

typedef void (*md_add_t)(const struct ext_item *it);       /* units, values: copy them */
typedef void (*md_log_t)(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

MD_FN char *md_trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

MD_FN void md_copy(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src);
}

/* "a,b,c" -> list; returns count */
MD_FN int md_split(const char *s, char out[][24], int max)
{
    int n = 0;
    while (*s && n < max) {
        const char *e = strchr(s, ',');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        char tmp[64];
        if (len >= sizeof tmp) len = sizeof tmp - 1;
        memcpy(tmp, s, len); tmp[len] = 0;
        md_copy(out[n++], 24, md_trim(tmp));
        if (!e) break;
        s = e + 1;
    }
    return n;
}

/* KEY=VALUE file lookup (no shell); returns 1 found, 0 key missing, -1 no file */
MD_FN int md_kv(const char *path, const char *key, char *out, size_t outn)
{
    FILE *f = fopen(path, "re");
    if (!f) return -1;
    char line[256]; size_t kl = strlen(key); int found = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, key, kl) && line[kl] == '=') {
            md_copy(out, outn, md_trim(line + kl + 1));
            found = 1;                         /* the last one wins, like the shell */
        }
    }
    fclose(f);
    return found;
}

/* on without a line in either file: the spectrum analyzer is no experiment
 * any more, its flag only lets it be turned off */
MD_FN int md_feature_default(const char *name)
{
    return !strcasecmp(name, "SPECTRUM");
}

/* a C model: phoenix takes the model from the same line and has no Wave Gen
 * menu then (model_no_gen, hw.c). Unknown: as if it had a generator. */
MD_FN int md_no_generator(void)
{
    FILE *f = fopen("/cache/system.inf", "re");
    if (!f) return 0;
    char line[256]; int none = 0;
    while (fgets(line, sizeof line, f)) {
        char *l = md_trim(line);               /* (its lines start with a tab) */
        if (!strncmp(l, "Model=", 6)) { none = strstr(l, "2C") != NULL; break; }
    }
    fclose(f);
    return none;
}

/* features.conf (dsomod feature) first, then dsomod.conf */
MD_FN int md_feature(const char *name)
{
    char key[48], v[16];
    snprintf(key, sizeof key, "FEATURE_%s", name);
    if (md_kv("/etc/dsomod/features.conf", key, v, sizeof v) == 1) return v[0] == '1';
    if (md_kv("/etc/dsomod/dsomod.conf", key, v, sizeof v) == 1) return v[0] == '1';
    return md_feature_default(name);
}

/* the name of a menu of dsomod's own ("apps", "system"), not one of phoenix's
 * files: a-z, 0-9 and - (it names a file in /tmp/dsomod-menuext) */
MD_FN int md_own(const char *menu)
{
    size_t n = strspn(menu, "abcdefghijklmnopqrstuvwxyz0123456789-");
    return n > 0 && n < 16 && !menu[n];
}

MD_FN int md_ok(const struct ext_item *it)
{
    if (!it->menu[0] || !it->text[0]) return 0;
    if (it->type == T_MENU) {                  /* opens an own menu; its Return comes back here */
        if (!md_own(it->open) || !strcmp(it->open, it->menu)) return 0;
        if (strcmp(it->menu, OWN_PARENT) && !md_own(it->menu)) return 0;
    } else if (!it->exec[0] || it->exec[0] != '/') return 0;
    if (!md_own(it->menu) && (!strstr(it->menu, ".xml") || strchr(it->menu, '/'))) return 0;
    if (it->type == T_CHOOSE && it->nunits < 2) return 0;
    if (it->type == T_CHOOSE && it->nvalues && it->nvalues != it->nunits) return 0;
    for (const char *p = it->text; *p; p++)
        if (*p == '<' || *p == '>' || *p == '&' || *p == '"') return 0;
    for (int u = 0; u < it->nunits; u++)
        for (const char *p = it->units[u]; *p; p++)
            if (*p == '<' || *p == '>' || *p == '&' || *p == '"') return 0;
    return 1;
}

/* the value of choice u */
MD_FN const char *md_value(const struct ext_item *it, int u)
{
    return u < 0 || u >= it->nunits ? "" : it->nvalues ? it->values[u] : it->units[u];
}

/* the choice the state file gives; -1: the item has no state file */
MD_FN int md_unit(const struct ext_item *it)
{
    if (!it->state_file[0] || !it->state_key[0]) return -1;
    char v[64];
    int r = md_kv(it->state_file, it->state_key, v, sizeof v);
    if (r <= 0) {                              /* no key or no file yet: the default, else the first choice */
        const char *d = r < 0 && it->state_nofile[0] ? it->state_nofile : it->state_default;
        if (!d[0]) return 0;
        md_copy(v, sizeof v, d);
    }
    for (int u = 0; u < it->nunits; u++)
        if (!strcmp(v, md_value(it, u))) return u;
    if (!it->nvalues && v[0] >= '0' && v[0] <= '9' && !v[1] && v[0] - '0' < it->nunits)
        return v[0] - '0';                     /* no values=: 0, 1, 2 ... */
    return 0;
}

/* argv of its command: exec split at spaces, {} -> val. The strings are in
 * line (256 bytes) and val; returns argc */
MD_FN int md_argv(const struct ext_item *it, char *val, char line[256], char *argv[MAX_ARGS + 1])
{
    int ac = 0;
    md_copy(line, 256, it->exec);
    char *save = NULL;
    for (char *p = strtok_r(line, " \t", &save); p && ac < MAX_ARGS; p = strtok_r(NULL, " \t", &save))
        argv[ac++] = !strcmp(p, "{}") ? val : p;
    argv[ac] = NULL;
    return ac;
}

MD_FN void md_load_file(const char *path, const char *name, md_add_t add, md_log_t lg)
{
    FILE *f = fopen(path, "re");
    if (!f) return;
    char line[320];
    struct ext_item cur; int have = 0, skip = 0, lineno = 0;
    char units[MAX_UNITS][24], values[MAX_UNITS][24];
#define MD_FLUSH() do { \
        if (have && !skip) { \
            if (!md_ok(&cur)) lg("%s: item \"%s\" ignored (incomplete)", name, cur.text); \
            else add(&cur); \
        } have = 0; skip = 0; } while (0)
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *l = md_trim(line);
        if (!*l || *l == '#') continue;
        if (!strcmp(l, "item")) {
            MD_FLUSH();
            memset(&cur, 0, sizeof cur);
            cur.units = units;
            cur.values = values;
            md_copy(cur.src, sizeof cur.src, name);
            have = 1;
            continue;
        }
        char *eq = strchr(l, '=');
        if (!have || !eq) { lg("%s:%d: not understood: %s", name, lineno, l); continue; }
        *eq = 0;
        char *k = md_trim(l), *v = md_trim(eq + 1);
        if (!strcmp(k, "menu")) md_copy(cur.menu, sizeof cur.menu, v);
        else if (!strcmp(k, "text")) md_copy(cur.text, sizeof cur.text, v);
        else if (!strcmp(k, "type")) {
            if (!strcmp(v, "button")) cur.type = T_BUTTON;
            else if (!strcmp(v, "choose")) cur.type = T_CHOOSE;
            else if (!strcmp(v, "menu")) cur.type = T_MENU;
            else if (!strcmp(v, "apps")) { cur.type = T_MENU; md_copy(cur.open, sizeof cur.open, "apps"); }
            else { lg("%s:%d: unknown type %s", name, lineno, v); skip = 1; }
        }
        else if (!strcmp(k, "units")) cur.nunits = md_split(v, cur.units, MAX_UNITS);
        else if (!strcmp(k, "values")) cur.nvalues = md_split(v, cur.values, MAX_UNITS);
        else if (!strcmp(k, "state")) {
            char *sp = strchr(v, ' ');
            if (sp) { *sp = 0; md_copy(cur.state_key, sizeof cur.state_key, md_trim(sp + 1)); }
            md_copy(cur.state_file, sizeof cur.state_file, v);
        }
        else if (!strcmp(k, "default")) md_copy(cur.state_default, sizeof cur.state_default, v);
        else if (!strcmp(k, "nofile")) md_copy(cur.state_nofile, sizeof cur.state_nofile, v);
        else if (!strcmp(k, "open")) md_copy(cur.open, sizeof cur.open, v);
        else if (!strcmp(k, "after")) {        /* its place among phoenix's own items */
            char *e; long n = strtol(v, &e, 10);
            if (*v && !*e && n >= 0 && n < 64) cur.after1 = (int)n + 1;
            else lg("%s:%d: after = a number 0 to 63, not %s", name, lineno, v);
        }
        else if (!strcmp(k, "exec")) md_copy(cur.exec, sizeof cur.exec, v);
        else if (!strcmp(k, "feature")) { md_copy(cur.feature, sizeof cur.feature, v); cur.off |= !md_feature(v); }     /* several: all must be on */
        else if (!strcmp(k, "needs")) {        /* the item is not there at all without it */
            if (!strcmp(v, "generator")) skip |= md_no_generator();
            else { lg("%s:%d: unknown need %s", name, lineno, v); skip = 1; }
        }
        else lg("%s:%d: unknown key %s", name, lineno, k);
    }
    MD_FLUSH();
#undef MD_FLUSH
    fclose(f);
}

MD_FN int md_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* every item of both folders, in file name order; also those of features
 * that are off (it->off) */
MD_FN void md_load(md_add_t add, md_log_t lg)
{
    for (unsigned k = 0; k < sizeof MENU_DIRS / sizeof *MENU_DIRS; k++) {
        DIR *d = opendir(MENU_DIRS[k]);
        if (!d) continue;
        char *names[64]; int n = 0;
        struct dirent *e;
        while ((e = readdir(d)) && n < 64) {
            size_t l = strlen(e->d_name);
            if (l > 5 && !strcmp(e->d_name + l - 5, ".menu")) names[n++] = strdup(e->d_name);
        }
        closedir(d);
        qsort(names, n, sizeof *names, md_cmp);
        for (int i = 0; i < n; i++) {
            if (!names[i]) continue;
            char path[320];
            snprintf(path, sizeof path, "%s/%s", MENU_DIRS[k], names[i]);
            md_load_file(path, names[i], add, lg);
            free(names[i]);
        }
    }
}
#endif
