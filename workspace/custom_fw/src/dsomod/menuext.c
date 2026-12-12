/* menuext.c - dsomod items in phoenix's own side menus (nograb.so).
 *
 * phoenix builds every side menu from an XML file at run time:
 *   activity becomes active -> libanolis anolis_activity_auto_set_menu():
 *     anolis_menu_reset(menu)
 *     anolis_menu_set_on_options_item_selected(menu, activity->on_selected)
 *     activity->on_create_options_menu(activity, menu)
 *       -> anolis_menu_builder_build(builder, menu_resid, menu)
 *          -> anolis_menu_builder_build_with_rootpath(.., NULL)
 *             -> util_xml_parser_create("res/menu/<name>.xml") (fopen)
 * The builder numbers the <item>s 1, 2, 3 ... in file order (the
 * "@+id/..." names are not used); phoenix's selection callback
 * (activity, item) switches on that number. Every call above goes through
 * libanolis's PLT, so LD_PRELOAD functions of the same name sit in between.
 *
 * What this file does:
 *  - util_xml_parser_create(): while a menu is being built, a menu file that
 *    has dsomod items is served as a copy in /tmp/dsomod-menuext/ with the
 *    items appended before </menu>. They get the numbers after phoenix's
 *    own, which stay as they were. The stock file is never changed.
 *  - anolis_menu_builder_build_with_rootpath(): after the build, finds the
 *    appended items by number, checks their text, sets the shown value of
 *    choice items from their state file, and remembers them. Then they are
 *    renumbered to EXT_ID + n: every phoenix screen shares one side menu
 *    object, and phoenix code looks items up by number
 *    (anolis_menu_get_item_by_id); with the high numbers such a lookup finds
 *    nothing, exactly as in the stock menu.
 *  - anolis_menu_set_on_options_item_selected(): phoenix's callback is kept
 *    and a dsomod one put in front of it: a dsomod item runs its command,
 *    anything else goes to phoenix unchanged. phoenix also fetches the
 *    callback (anolis_menu_get_on_options_item_selected) and calls it itself
 *    after a choice in a pop-up list; it then gets the dsomod one, which is
 *    what it should call.
 * Only exported libanolis functions are used for this, no phoenix addresses.
 * If a menu file or an item does not look as expected, that menu stays stock.
 *  - Choice items follow their state files while they are shown: about once
 *    a second each item's file is read again, and an item whose file now
 *    gives another choice shows it (whoever wrote the file: the console, the
 *    web page, a job that ended). phoenix's frames drive that check (they
 *    go on with the scope stopped).
 *
 * The Apps menu: a side menu of dsomod's own, opened by the item of type
 * "apps" (Utility). Its items are the ones with "menu = apps", in load
 * order, and phoenix's own Return item last. It lives in a phoenix menu
 * resource that phoenix itself never opens (APPS_HOST: no phoenix code reads
 * its id, and the stock file is not even well-formed XML); when the builder
 * opens that file, util_xml_parser_create() serves dsomod's XML instead.
 * Opening it, and going back, goes through phoenix's own menu_open(), as
 * phoenix's sub-menus (Pass/Fail, Calibrate) do: phoenix keeps the id of
 * the menu shown, and the Utility key builds Utility again only when that
 * id is not Utility's. A rebuild with libanolis functions alone would leave
 * the id at Utility's: the Utility key would keep showing Apps and run
 * Utility's sync on its items. So two phoenix 20250418 functions are called
 * by address, menu_open and Utility's sync (what phoenix's Return items in
 * Utility's sub-menus call); both are checked byte for byte (a hash of their
 * code) first, and with any other phoenix the Apps item is not shown.
 *
 * Items come from the *.menu files in /usr/share/dsomod/menu.d (mods) and
 * /etc/dsomod/menu.d (local), in file name order. NATIVE_MENU=0 in
 * /etc/dsomod/dsomod.conf turns all of it off. Format: docs/NATIVE_UI_INTEGRATION.md.
 *
 * Commands run without a shell (argv split at spaces), with LD_PRELOAD
 * removed, on phoenix's UI thread with a 3 s limit: they must be quick (start
 * long work in the background). Their output is shown as phoenix's own toast
 * message: one line of about 60 characters (the toast draws one line and
 * shows nothing at all for text with a line break, so lines are joined with
 * " | ").
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>                 /* mkdir */
#include <sys/wait.h>

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;

#define MAIN_CONF   "/etc/dsomod/dsomod.conf"
#define RUN_DIR     "/tmp/dsomod-menuext"
#define LOG_FILE    RUN_DIR "/log"
static const char *const MENU_DIRS[] = { "/usr/share/dsomod/menu.d", "/etc/dsomod/menu.d" };

#define MAX_ITEMS   160            /* dsomod's own: 59, 90 with every experimental
                                    * feature on; the rest for mods and plugins */
#define MAX_UNITS   16             /* libanolis's item has room for 16 and no more:
                                    * it would write the text of a 17th behind it */
#define MAX_ARGS    16
#define CMD_MS      3000
#define OUT_MAX     400
#define EXT_ID      0x6d00             /* dsomod item n gets EXT_ID + n */

/* the Apps menu: "menu = apps" items; the "apps" item opens it from Utility */
#define APPS_MENU   "apps"
#define APPS_PARENT "utility_menu.xml"
#define APPS_HOST   "dmm_menu.xml"     /* never opened by phoenix (see above) */
#define APPS_TITLE  "Apps"

/* ---- phoenix 20250418, two functions of its side menu state machine:
 * menu_open(activity, menu resid, sync): rebuilds the side menu from the
 * resource, remembers resid and sync as the current menu, calls
 * sync(activity, resid), shows the menu; Utility's sync puts the current
 * Language, Sound ... into Utility's items. Each is checked by FNV-1a 32
 * over the function's bytes (code and literal pool) before the first call. */
#define P_MENU_OPEN    0x41e8cu
#define P_MENU_OPEN_N  396u
#define P_MENU_OPEN_H  0x665e670au
#define P_UTIL_SYNC    0x6ca50u
#define P_UTIL_SYNC_N  1776u
#define P_UTIL_SYNC_H  0xff893109u

enum { T_BUTTON, T_CHOOSE, T_APPS, T_RETURN };

struct ext_item {
    char menu[48];                 /* menu file name, e.g. utility_menu.xml */
    char text[32];
    int  type, nunits, nvalues;
    char (*units)[24];             /* choice labels shown (nunits of them) */
    char (*values)[24];            /* value of each label ({} in exec, state file) */
    char state_file[96], state_key[32], state_default[24];
    char exec[256];
    char src[48];                  /* config file, for the log */
};
static struct ext_item g_items[MAX_ITEMS];
static int g_nitems, g_state = -1;     /* -1 not loaded, 0 off, 1 on */
static int g_debug;                    /* NATIVE_MENU_DEBUG=1: log every menu built */

/* the items of the menu file being built right now */
static int g_in_build, g_pend[MAX_ITEMS], g_npend;
/* items of built menus: pointer -> g_items index; seen = the choice a choice
 * item's state file gave when it was last read (-1: none) */
static struct { void *menu, *item; int idx, seen; } g_live[MAX_ITEMS * 2];
static int g_nlive;

/* ------------------------------------------------------------ log */
static void mlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mlog(const char *fmt, ...)
{
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
    buf[n++] = '\n';
    /* no stat(): the build's glibc would tie it to a version the scope lacks */
    int fd = open(LOG_FILE, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (lseek(fd, 0, SEEK_END) > 32768 && ftruncate(fd, 0)) { /* keep going */ }
    if (write(fd, buf, n) < 0) { /* nothing to do */ }
    close(fd);
}

/* ------------------------------------------------------------ libanolis */
typedef void *(*xml_create_t)(const char *);
typedef int   (*build_t)(void *, int, void *, const char *);
typedef int   (*sel_t)(void *, void *);
typedef void  (*set_sel_t)(void *, sel_t);
typedef void *(*item_by_id_t)(void *, int);
typedef const char *(*item_text_t)(void *);
typedef int   (*get_focus_t)(void *);
typedef void  (*set_focus_t)(void *, int);
typedef void  (*toast_t)(const char *);
typedef void  (*set_id_t)(void *, int);
typedef void  (*invalidate_t)(void *);
typedef void *(*get_res_t)(void);
typedef int   (*res_id_t)(void *, const char *);
typedef const char *(*res_name_t)(void *, int);

static struct {
    xml_create_t xml_create;
    build_t build;
    set_sel_t set_sel;
    item_by_id_t item_by_id;
    item_text_t item_text;
    get_focus_t get_focus;
    set_focus_t set_focus;
    toast_t toast;
    set_id_t set_id;
    invalidate_t invalidate;     /* optional: a menu drawn again (sync_items) */
    get_res_t get_res;           /* the rest: only for the Apps menu */
    res_id_t res_id;
    res_name_t menu_name, res_str;
} A;

#define LOOKUP(f, n) (A.f ? (void *)A.f : (void *)(A.f = phook_real_fn("libanolis", n)))

static int api_ok(void)
{
    LOOKUP(item_by_id, "anolis_menu_get_item_by_id");
    LOOKUP(item_text, "anolis_menu_item_get_text");
    LOOKUP(get_focus, "anolis_menu_item_get_focus_unit");
    LOOKUP(set_focus, "anolis_menu_item_set_focus_unit");
    LOOKUP(toast, "anolis_make_toast");
    LOOKUP(set_id, "anolis_menu_item_set_id");
    LOOKUP(invalidate, "anolis_widget_invalidate");
    return A.item_by_id && A.item_text && A.get_focus && A.set_focus && A.toast && A.set_id;
}

/* ------------------------------------------------------------ config */
static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

static void copy(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src);
}

/* "a,b,c" -> list; returns count */
static int split_list(const char *s, char out[][24], int max)
{
    int n = 0;
    while (*s && n < max) {
        const char *e = strchr(s, ',');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        char tmp[64];
        if (len >= sizeof tmp) len = sizeof tmp - 1;
        memcpy(tmp, s, len); tmp[len] = 0;
        copy(out[n++], 24, trim(tmp));
        if (!e) break;
        s = e + 1;
    }
    return n;
}

/* KEY=VALUE file lookup (no shell); returns 1 found, 0 key missing, -1 no file */
static int kv_get(const char *path, const char *key, char *out, size_t outn)
{
    FILE *f = fopen(path, "re");
    if (!f) return -1;
    char line[256]; size_t kl = strlen(key); int found = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, key, kl) && line[kl] == '=') {
            copy(out, outn, trim(line + kl + 1));
            found = 1;                         /* the last one wins, like the shell */
        }
    }
    fclose(f);
    return found;
}

/* features.conf (dsomod feature) first, then dsomod.conf */
static int feature_on(const char *name)
{
    char key[48], v[16];
    snprintf(key, sizeof key, "FEATURE_%s", name);
    if (kv_get("/etc/dsomod/features.conf", key, v, sizeof v) == 1) return v[0] == '1';
    return kv_get(MAIN_CONF, key, v, sizeof v) == 1 && v[0] == '1';
}

static int item_ok(const struct ext_item *it)
{
    if (!it->menu[0] || !it->text[0]) return 0;
    if (it->type == T_APPS) {                  /* opens Apps; Return goes back to Utility */
        if (strcmp(it->menu, APPS_PARENT)) return 0;
    } else if (!it->exec[0] || it->exec[0] != '/') return 0;
    if (strcmp(it->menu, APPS_MENU) && (!strstr(it->menu, ".xml") || strchr(it->menu, '/'))) return 0;
    if (it->type == T_CHOOSE && it->nunits < 2) return 0;
    if (it->type == T_CHOOSE && it->nvalues && it->nvalues != it->nunits) return 0;
    for (const char *p = it->text; *p; p++)
        if (*p == '<' || *p == '>' || *p == '&' || *p == '"') return 0;
    for (int u = 0; u < it->nunits; u++)
        for (const char *p = it->units[u]; *p; p++)
            if (*p == '<' || *p == '>' || *p == '&' || *p == '"') return 0;
    return 1;
}

/* the item with lists of its own, just as long as needed; 0: no memory */
static int item_keep(const struct ext_item *cur)
{
    struct ext_item *it = &g_items[g_nitems];
    size_t un = (size_t)cur->nunits * sizeof cur->units[0], vn = (size_t)cur->nvalues * sizeof cur->values[0];
    char *m = un + vn ? malloc(un + vn) : NULL;
    if (un + vn && !m) return 0;
    *it = *cur;
    it->units = (void *)m;
    it->values = m ? (void *)(m + un) : NULL;
    if (un) memcpy(it->units, cur->units, un);
    if (vn) memcpy(it->values, cur->values, vn);
    g_nitems++;
    return 1;
}

static void load_file(const char *path, const char *name)
{
    FILE *f = fopen(path, "re");
    if (!f) return;
    char line[320];
    struct ext_item cur; int have = 0, skip = 0, lineno = 0;
    char units[MAX_UNITS][24], values[MAX_UNITS][24];
#define FLUSH() do { \
        if (have && !skip) { \
            if (!item_ok(&cur)) mlog("%s: item \"%s\" ignored (incomplete)", name, cur.text); \
            else if (g_nitems >= MAX_ITEMS - 1 || !item_keep(&cur)) \
                mlog("%s: item \"%s\" ignored (too many: %d)", name, cur.text, g_nitems); \
        } have = 0; skip = 0; } while (0)
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *l = trim(line);
        if (!*l || *l == '#') continue;
        if (!strcmp(l, "item")) {
            FLUSH();
            memset(&cur, 0, sizeof cur);
            cur.units = units;
            cur.values = values;
            copy(cur.src, sizeof cur.src, name);
            have = 1;
            continue;
        }
        char *eq = strchr(l, '=');
        if (!have || !eq) { mlog("%s:%d: not understood", name, lineno); continue; }
        *eq = 0;
        char *k = trim(l), *v = trim(eq + 1);
        if (!strcmp(k, "menu")) copy(cur.menu, sizeof cur.menu, v);
        else if (!strcmp(k, "text")) copy(cur.text, sizeof cur.text, v);
        else if (!strcmp(k, "type")) {
            if (!strcmp(v, "button")) cur.type = T_BUTTON;
            else if (!strcmp(v, "choose")) cur.type = T_CHOOSE;
            else if (!strcmp(v, "apps")) cur.type = T_APPS;
            else { mlog("%s:%d: unknown type %s", name, lineno, v); skip = 1; }
        }
        else if (!strcmp(k, "units")) cur.nunits = split_list(v, cur.units, MAX_UNITS);
        else if (!strcmp(k, "values")) cur.nvalues = split_list(v, cur.values, MAX_UNITS);
        else if (!strcmp(k, "state")) {
            char *sp = strchr(v, ' ');
            if (sp) { *sp = 0; copy(cur.state_key, sizeof cur.state_key, trim(sp + 1)); }
            copy(cur.state_file, sizeof cur.state_file, v);
        }
        else if (!strcmp(k, "default")) copy(cur.state_default, sizeof cur.state_default, v);
        else if (!strcmp(k, "exec")) copy(cur.exec, sizeof cur.exec, v);
        else if (!strcmp(k, "feature")) { if (!feature_on(v)) skip = 1; }
        else mlog("%s:%d: unknown key %s", name, lineno, k);
    }
    FLUSH();
#undef FLUSH
    fclose(f);
}

static int cmp_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void load_dir(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    char *names[64]; int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 64) {
        size_t l = strlen(e->d_name);
        if (l > 5 && !strcmp(e->d_name + l - 5, ".menu")) names[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, n, sizeof *names, cmp_names);
    for (int i = 0; i < n; i++) {
        if (!names[i]) continue;
        char path[160];
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        load_file(path, names[i]);
        free(names[i]);
    }
}

/* ------------------------------------------------------------ Apps menu */
static int g_apps = -1;                /* -1 not checked yet, 0 off, 1 on */
static int g_has_apps;                 /* an item opens Apps */
static int g_apps_host, g_apps_parent; /* menu resource ids */

/* after loading: phoenix's Return item goes last in Apps */
static void apps_loaded(void)
{
    int napps = 0, nitems = 0;
    for (int i = 0; i < g_nitems; i++) {
        if (g_items[i].type == T_APPS) napps++;
        else if (!strcmp(g_items[i].menu, APPS_MENU)) nitems++;
    }
    if (!napps) {
        if (nitems) mlog("%d item(s) for the Apps menu, but no item opens it", nitems);
        return;
    }
    if (g_nitems >= MAX_ITEMS) { mlog("apps: no room for Return: no Apps menu"); g_apps = 0; return; }
    g_has_apps = 1;
    struct ext_item *r = &g_items[g_nitems++];
    memset(r, 0, sizeof *r);
    copy(r->menu, sizeof r->menu, APPS_MENU);
    copy(r->text, sizeof r->text, "Return");   /* the log's name; shown: phoenix's @string/ret */
    copy(r->src, sizeof r->src, "menuext.c");
    r->type = T_RETURN;
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* resource id of menu file `name` ("@menu/NAME" is phoenix's form), checked
 * back through its file name; -1 if there is none */
static int res_menu(void *res, const char *name)
{
    char key[64];
    snprintf(key, sizeof key, "@menu/%s", name);
    int id = A.res_id(res, key);
    const char *n = id != -1 ? A.menu_name(res, id) : NULL;
    return n && !strcmp(n, name) ? id : -1;
}

/* phoenix's label of its Return items, in the current language */
static const char *ret_text(void)
{
    void *res = A.get_res();
    int id = res ? A.res_id(res, "@string/ret") : -1;
    return id != -1 ? A.res_str(res, id) : NULL;
}

/* once, the first time Apps is needed: phoenix and libanolis as expected? */
static int apps_ready(void)
{
    if (g_apps >= 0) return g_apps;
    g_apps = 0;
    uint32_t h1 = fnv1a(P_MENU_OPEN, P_MENU_OPEN_N), h2 = fnv1a(P_UTIL_SYNC, P_UTIL_SYNC_N);
    if (h1 != P_MENU_OPEN_H || h2 != P_UTIL_SYNC_H) {
        mlog("apps: phoenix's menu_open/Utility sync are not the known code (%08x %08x): no Apps menu",
             (unsigned)h1, (unsigned)h2);
        phook_report("apps", "stock", "phoenix's menu_open / Utility sync code differs (FNV-1a)");
        return 0;
    }
    if (!LOOKUP(get_res, "get_anolis_default_res") ||
        !LOOKUP(res_id, "anolis_res_default_get_res_id_by_str") ||
        !LOOKUP(menu_name, "anolis_res_default_get_menu_name") ||
        !LOOKUP(res_str, "anolis_res_default_get_str")) {
        mlog("apps: libanolis resource functions missing: no Apps menu");
        phook_report("apps", "stock", "libanolis resource functions missing");
        return 0;
    }
    void *res = A.get_res();
    g_apps_host = res ? res_menu(res, APPS_HOST) : -1;
    g_apps_parent = res ? res_menu(res, APPS_PARENT) : -1;
    const char *rt = ret_text();
    if (g_apps_host == -1 || g_apps_parent == -1 || !rt) {
        mlog("apps: menu resources not found (%s %d, %s %d, Return %s): no Apps menu",
             APPS_HOST, g_apps_host, APPS_PARENT, g_apps_parent, rt ? "ok" : "missing");
        phook_report("apps", "stock", "phoenix's menu resources not found");
        return 0;
    }
    mlog("apps: on (%s 0x%x hosts Apps, %s 0x%x, Return \"%s\")",
         APPS_HOST, (unsigned)g_apps_host, APPS_PARENT, (unsigned)g_apps_parent, rt);
    phook_report("apps", "on", "Utility > Apps");
    g_apps = 1;
    return 1;
}

/* once per phoenix run */
static int ext_on(void)
{
    if (g_state >= 0) return g_state;
    g_state = 0;
    if (!phook_in_phoenix()) return 0;
    mkdir(RUN_DIR, 0755);
    char v[16];
    if (kv_get(MAIN_CONF, "NATIVE_MENU", v, sizeof v) == 1 && v[0] == '0') {
        mlog("NATIVE_MENU=0: phoenix menus left stock");
        phook_report("menus", "off", "NATIVE_MENU=0 in dsomod.conf");
        return 0;
    }
    g_debug = kv_get(MAIN_CONF, "NATIVE_MENU_DEBUG", v, sizeof v) == 1 && v[0] == '1';
    if (!api_ok()) {
        mlog("libanolis functions missing: off");
        phook_report("menus", "stock", "libanolis menu functions missing");
        return 0;
    }
    for (unsigned i = 0; i < sizeof MENU_DIRS / sizeof *MENU_DIRS; i++) load_dir(MENU_DIRS[i]);
    apps_loaded();
    mlog("%d item(s) loaded", g_nitems);
    {
        char d[48];
        snprintf(d, sizeof d, "%d item(s) from menu.d", g_nitems);
        phook_report("menus", g_nitems > 0 ? "on" : "off", d);
    }
    g_state = g_nitems > 0 || g_debug;
    return g_state;
}

/* ------------------------------------------------------------ XML */
static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static int read_all(const char *path, char **out, size_t *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t cap = 65536, n = 0;
    char *b = malloc(cap + 1);
    if (!b) { close(fd); return -1; }
    for (;;) {
        ssize_t r = read(fd, b + n, cap - n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += r;
        if (n == cap) { close(fd); free(b); return -1; }   /* not a menu file */
    }
    close(fd);
    b[n] = 0;
    *out = b; *len = n;
    return 0;
}

/* writes the menu file with this menu's items appended; 0 = use *dst.
 * APPS_HOST is not merged: it becomes the Apps menu, written from scratch. */
static int merge_menu(const char *path, char *dst, size_t dstn)
{
    if (!strstr(path, "res/menu/")) return -1;
    const char *name = base_name(path);
    int host = !strcmp(name, APPS_HOST);
    if (host && !apps_ready()) return -1;
    g_npend = 0;
    for (int i = 0; i < g_nitems; i++) {
        if (strcmp(g_items[i].menu, host ? APPS_MENU : name)) continue;
        if (g_items[i].type == T_APPS && !apps_ready()) continue;
        g_pend[g_npend++] = i;
    }
    if (!g_npend) return -1;

    char *src = NULL, *end = NULL; size_t len;
    if (!host) {
        if (read_all(path, &src, &len)) { g_npend = 0; return -1; }
        for (char *p = strstr(src, "</menu>"); p; p = strstr(p + 1, "</menu>")) end = p;
        if (!end) { mlog("%s: no </menu>, left stock", name); free(src); g_npend = 0; return -1; }
    }

    snprintf(dst, dstn, RUN_DIR "/%s", host ? "apps_menu.xml" : name);
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.new", dst);
    FILE *f = fopen(tmp, "we");
    if (!f) { free(src); g_npend = 0; return -1; }
    if (host) fprintf(f, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<menu text=\"%s\">\n", APPS_TITLE);
    else fwrite(src, 1, end - src, f);
    for (int k = 0; k < g_npend; k++) {
        const struct ext_item *it = &g_items[g_pend[k]];
        if (it->type == T_RETURN) {            /* as phoenix's own sub-menus end */
            fprintf(f, "\t<item id=\"@+id/dsomod_ext%d\" icon=\"@drawable/return_button\" "
                    "text=\"@string/ret\" focus=\"true\" type=\"choose_button\"/>\n", g_pend[k]);
        } else if (it->type == T_APPS) {       /* as phoenix's items that open a sub-menu */
            fprintf(f, "\t<item id=\"@+id/dsomod_ext%d\" text=\"%s\" type=\"menu_button\"/>\n",
                    g_pend[k], it->text);
        } else if (it->type == T_CHOOSE) {
            fprintf(f, "\t<item id=\"@+id/dsomod_ext%d\" text=\"%s\" type=\"choose_button\">\n",
                    g_pend[k], it->text);
            for (int u = 0; u < it->nunits; u++)
                fprintf(f, "\t\t<unit text=\"%s\"/>\n", it->units[u]);
            fprintf(f, "\t</item>\n");
        } else {
            fprintf(f, "\t<item id=\"@+id/dsomod_ext%d\" text=\"%s\" type=\"button\"/>\n",
                    g_pend[k], it->text);
        }
    }
    fputs(host ? "</menu>\n" : end, f);
    free(src);
    if (fclose(f) || rename(tmp, dst)) { g_npend = 0; return -1; }
    return 0;
}

const char *theme_skin(const char *path) HIDDEN;

void *util_xml_parser_create(const char *path)
{
    if (!LOOKUP(xml_create, "util_xml_parser_create")) return NULL;
    const char *skin = phook_in_phoenix() ? theme_skin(path) : NULL;   /* ptheme.c */
    if (skin) {
        void *p = A.xml_create(skin);
        if (p) return p;
    }
    char merged[128];
    /* the first build: Apps checked here (the builder has just used the
     * resources), so its log line comes before the menu's own lines */
    if (g_in_build && path && ext_on() && g_has_apps) apps_ready();
    if (g_in_build && path && ext_on() && g_debug) mlog("menu file %s", path);
    if (g_in_build && path && ext_on() && !merge_menu(path, merged, sizeof merged)) {
        void *p = A.xml_create(merged);
        if (p) return p;
        mlog("%s: merged copy failed to open, stock menu used", base_name(path));
        g_npend = 0;
    }
    return A.xml_create(path);
}

/* ------------------------------------------------------------ build */
static int unit_of_state(const struct ext_item *it)
{
    if (!it->state_file[0] || !it->state_key[0]) return -1;
    char v[64];
    int r = kv_get(it->state_file, it->state_key, v, sizeof v);
    if (r < 0) return 0;                       /* no file: first choice */
    if (r == 0) {
        if (!it->state_default[0]) return 0;
        copy(v, sizeof v, it->state_default);
    }
    for (int u = 0; u < it->nunits; u++) {
        const char *val = it->nvalues ? it->values[u] : it->units[u];
        if (!strcmp(v, val)) return u;
    }
    if (!it->nvalues && v[0] >= '0' && v[0] <= '9' && !v[1] && v[0] - '0' < it->nunits)
        return v[0] - '0';                     /* no values=: 0, 1, 2 ... */
    return 0;
}

static void forget_menu(void *menu)
{
    int j = 0;
    for (int i = 0; i < g_nlive; i++)
        if (g_live[i].menu != menu) g_live[j++] = g_live[i];
    g_nlive = j;
}

static void bind_items(void *menu)
{
    /* highest item number: ours are the last g_npend */
    int maxid = 0, miss = 0;
    for (int id = 1; id < 512 && miss < 32; id++) {
        if (A.item_by_id(menu, id)) { maxid = id; miss = 0; } else miss++;
    }
    int first = maxid - g_npend + 1;
    if (g_debug) mlog("  %d items, dsomod's from %d", maxid, first);
    if (first < 1) { mlog("menu numbering not as expected: items inactive"); return; }
    void *items[MAX_ITEMS];
    for (int k = 0; k < g_npend; k++) {
        const struct ext_item *it = &g_items[g_pend[k]];
        items[k] = A.item_by_id(menu, first + k);
        const char *t = items[k] ? A.item_text(items[k]) : NULL;
        const char *want = it->type == T_RETURN ? ret_text() : it->text;
        if (!t || !want || strcmp(t, want)) {
            mlog("%s: item %d is \"%s\", expected \"%s\": items inactive",
                 it->menu, first + k, t ? t : "?", it->text);
            return;
        }
    }
    for (int k = 0; k < g_npend && g_nlive < (int)(sizeof g_live / sizeof *g_live); k++) {
        const struct ext_item *it = &g_items[g_pend[k]];
        int u = -1;
        if (it->type == T_CHOOSE) {
            u = unit_of_state(it);
            if (u >= 0) A.set_focus(items[k], u);
            if (g_debug && u >= 0) mlog("  %s = %s", it->text, it->units[u]);
        }
        A.set_id(items[k], EXT_ID + g_pend[k]);
        g_live[g_nlive].menu = menu;
        g_live[g_nlive].item = items[k];
        g_live[g_nlive].idx = g_pend[k];
        g_live[g_nlive].seen = u;
        g_nlive++;
    }
}

int anolis_menu_builder_build_with_rootpath(void *builder, int resid, void *menu, const char *root)
{
    if (!LOOKUP(build, "anolis_menu_builder_build_with_rootpath")) return -1;
    if (menu) forget_menu(menu);               /* it was reset: old items are gone */
    g_in_build = 1; g_npend = 0;
    int r = A.build(builder, resid, menu, root);
    g_in_build = 0;
    if (g_npend && r == 0 && menu) bind_items(menu);
    g_npend = 0;
    return r;
}

/* ------------------------------------------------------------ commands */
extern char **environ;

/* anolis_make_toast shows a toast for 1 s, phoenix's own as well:
 * anolis_make_msg ends with anolis_dialog_quit(toast, 1000). dsomod's
 * messages carry more (an address, a result), so while show() makes one the
 * delay is 2 s plus 40 ms a character, 2.5 to 5 s. */
static volatile int g_toast_ms;
typedef int (*dquit_t)(void *, int);
int anolis_dialog_quit(void *dlg, int ms)
{
    static dquit_t real;
    if (!real) real = (dquit_t)phook_real_fn("libanolis", "anolis_dialog_quit");
    if (g_toast_ms && ms == 1000) ms = g_toast_ms;
    return real ? real(dlg, ms) : -1;
}

static void show(char *msg)
{
    if (!msg || !*msg) return;
    /* one line: the toast shows nothing for text with a line break */
    char line[OUT_MAX + 64]; size_t n = 0;
    for (char *p = msg; *p && n + 4 < sizeof line; p++) {
        if (*p == '\n') { if (p[1]) { memcpy(line + n, " | ", 3); n += 3; } }
        else if (*p == '\r' || *p == '\t') line[n++] = ' ';
        else line[n++] = *p;
    }
    line[n] = 0;
    /* Never one or two characters alone: phoenix can hang. anolis_make_msg takes
     * the text's width at font size 18 for the box, then counts the lines with the
     * canvas's size of the moment. A menu item's message comes while that is
     * larger: one character does not fit the box, no line is ever finished and
     * the loop does not end (seen in the emulator with "2", 2026-12-12). */
    int chars = 0;
    for (size_t i = 0; i < n; i++) chars += (line[i] & 0xc0) != 0x80;
    if (chars < 3 && n + 3 < sizeof line) {
        memmove(line + 1, line, n);
        line[0] = '[';
        line[++n] = ']';
        line[++n] = 0;
    }
    int ms = 2000 + 40 * (int)n;
    g_toast_ms = ms < 2500 ? 2500 : ms > 5000 ? 5000 : ms;
    A.toast(line);
    g_toast_ms = 0;
}

/* runs argv[0] (absolute path), output -> out; returns exit status or -1 */
static int run_cmd(char *const argv[], char *out, size_t outn)
{
    char *envp[64]; int ne = 0;
    for (char **e = environ; e && *e && ne < 62; e++)
        if (strncmp(*e, "LD_PRELOAD=", 11)) envp[ne++] = *e;
    envp[ne] = NULL;

    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC)) return -1;
    pid_t pid = vfork();
    if (pid == 0) {
        /* the child shares memory with phoenix until execve: syscalls only */
        dup2(pfd[1], 1);
        dup2(pfd[1], 2);
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0 && nul != 0) { dup2(nul, 0); }
        for (int fd = 3; fd < 1024; fd++) close(fd);
        execve(argv[0], argv, envp);
        _exit(127);
    }
    close(pfd[1]);
    if (pid < 0) { close(pfd[0]); return -1; }

    size_t n = 0;
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int timeout = 0;
    for (;;) {
        clock_gettime(CLOCK_MONOTONIC, &t);
        long ms = (t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000;
        if (ms >= CMD_MS) { timeout = 1; break; }
        struct pollfd p = { pfd[0], POLLIN, 0 };
        int r = poll(&p, 1, CMD_MS - ms);
        if (r < 0 && errno == EINTR) continue;
        if (r == 0) continue;                  /* the time check above ends it */
        if (r < 0) break;
        char buf[256];
        ssize_t got = read(pfd[0], buf, sizeof buf);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;                   /* EOF: the command is done */
        for (ssize_t i = 0; i < got && n + 1 < outn; i++) out[n++] = buf[i];
    }
    close(pfd[0]);
    out[n] = 0;
    if (timeout) kill(pid, SIGKILL);
    int st = 0;
    pid_t w;
    do w = waitpid(pid, &st, 0); while (w < 0 && errno == EINTR);
    if (timeout) return -2;
    if (w < 0) return 0;                       /* reaped by phoenix's SIGCHLD handling */
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int run_item(int idx, void *item)
{
    const struct ext_item *it = &g_items[idx];
    char val[24] = "";
    if (it->type == T_CHOOSE) {
        int u = A.get_focus(item);
        if (u < 0 || u >= it->nunits) u = 0;
        copy(val, sizeof val, it->nvalues ? it->values[u] : it->units[u]);
    }
    /* argv: exec split at spaces, {} -> the chosen value */
    char line[256], *argv[MAX_ARGS + 1]; int ac = 0;
    copy(line, sizeof line, it->exec);
    char *save = NULL;
    for (char *p = strtok_r(line, " \t", &save); p && ac < MAX_ARGS; p = strtok_r(NULL, " \t", &save))
        argv[ac++] = !strcmp(p, "{}") ? val : p;
    argv[ac] = NULL;
    if (!ac) return 0;

    char out[OUT_MAX + 1];
    int rc = run_cmd(argv, out, sizeof out);
    char *msg = trim(out);
    mlog("%s / %s%s%s: exit %d", it->menu, it->text, val[0] ? " = " : "", val, rc);
    static char timed_out[] = "dsomod: command timed out", not_found[] = "dsomod: command not found";
    if (rc == -2) show(timed_out);
    else if (rc == 127 && !*msg) show(not_found);
    else show(msg);
    /* choice items show what really happened (the command may refuse); the
     * command may also change what other choice items of the menu show
     * (Arb Slot sets Arb Shape) */
    void *menu = NULL;
    for (int i = 0; i < g_nlive; i++)
        if (g_live[i].item == item) { menu = g_live[i].menu; break; }
    for (int i = 0; i < g_nlive; i++) {
        if (g_live[i].item != item && (!menu || g_live[i].menu != menu)) continue;
        const struct ext_item *o = &g_items[g_live[i].idx];
        if (o->type != T_CHOOSE) continue;
        int u = unit_of_state(o);
        if (u < 0) continue;
        g_live[i].seen = u;
        if (u != A.get_focus(g_live[i].item)) A.set_focus(g_live[i].item, u);
    }
    return 0;
}

/* ------------------------------------------------------------ messages */
#define TOAST_FILE "/tmp/dsomod-toast"   /* dsomod.h: "dsomod toast", watchdog.c */
#define MENU_SYNC  "/tmp/dsomod-menusync" /* dsomod.h MENU_SYNC_FILE, menu_sync() */

/* The choice items of the menus built so far follow their state files.
 * all = 0 (about once a second): only an item whose state file now gives
 * another choice than when it was last read. Whatever changed the file (the
 * console, the web page, SCPI, a job that ended) does not need to tell
 * anyone; and an item the user is changing right now (its
 * pop-up list) is left alone while its file stays the same.
 * all = 1 (menu_sync(), MENU_SYNC): every item shows its file's choice. */
static void sync_items(int all)
{
    void *drawn = NULL;
    for (int i = 0; i < g_nlive; i++) {
        const struct ext_item *o = &g_items[g_live[i].idx];
        if (o->type != T_CHOOSE) continue;
        int u = unit_of_state(o);
        if (u < 0 || (!all && u == g_live[i].seen)) continue;
        g_live[i].seen = u;
        if (u == A.get_focus(g_live[i].item)) continue;
        A.set_focus(g_live[i].item, u);
        if (g_debug) mlog("state: %s = %s", o->text, o->units[u]);
        /* set_focus only stores the choice: phoenix draws the menu again
         * after it changes one itself (anolis_widget_invalidate on the menu,
         * as phoenix's own handlers do). Without it the item shows the old
         * choice until something else draws the menu. */
        if (A.invalidate && g_live[i].menu != drawn) A.invalidate(drawn = g_live[i].menu);
    }
}

/* phook.c calls this for every frame phoenix draws (also in safe mode, and
 * with the scope stopped: phoenix keeps drawing). Once phoenix has drawn for
 * 8 s, about once a second: TOAST_FILE's text is shown as a toast and the
 * file removed (background jobs such as the watchdog and Quick Save tell the
 * user this way), and the choice items follow their state files (all of them
 * when MENU_SYNC is there; it is removed). */
HIDDEN void menuext_tick(void);
void menuext_tick(void)
{
    static struct timespec t0;
    static long last;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (!t0.tv_sec && !t0.tv_nsec) { t0 = t; return; }
    long ms = (t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000;
    if (ms < 8000 || ms - last < 1000) return;
    last = ms;
    if (g_nlive) sync_items(!unlink(MENU_SYNC));
    int fd = open(TOAST_FILE, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    char msg[OUT_MAX + 1];
    ssize_t n = read(fd, msg, sizeof msg - 1);
    close(fd);
    unlink(TOAST_FILE);
    if (n <= 0) return;
    msg[n] = 0;
    char *m = trim(msg);
    if (*m && LOOKUP(toast, "anolis_make_toast")) show(m);
}

/* ------------------------------------------------------------ status */
/* NATIVE_MENU_DEBUG=1: log phoenix changing the state of a dsomod item */
typedef void (*set_status_t)(void *, void *, int);
void anolis_menu_set_item_status(void *menu, void *item, int status)
{
    static set_status_t real;
    if (!real) real = (set_status_t)phook_real_fn("libanolis", "anolis_menu_set_item_status");
    if (g_debug)
        for (int i = 0; i < g_nlive; i++)
            if (g_live[i].item == item) mlog("phoenix sets %s to status %d", g_items[g_live[i].idx].text, status);
    if (real) real(menu, item, status);
}

/* ------------------------------------------------------------ pages */
/* NATIVE_MENU_DEBUG=1 logs the page shown (0 = first) after the page key
 * (anolis_menu_turn_page) and after phoenix puts a rebuilt menu back on the
 * page it was on (anolis_menu_turn_page_num): tests read it to find items. */
typedef void (*turn_t)(void *);
typedef void (*turn_num_t)(void *, int);
typedef int  (*get_page_t)(void *);
static get_page_t g_get_page;

static void log_page(void *menu)
{
    if (!g_debug || !menu) return;
    if (!g_get_page) g_get_page = (get_page_t)phook_real_fn("libanolis", "anolis_menu_get_page_num");
    if (g_get_page) mlog("page %d", g_get_page(menu));
}

void anolis_menu_turn_page(void *menu)
{
    static turn_t real;
    if (!real) real = (turn_t)phook_real_fn("libanolis", "anolis_menu_turn_page");
    if (real) real(menu);
    log_page(menu);
}

void anolis_menu_turn_page_num(void *menu, int n)
{
    static turn_num_t real;
    if (!real) real = (turn_num_t)phook_real_fn("libanolis", "anolis_menu_turn_page_num");
    if (real) real(menu, n);
    log_page(menu);
}

/* ------------------------------------------------------------ Apps: open, return */
typedef void (*sync_t)(void *, int);
typedef void (*menu_open_t)(void *, int, sync_t);

/* phoenix calls this after it built Apps, and again when something asks it
 * to show the current menu's values once more (menu_refresh_current, e.g.
 * after an SCPI command): the choice items follow their state files */
static void apps_sync(void *activity, int resid)
{
    (void)activity; (void)resid;
    for (int i = 0; i < g_nlive; i++) {
        const struct ext_item *o = &g_items[g_live[i].idx];
        if (o->type != T_CHOOSE || strcmp(o->menu, APPS_MENU)) continue;
        int u = unit_of_state(o);
        if (u < 0) continue;
        g_live[i].seen = u;
        if (u != A.get_focus(g_live[i].item)) A.set_focus(g_live[i].item, u);
    }
}

/* the Apps item (to_apps) or Apps' Return: phoenix's menu_open, as its own
 * items that open a sub-menu and their Return items do */
static int apps_go(void *activity, void *menu, int to_apps)
{
    /* phoenix's activity holds the side menu at +4 (menu_open uses it) */
    if (g_apps != 1 || !activity || *(void **)((char *)activity + 4) != menu) {
        mlog("apps: not the side menu phoenix expects: nothing done");
        return 0;
    }
    menu_open_t open = (menu_open_t)(uintptr_t)P_MENU_OPEN;
    mlog("apps: %s", to_apps ? "open" : "return to Utility");
    if (to_apps) open(activity, g_apps_host, apps_sync);
    else open(activity, g_apps_parent, (sync_t)(uintptr_t)P_UTIL_SYNC);
    return 0;
}

/* ------------------------------------------------------------ selection */
/* One trampoline per menu, so each knows which phoenix callback it stands for */
#define NSLOT 16
static struct { void *menu; sel_t orig; } g_slot[NSLOT];
static int dispatch(int s, void *activity, void *item)
{
    for (int i = 0; i < g_nlive; i++)
        if (g_live[i].item == item && g_live[i].menu == g_slot[s].menu) {
            int t = g_items[g_live[i].idx].type;
            if (t == T_APPS || t == T_RETURN) return apps_go(activity, g_slot[s].menu, t == T_APPS);
            return run_item(g_live[i].idx, item);
        }
    return g_slot[s].orig ? g_slot[s].orig(activity, item) : 0;
}
#define TRAMP(n) static int tramp##n(void *a, void *i) { return dispatch(n, a, i); }
TRAMP(0) TRAMP(1) TRAMP(2) TRAMP(3) TRAMP(4) TRAMP(5) TRAMP(6) TRAMP(7)
TRAMP(8) TRAMP(9) TRAMP(10) TRAMP(11) TRAMP(12) TRAMP(13) TRAMP(14) TRAMP(15)
static const sel_t g_tramp[NSLOT] = { tramp0, tramp1, tramp2, tramp3, tramp4, tramp5, tramp6, tramp7,
                                      tramp8, tramp9, tramp10, tramp11, tramp12, tramp13, tramp14, tramp15 };

static sel_t orig_of(sel_t fn)
{
    for (int s = 0; s < NSLOT; s++) if (fn == g_tramp[s]) return g_slot[s].orig;
    return fn;
}

void anolis_menu_set_on_options_item_selected(void *menu, sel_t fn)
{
    if (!LOOKUP(set_sel, "anolis_menu_set_on_options_item_selected")) return;
    fn = orig_of(fn);
    if (!menu || !fn || !ext_on()) { A.set_sel(menu, fn); return; }
    int s, free_s = -1;
    for (s = 0; s < NSLOT && g_slot[s].menu != menu; s++)
        if (!g_slot[s].menu && free_s < 0) free_s = s;
    if (s == NSLOT) s = free_s;
    if (s < 0) { A.set_sel(menu, fn); return; }   /* no slot: this menu stays stock */
    g_slot[s].menu = menu;
    g_slot[s].orig = fn;
    A.set_sel(menu, g_tramp[s]);
}
