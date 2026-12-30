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
 * Own menus (Apps, System, Spectrum): side menus of dsomod's own, each opened
 * by an item of type "menu" with "open = NAME" (in Utility or in another own
 * menu). A menu's items are the ones with "menu = NAME", in load order, and
 * phoenix's own Return item last, which goes back to the menu of the item
 * that opens it. They live in two phoenix menu resources that phoenix itself
 * never opens (HOSTS: no phoenix code reads their ids; they belong to a
 * multimeter and a recorder that these scopes do not have); when the builder
 * opens such a file, util_xml_parser_create() serves the XML of the own menu
 * that was asked for last. Two, because menu_open() does not build the menu
 * again when the id is the one shown already: an own menu opened from an own
 * menu takes the other one.
 * Opening it, and going back, goes through phoenix's own menu_open(), as
 * phoenix's sub-menus (Pass/Fail, Calibrate) do: phoenix keeps the id of
 * the menu shown, and the Utility key builds Utility again only when that
 * id is not Utility's. A rebuild with libanolis functions alone would leave
 * the id at Utility's: the Utility key would keep showing the own menu and run
 * Utility's sync on its items. So two phoenix 20250418 functions are called
 * by address, menu_open and Utility's sync (what phoenix's Return items in
 * Utility's sub-menus call); both are checked byte for byte (a hash of their
 * code) first, and with any other phoenix the items that open them are not shown.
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
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>                 /* mkdir */
#include <sys/wait.h>
#include "menud.h"
#include "menuxml.h"
#include "phook_ui.h"

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;

#define MAIN_CONF   "/etc/dsomod/dsomod.conf"
#define RUN_DIR     "/tmp/dsomod-menuext"
#define LOG_FILE    RUN_DIR "/log"

#define MAX_ITEMS   160            /* dsomod's own: about 125 with every optional
                                    * feature on; the rest for mods and plugins */
#define CMD_MS      3000
#define OUT_MAX     400
#define EXT_ID      0x6d00             /* dsomod item n gets EXT_ID + n */

/* the own menus (OWN_PARENT: menud.h): never opened by phoenix (see above) */
static const char *const HOSTS[2] = { "dmm_menu.xml", "recorder_wave_setting_menu.xml" };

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

static struct ext_item g_items[MAX_ITEMS];
static int g_nitems, g_state = -1;     /* -1 not loaded, 0 off, 1 on */
static int g_debug;                    /* NATIVE_MENU_DEBUG=1: log every menu built */

/* the items of the menu file being built right now */
static int g_in_build, g_pend[MAX_ITEMS], g_npend;
/* the items of that file in their order: -1 one of phoenix's, k: g_pend[k] */
#define MAX_PLAN 128
static int g_plan[MAX_PLAN], g_nplan, g_moved;    /* g_moved: one of dsomod's stands before one of phoenix's */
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

/* an item of a menu.d file: kept, unless its feature is off */
static void add_item(const struct ext_item *cur)
{
    if (cur->off) return;
    if (g_nitems >= MAX_ITEMS - 1 || !item_keep(cur))
        mlog("%s: item \"%s\" ignored (too many: %d)", cur->src, cur->text, g_nitems);
}

/* ------------------------------------------------------------ own menus */
static int g_apps = -1;                /* -1 not checked yet, 0 off, 1 on */
static int g_host_id[2], g_apps_parent;        /* menu resource ids */
static int g_host_menu[2] = { -1, -1 }, g_host;        /* the own menu each host stands for; the host shown last */
static struct { int opener; } g_own[8];        /* the item that opens it: name, title, where Return goes */
static int g_nown;

static int own_find(const char *name)
{
    for (int i = 0; i < g_nown; i++)
        if (!strcmp(g_items[g_own[i].opener].open, name)) return i;
    return -1;
}

/* after loading: which own menus there are (one whose opener is missing is
 * not reachable; an empty one has no opener), and phoenix's Return item last
 * in each */
static void own_loaded(void)
{
    int n = g_nitems, warned = 0;
    for (int i = 0; i < n; i++) {
        if (g_items[i].type != T_MENU) continue;
        int has = 0;
        for (int k = 0; k < n; k++) has += !strcmp(g_items[k].menu, g_items[i].open);
        int old = own_find(g_items[i].open) >= 0;
        if (old || !has || g_nown >= (int)(sizeof g_own / sizeof *g_own) || g_nitems >= MAX_ITEMS) {
            mlog("%s: item \"%s\" ignored (%s)", g_items[i].src, g_items[i].text,
                 old ? "another item opens this menu" : has ? "too many" : "its menu has no items");
            g_items[i].menu[0] = 0;            /* matches no menu */
            continue;
        }
        g_own[g_nown++].opener = i;
        struct ext_item *r = &g_items[g_nitems++];
        memset(r, 0, sizeof *r);
        md_copy(r->menu, sizeof r->menu, g_items[i].open);
        md_copy(r->text, sizeof r->text, "Return");   /* the log's name; shown: phoenix's @string/ret */
        md_copy(r->src, sizeof r->src, "menuext.c");
        r->type = T_RETURN;
    }
    for (int i = 0; i < n; i++)
        if (md_own(g_items[i].menu) && own_find(g_items[i].menu) < 0 && !warned++)
            mlog("item \"%s\" is for the menu %s, but no item opens that", g_items[i].text, g_items[i].menu);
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

/* once, the first time an own menu is needed: phoenix and libanolis as expected? */
static int apps_ready(void)
{
    if (g_apps >= 0) return g_apps;
    g_apps = 0;
    uint32_t h1 = fnv1a(P_MENU_OPEN, P_MENU_OPEN_N), h2 = fnv1a(P_UTIL_SYNC, P_UTIL_SYNC_N);
    if (h1 != P_MENU_OPEN_H || h2 != P_UTIL_SYNC_H) {
        mlog("apps: phoenix's menu_open/Utility sync are not the known code (%08x %08x): no Apps, no System",
             (unsigned)h1, (unsigned)h2);
        phook_report("apps", "stock", "phoenix's menu_open / Utility sync code differs (FNV-1a)");
        return 0;
    }
    if (!LOOKUP(get_res, "get_anolis_default_res") ||
        !LOOKUP(res_id, "anolis_res_default_get_res_id_by_str") ||
        !LOOKUP(menu_name, "anolis_res_default_get_menu_name") ||
        !LOOKUP(res_str, "anolis_res_default_get_str")) {
        mlog("apps: libanolis resource functions missing: no Apps, no System");
        phook_report("apps", "stock", "libanolis resource functions missing");
        return 0;
    }
    void *res = A.get_res();
    for (int h = 0; h < 2; h++) g_host_id[h] = res ? res_menu(res, HOSTS[h]) : -1;
    g_apps_parent = res ? res_menu(res, OWN_PARENT) : -1;
    const char *rt = ret_text();
    if (g_host_id[0] == -1 || g_host_id[1] == -1 || g_apps_parent == -1 || !rt) {
        mlog("apps: menu resources not found (%s %d, %s %d, %s %d, Return %s): no Apps, no System",
             HOSTS[0], g_host_id[0], HOSTS[1], g_host_id[1], OWN_PARENT, g_apps_parent, rt ? "ok" : "missing");
        phook_report("apps", "stock", "phoenix's menu resources not found");
        return 0;
    }
    char names[48] = "";
    for (int i = 0; i < g_nown; i++)
        snprintf(names + strlen(names), sizeof names - strlen(names), "%s%s", i ? ", " : "", g_items[g_own[i].opener].text);
    mlog("apps: on (%s 0x%x, %s 0x%x host %s; %s 0x%x, Return \"%s\")", HOSTS[0], (unsigned)g_host_id[0],
         HOSTS[1], (unsigned)g_host_id[1], names, OWN_PARENT, (unsigned)g_apps_parent, rt);
    phook_report("apps", "on", names);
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
    if (md_kv(MAIN_CONF, "NATIVE_MENU", v, sizeof v) == 1 && v[0] == '0') {
        mlog("NATIVE_MENU=0: phoenix menus left stock");
        phook_report("menus", "off", "NATIVE_MENU=0 in dsomod.conf");
        return 0;
    }
    g_debug = md_kv(MAIN_CONF, "NATIVE_MENU_DEBUG", v, sizeof v) == 1 && v[0] == '1';
    if (!api_ok()) {
        mlog("libanolis functions missing: off");
        phook_report("menus", "stock", "libanolis menu functions missing");
        return 0;
    }
    md_load(add_item, mlog);
    own_loaded();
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

static void write_item(FILE *f, int k)
{
    const struct ext_item *it = &g_items[g_pend[k]];
    if (it->type == T_RETURN) {                /* as phoenix's own sub-menus end */
        fprintf(f, "\t<item id=\"@+id/dsomod_ext%d\" icon=\"@drawable/return_button\" "
                "text=\"@string/ret\" focus=\"true\" type=\"choose_button\"/>\n", g_pend[k]);
    } else if (it->type == T_MENU) {           /* as phoenix's items that open a sub-menu */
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

/* writes the menu file with this menu's items added; 0 = use *dst.
 * An item goes after phoenix's own N-th item with "after = N", otherwise at
 * the end; g_plan says where each one went (bind_items gives phoenix's
 * items their numbers back). A host is not merged: it becomes an own menu,
 * written from scratch. */
static int merge_menu(const char *path, char *dst, size_t dstn)
{
    if (!strstr(path, "res/menu/")) return -1;
    const char *name = base_name(path);
    int m = !strcmp(name, HOSTS[0]) ? g_host_menu[0] : !strcmp(name, HOSTS[1]) ? g_host_menu[1] : -1, host = m >= 0;
    const struct ext_item *own = host ? &g_items[g_own[m].opener] : NULL;
    g_npend = 0; g_nplan = 0; g_moved = 0;
    for (int i = 0; i < g_nitems; i++) {
        if (strcmp(g_items[i].menu, host ? own->open : name)) continue;
        if (g_items[i].type == T_MENU && !apps_ready()) continue;
        g_pend[g_npend++] = i;
    }
    if (!g_npend) return -1;

    char *src = NULL, *end = NULL; size_t len;
    const char *at[64];
    int nstock = 0;
    if (!host) {
        if (read_all(path, &src, &len)) { g_npend = 0; return -1; }
        for (char *p = strstr(src, "</menu>"); p; p = strstr(p + 1, "</menu>")) end = p;
        if (!end) { mlog("%s: no </menu>, left stock", name); free(src); g_npend = 0; return -1; }
        nstock = stock_items(src, end, at, 64);
        if (nstock > 64 || nstock + g_npend > MAX_PLAN) {
            mlog("%s: %d items, left stock", name, nstock);
            free(src); g_npend = 0; return -1;
        }
    }

    if (host) snprintf(dst, dstn, RUN_DIR "/%s_menu.xml", own->open);
    else snprintf(dst, dstn, RUN_DIR "/%s", name);
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.new", dst);
    FILE *f = fopen(tmp, "we");
    if (!f) { free(src); g_npend = 0; return -1; }
    if (host) fprintf(f, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<menu text=\"%s\">\n", own->text);
    const char *p = src;
    for (int i = 0; i <= nstock; i++) {        /* before phoenix's item i (at the end: i = nstock) */
        const char *stop = i < nstock ? at[i] : end;
        if (p) fwrite(p, 1, (size_t)(stop - p), f);
        p = stop;
        for (int k = 0; k < g_npend; k++) {
            int a = g_items[g_pend[k]].after1 - 1;           /* -1: at the end */
            if ((a < 0 || a > nstock ? nstock : a) != i) continue;
            write_item(f, k);
            g_plan[g_nplan++] = k;
            g_moved |= i < nstock;
        }
        if (i < nstock) g_plan[g_nplan++] = -1;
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
    /* the first build: the own menus checked here (the builder has just used the
     * resources), so the log line comes before the menu's own lines */
    if (g_in_build && path && ext_on() && g_nown) apps_ready();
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
static void forget_menu(void *menu)
{
    int j = 0;
    for (int i = 0; i < g_nlive; i++)
        if (g_live[i].menu != menu) g_live[j++] = g_live[i];
    g_nlive = j;
}

static const char *want_text(const struct ext_item *it)
{
    return it->type == T_RETURN ? ret_text() : it->text;
}

/* The builder numbered the items in file order. phoenix's get the numbers
 * they have in the stock file again (one behind items of dsomod's has
 * moved up by them), dsomod's get EXT_ID + n. Each of dsomod's must be
 * where g_plan says, with its text; if not, nothing of dsomod's works in
 * this menu and phoenix's are told apart from them by the texts.
 * Where all of dsomod's are at the end, phoenix's need not be counted right:
 * dsomod's are the last ones. */
static void bind_items(void *menu)
{
    int maxid = 0, miss = 0;
    for (int id = 1; id < 512 && miss < 32; id++) {
        if (A.item_by_id(menu, id)) { maxid = id; miss = 0; } else miss++;
    }
    if (g_debug) mlog("  %d items, %d of dsomod's", maxid, g_npend);
    void *all[MAX_PLAN];
    if (maxid != g_nplan && !g_moved && maxid >= g_npend && maxid <= MAX_PLAN) {
        mlog("menu with %d items, %d planned: dsomod's are the last %d", maxid, g_nplan, g_npend);
        g_nplan = maxid;
        for (int i = 0; i < maxid; i++) g_plan[i] = i < maxid - g_npend ? -1 : i - (maxid - g_npend);
    }
    int n = maxid < MAX_PLAN ? maxid : MAX_PLAN, ok = maxid == g_nplan;
    for (int id = 1; id <= n; id++) all[id - 1] = A.item_by_id(menu, id);
    for (int i = 0; ok && i < g_nplan; i++) {
        if (!all[i]) { ok = 0; break; }
        if (g_plan[i] < 0) continue;
        const struct ext_item *it = &g_items[g_pend[g_plan[i]]];
        const char *t = A.item_text(all[i]), *want = want_text(it);
        if (!t || !want || strcmp(t, want)) {
            mlog("%s: item %d is \"%s\", expected \"%s\": items inactive", it->menu, i + 1, t ? t : "?", it->text);
            ok = 0;
        }
    }
    if (!ok) {
        if (maxid != g_nplan) mlog("menu numbering not as expected (%d items, %d planned): items inactive", maxid, g_nplan);
        if (!g_moved) return;                  /* phoenix's are first: their numbers are right */
        int stock = 0, k = 0;                  /* by the texts, in order */
        for (int i = 0; i < n; i++) {
            if (!all[i]) continue;
            const char *t = A.item_text(all[i]);
            while (k < g_nplan && g_plan[k] < 0) k++;
            const char *want = k < g_nplan ? want_text(&g_items[g_pend[g_plan[k]]]) : NULL;
            if (t && want && !strcmp(t, want)) { A.set_id(all[i], EXT_ID + g_pend[g_plan[k]]); k++; }
            else A.set_id(all[i], ++stock);
        }
        return;
    }
    for (int i = 0, stock = 0; i < g_nplan; i++)
        if (g_plan[i] < 0) A.set_id(all[i], ++stock);
    for (int i = 0; i < g_nplan && g_nlive < (int)(sizeof g_live / sizeof *g_live); i++) {
        if (g_plan[i] < 0) continue;
        int idx = g_pend[g_plan[i]];
        const struct ext_item *it = &g_items[idx];
        int u = -1;
        if (it->type == T_CHOOSE) {
            u = md_unit(it);
            if (u >= 0) A.set_focus(all[i], u);
            if (g_debug && u >= 0) mlog("  %s = %s", it->text, it->units[u]);
        }
        A.set_id(all[i], EXT_ID + idx);
        g_live[g_nlive].menu = menu;
        g_live[g_nlive].item = all[i];
        g_live[g_nlive].idx = idx;
        g_live[g_nlive].seen = u;
        g_nlive++;
    }
}

int anolis_menu_builder_build_with_rootpath(void *builder, int resid, void *menu, const char *root)
{
    if (!LOOKUP(build, "anolis_menu_builder_build_with_rootpath")) return -1;
    if (menu) forget_menu(menu);               /* it was reset: old items are gone */
    g_in_build = 1; g_npend = 0; g_nplan = 0;
    int r = A.build(builder, resid, menu, root);
    g_in_build = 0;
    if (g_npend && r == 0 && menu) bind_items(menu);
    g_npend = 0; g_nplan = 0;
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
        md_copy(val, sizeof val, md_value(it, u));
    }
    char line[256], *argv[MAX_ARGS + 1];
    int ac = md_argv(it, val, line, argv);
    if (!ac) return 0;

    char out[OUT_MAX + 1];
    int rc = run_cmd(argv, out, sizeof out);
    char *msg = md_trim(out);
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
        int u = md_unit(o);
        if (u < 0) continue;
        g_live[i].seen = u;
        if (u != A.get_focus(g_live[i].item)) A.set_focus(g_live[i].item, u);
    }
    return 0;
}

/* ------------------------------------------------------------ messages */
#define TOAST_FILE "/tmp/dsomod-toast"   /* dsomod.h: "dsomod toast", watchdog.c */
#define MENU_SYNC  "/tmp/dsomod-menusync" /* dsomod.h MENU_SYNC_FILE, menu_sync() */

/* a state file gives another choice than when it was last read? (from the draw
 * task: looks only, nothing of phoenix's is touched) */
static int sync_due(void)
{
    for (int i = 0; i < g_nlive; i++) {
        const struct ext_item *o = &g_items[g_live[i].idx];
        int u = o->type == T_CHOOSE ? md_unit(o) : -1;
        if (u >= 0 && u != g_live[i].seen) return 1;
    }
    return 0;
}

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
        int u = md_unit(o);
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

/* a message from another part of nograb.so: shown after the next menuext_tick */
static char g_say[160];
static volatile int g_said, g_sync_all;
HIDDEN void menuext_say(const char *msg);
HIDDEN void menuext_say(const char *msg)
{
    md_copy(g_say, sizeof g_say, msg);
    __sync_synchronize();
    g_said = 1;
}

/* in the windows' thread (phook_ui.h) */
HIDDEN void menuext_ui(void)
{
    int all = g_sync_all;
    g_sync_all = 0;
    if (g_nlive) sync_items(all);
    if (g_said) {
        char m[sizeof g_say];
        g_said = 0;
        __sync_synchronize();
        md_copy(m, sizeof m, g_say);
        if (LOOKUP(toast, "anolis_make_toast")) show(m);
    }
    int fd = open(TOAST_FILE, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    char msg[OUT_MAX + 1];
    ssize_t n = read(fd, msg, sizeof msg - 1);
    close(fd);
    unlink(TOAST_FILE);
    if (n <= 0) return;
    msg[n] = 0;
    char *m = md_trim(msg);
    if (*m && LOOKUP(toast, "anolis_make_toast")) show(m);
}

/* phook.c calls this for every frame phoenix draws (also in safe mode, and
 * with the scope stopped: phoenix keeps drawing). Once phoenix has drawn for
 * 8 s, about once a second: TOAST_FILE's text is shown as a toast and the
 * file removed (background jobs such as the watchdog and Quick Save tell the
 * user this way), and the choice items follow their state files (all of them
 * when MENU_SYNC is there; it is removed). Here it is only seen that there is
 * something to do: phoenix's windows are not this thread's (phook_ui.h). */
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
    if (g_nlive && !unlink(MENU_SYNC)) g_sync_all = 1;
    if (!g_sync_all && !g_said && access(TOAST_FILE, F_OK) && !sync_due()) return;
    if (!phook_ui(UI_MENUS)) menuext_ui();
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

/* ------------------------------------------------------------ own menus: open, return */
typedef void (*sync_t)(void *, int);
typedef void (*menu_open_t)(void *, int, sync_t);

/* phoenix calls this after it built an own menu, and again when something asks it
 * to show the current menu's values once more (menu_refresh_current, e.g.
 * after an SCPI command): the choice items follow their state files */
static void apps_sync(void *activity, int resid)
{
    (void)activity; (void)resid;
    for (int i = 0; i < g_nlive; i++) {
        const struct ext_item *o = &g_items[g_live[i].idx];
        if (o->type != T_CHOOSE || !md_own(o->menu)) continue;
        int u = md_unit(o);
        if (u < 0) continue;
        g_live[i].seen = u;
        if (u != A.get_focus(g_live[i].item)) A.set_focus(g_live[i].item, u);
    }
}

/* an item that opens an own menu, or its Return: phoenix's menu_open, as its
 * own items that open a sub-menu and their Return items do */
static int own_go(void *activity, void *menu, const struct ext_item *it)
{
    int from = it->type == T_RETURN ? own_find(it->menu) : -1;
    const char *to = it->type == T_MENU ? it->open : from >= 0 ? g_items[g_own[from].opener].menu : "";
    int own = own_find(to);
    /* phoenix's activity holds the side menu at +4 (menu_open uses it) */
    if (g_apps != 1 || !activity || *(void **)((char *)activity + 4) != menu) {
        mlog("apps: not the side menu phoenix expects: nothing done");
        return 0;
    }
    menu_open_t open = (menu_open_t)(uintptr_t)P_MENU_OPEN;
    if (it->type == T_MENU) mlog("%s: open", to);
    else mlog("%s: return to %s", it->menu, own < 0 ? "Utility" : to);
    if (own >= 0) {
        g_host = md_own(it->menu) ? !g_host : 0;
        g_host_menu[g_host] = own;
        open(activity, g_host_id[g_host], apps_sync);
    }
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
            const struct ext_item *it = &g_items[g_live[i].idx];
            if (it->type == T_MENU || it->type == T_RETURN) return own_go(activity, g_slot[s].menu, it);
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
