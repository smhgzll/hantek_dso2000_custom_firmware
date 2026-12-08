/* plugin.c - plugins (experimental feature PLUGINS, docs/PLUGINS.md).
 *
 *   dsomod plugin [list]               the plugins, on or off, and their problems
 *   dsomod plugin info NAME            one plugin's manifest and parts
 *   dsomod plugin install FILE.tar|DIR [--enable]   install or upgrade one
 *   dsomod plugin remove NAME          uninstall one
 *   dsomod plugin enable|disable NAME  turn one on or off
 *   dsomod plugin event EVENT [ARG]    run the plugins' event handlers (in the
 *                                      background; dsomod calls it itself)
 *   dsomod plugin scpi COMMAND         a :PLUGin:NAME:... command, as port 5025 does
 *   dsomod plugin measure 0|1          Measure > Plugin Meas: the plugins'
 *                                      measurements in the wave area
 *   dsomod plugin run [--bg]           that, in the foreground
 *
 * A plugin is a folder /etc/dsomod/plugins/NAME with a manifest, plugin.conf
 * (NAME, VERSION, TITLE, DESCRIPTION, AUTHOR, DSOMOD, REQUIRES, EVENTS), and
 * any of these parts:
 *   menu         items for phoenix's menus (menu.d format); %PLUGIN% is the
 *                plugin's folder. Copied to /etc/dsomod/menu.d/90-plugin-NAME.menu
 *                while the plugin is on, each item with "feature = PLUGINS".
 *   event        run as "event EVENT [ARG]" for the EVENTS it lists (boot,
 *                phoenix-start, network-up, usb-in, usb-out, saved; * = all)
 *   scpi         run as "scpi REST" for ":PLUGin:NAME:REST" on port 5025, the
 *                web page's SCPI and dsomod scpi; its output is the answer
 *   measure      run with the record as CSV (DSOMOD_CSV); prints
 *                "name=value unit;..." lines like the external module's READ?
 *   www/         files for the web page, at /plugins/NAME/...; www/web.js is
 *                loaded by the page (the dsomod.register() API)
 * Every program runs as root, in the plugin's folder, with a time limit and
 * its output to /tmp/dsomod-plugin/NAME.log (scpi and measure: to dsomod).
 * Nothing of a plugin runs while the feature is off or the plugin is off.
 */
#include "dsomod.h"
#include "overlay.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PLUG_MENU_DIR  CONF_DIR "/menu.d"
#define PLUG_TMP       "/tmp/dsomod-plugin"
#define PLUG_UPLOAD    PLUG_TMP "/upload.tar"        /* web.c: the page's upload */
#define MEAS_LOCK      "/tmp/dsomod-plugmeas.lock"
#define MEAS_CSV       PLUG_TMP "/record.csv"
#define MEAS_MAX_ROWS  20000
#define PLUG_MAX       32
#define TAR_MAX_FILES  256
#define TAR_MAX_BYTES  (4u << 20)
#define LOG_MAX        (64 * 1024)
#define EVENT_MS       10000
#define SCPI_MS        10000
#define MEASURE_MS     5000

static const char *const EVENTS[] = { "boot", "phoenix-start", "network-up", "usb-in", "usb-out", "saved" };

/* ------------------------------------------------------------- names, versions */
static int name_ok(const char *s)
{
    size_t n = strlen(s);
    if (n < 1 || n > 24 || !isalnum((unsigned char)s[0])) return 0;
    for (size_t i = 0; i < n; i++)
        if (!(islower((unsigned char)s[i]) || isdigit((unsigned char)s[i]) || s[i] == '-' || s[i] == '_')) return 0;
    return 1;
}

/* "1", "1.2", "1.2.3" -> v[3]; 0 ok */
static int ver_parse(const char *s, int v[3])
{
    v[0] = v[1] = v[2] = 0;
    for (int k = 0; k < 3; k++) {
        if (!isdigit((unsigned char)*s)) return -1;
        long x = strtol(s, (char **)&s, 10);
        if (x > 99999) return -1;
        v[k] = (int)x;
        if (!*s) return 0;
        if (*s != '.' || k == 2) return -1;
        s++;
    }
    return -1;
}

static int ver_cmp(const int a[3], const int b[3])
{
    for (int k = 0; k < 3; k++) if (a[k] != b[k]) return a[k] < b[k] ? -1 : 1;
    return 0;
}

/* ------------------------------------------------------------- plugins */
typedef struct {
    char name[25], version[16], title[64], desc[96], author[64], dsomod[16], requires[96], events[96];
    int on, has_menu, has_event, has_scpi, has_measure, has_web;
    char problem[112];
} plug_t;

static void dir_of(const char *name, char *out, size_t n) { snprintf(out, n, PLUGIN_DIR "/%.24s", name); }

static int part_x(const char *name, const char *part)
{
    char p[160];
    snprintf(p, sizeof p, PLUGIN_DIR "/%s/%s", name, part);
    struct stat st;
    return !stat(p, &st) && S_ISREG(st.st_mode) && (st.st_mode & 0111);
}

static int part_f(const char *name, const char *part)
{
    char p[160];
    snprintf(p, sizeof p, PLUGIN_DIR "/%s/%s", name, part);
    struct stat st;
    return !stat(p, &st) && S_ISREG(st.st_mode);
}

int plugin_on(const char *name)
{
    char k[40];
    snprintf(k, sizeof k, "PLUGIN_%s", name);
    conf_t c = {0};
    if (conf_load(&c, PLUGINS_CONF)) return 0;
    return conf_get(&c, k, "0")[0] == '1';
}

static int set_on(const char *name, int on)
{
    char k[40];
    snprintf(k, sizeof k, "PLUGIN_%s", name);
    conf_t c = {0};
    conf_load(&c, PLUGINS_CONF);
    if (on) conf_set(&c, k, "1");
    else {                                       /* drop the line */
        conf_t d = {0};
        for (int i = 0; i < c.n; i++) if (strcmp(c.kv[i].key, k)) conf_set(&d, c.kv[i].key, c.kv[i].val);
        c = d;
    }
    return conf_save(&c, PLUGINS_CONF, "# plugins that are on (dsomod plugin, docs/PLUGINS.md)\n");
}

/* the manifest of folder dir (named name); problem says what is wrong */
static void load_at(const char *dir, const char *name, plug_t *p)
{
    char own[32];                                /* (name may be p->name) */
    snprintf(own, sizeof own, "%.24s", name);
    memset(p, 0, sizeof *p);
    snprintf(p->name, sizeof p->name, "%.24s", own);
    char mf[192];
    snprintf(mf, sizeof mf, "%s/plugin.conf", dir);
    conf_t c = {0};
    if (conf_load(&c, mf)) { snprintf(p->problem, sizeof p->problem, "no plugin.conf"); return; }
    const char *nm = conf_get(&c, "NAME", "");
    snprintf(p->version, sizeof p->version, "%s", conf_get(&c, "VERSION", ""));
    snprintf(p->title, sizeof p->title, "%s", conf_get(&c, "TITLE", nm));
    snprintf(p->desc, sizeof p->desc, "%s", conf_get(&c, "DESCRIPTION", ""));
    snprintf(p->author, sizeof p->author, "%s", conf_get(&c, "AUTHOR", ""));
    snprintf(p->dsomod, sizeof p->dsomod, "%s", conf_get(&c, "DSOMOD", ""));
    snprintf(p->requires, sizeof p->requires, "%s", conf_get(&c, "REQUIRES", ""));
    snprintf(p->events, sizeof p->events, "%s", conf_get(&c, "EVENTS", ""));
    int v[3];
    if (strcmp(nm, name)) snprintf(p->problem, sizeof p->problem, "NAME in plugin.conf is not the folder's name (%.24s)", name);
    else if (!name_ok(nm)) snprintf(p->problem, sizeof p->problem, "NAME: 1 to 24 of a-z 0-9 - _");
    else if (ver_parse(p->version, v)) snprintf(p->problem, sizeof p->problem, "VERSION: like 1.0.0");
    else if (p->dsomod[0] && ver_parse(p->dsomod, v)) snprintf(p->problem, sizeof p->problem, "DSOMOD: a version like 0.9.0");
    else if (p->dsomod[0]) {
        int me[3];                               /* (a "dev" build takes any) */
        if (!ver_parse(DSOMOD_VERSION, me) && ver_cmp(me, v) < 0)
            snprintf(p->problem, sizeof p->problem, "needs dsomod %s or later", p->dsomod);
    }
}

static void load(const char *name, plug_t *p)
{
    char dir[160], nm[32];                       /* (name may be p->name) */
    snprintf(nm, sizeof nm, "%.24s", name);
    dir_of(nm, dir, sizeof dir);
    load_at(dir, nm, p);
    p->on = plugin_on(nm);
    p->has_menu = part_f(nm, "menu");
    p->has_event = part_x(nm, "event");
    p->has_scpi = part_x(nm, "scpi");
    p->has_measure = part_x(nm, "measure");
    p->has_web = part_f(nm, "www/web.js");
}

static int by_name(const void *a, const void *b) { return strcmp(((const plug_t *)a)->name, ((const plug_t *)b)->name); }

int plugin_list(plug_t *out, int max)
{
    DIR *d = opendir(PLUGIN_DIR);
    if (!d) return 0;
    struct dirent *e;
    int n = 0;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.' || !name_ok(e->d_name)) continue;
        char p[160];
        struct stat st;
        dir_of(e->d_name, p, sizeof p);
        if (stat(p, &st) || !S_ISDIR(st.st_mode)) continue;
        load(e->d_name, &out[n++]);
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}

static plug_t *find(plug_t *all, int n, const char *name)
{
    for (int i = 0; i < n; i++) if (!strcmp(all[i].name, name)) return &all[i];
    return NULL;
}

/* each requirement of p: "name" or "name>=1.2.0", comma separated; calls
 * fn for each, stops at the first that returns non-zero */
typedef int (*req_fn)(const char *name, const int *min, void *ctx);
static int each_req(const plug_t *p, req_fn fn, void *ctx)
{
    char buf[sizeof p->requires];
    snprintf(buf, sizeof buf, "%s", p->requires);
    for (char *s = strtok(buf, ","); s; s = strtok(NULL, ",")) {
        while (*s == ' ') s++;
        char *e = s + strlen(s);
        while (e > s && e[-1] == ' ') *--e = 0;
        if (!*s) continue;
        char *ge = strstr(s, ">=");
        int v[3], *min = NULL;
        if (ge) { *ge = 0; char *t = ge; while (t > s && t[-1] == ' ') *--t = 0; if (!ver_parse(ge + 2 + strspn(ge + 2, " "), v)) min = v; }
        int r = fn(s, min, ctx);
        if (r) return r;
    }
    return 0;
}

typedef struct { plug_t *all; int n; int need_on; char *err; size_t el; } reqctx_t;
static int req_check(const char *name, const int *min, void *vc)
{
    reqctx_t *c = vc;
    plug_t *q = find(c->all, c->n, name);
    if (!q) { snprintf(c->err, c->el, "needs plugin %.24s, which is not installed", name); return 1; }
    int v[3];
    if (min && (ver_parse(q->version, v) || ver_cmp(v, min) < 0)) {
        snprintf(c->err, c->el, "needs %.24s %d.%d.%d or later (installed: %.15s)", name, min[0], min[1], min[2], q->version);
        return 1;
    }
    if (c->need_on && !q->on) { snprintf(c->err, c->el, "needs plugin %.24s on: enable it first", name); return 1; }
    return 0;
}

typedef struct { const char *name; } usesctx_t;
static int req_is(const char *name, const int *min, void *vc) { (void)min; return !strcmp(name, ((usesctx_t *)vc)->name); }

/* an installed plugin (on: an enabled one) that requires name, or NULL */
static plug_t *needed_by(plug_t *all, int n, const char *name, int on)
{
    usesctx_t u = { name };
    for (int i = 0; i < n; i++)
        if (strcmp(all[i].name, name) && (!on || all[i].on) && each_req(&all[i], req_is, &u)) return &all[i];
    return NULL;
}

/* ------------------------------------------------------------- running parts */
static void close_from(int lo) { for (int fd = lo; fd < 256; fd++) close(fd); }

/* runs DIR/prog with args (argv[0] is set here) in DIR; output to a pipe
 * collected into out (cap bytes, NUL ended) or, out NULL, to the log. Kills
 * the process group after ms. Returns the exit status, -2 on timeout, -1 if
 * it could not run. */
static int run_part(const char *name, const char *prog, char *const args[], char **envs, int ms, char *out, size_t cap)
{
    char dir[160], path[192], logp[96];
    dir_of(name, dir, sizeof dir);
    snprintf(path, sizeof path, "%s/%s", dir, prog);
    mkdir(PLUG_TMP, 0755);
    snprintf(logp, sizeof logp, PLUG_TMP "/%s.log", name);
    struct stat st;
    if (!stat(logp, &st) && st.st_size > LOG_MAX) { int t = open(logp, O_WRONLY | O_TRUNC | O_CLOEXEC); if (t >= 0) close(t); }
    int pp[2] = { -1, -1 };
    if (out && pipe(pp)) return -1;
    pid_t pid = fork();
    if (pid < 0) { if (out) { close(pp[0]); close(pp[1]); } return -1; }
    if (pid == 0) {
        setpgid(0, 0);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGCHLD, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        int nul = open("/dev/null", O_RDONLY);
        int lg = open(logp, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (nul >= 0) dup2(nul, 0);
        if (out) dup2(pp[1], 1); else if (lg >= 0) dup2(lg, 1);
        if (lg >= 0) dup2(lg, 2);
        close_from(3);
        if (chdir(dir)) _exit(126);
        char e1[64], e2[200];
        snprintf(e1, sizeof e1, "DSOMOD_PLUGIN=%s", name);
        snprintf(e2, sizeof e2, "DSOMOD_PLUGIN_DIR=%s", dir);
        putenv(e1); putenv(e2);
        putenv((char *)"PATH=/usr/bin:/bin:/usr/sbin:/sbin");
        putenv((char *)"DSOMOD_VERSION=" DSOMOD_VERSION);
        for (int i = 0; envs && envs[i]; i++) putenv(envs[i]);
        char *av[8];
        int k = 0;
        av[k++] = (char *)prog;
        for (int i = 0; args && args[i] && k < 7; i++) av[k++] = args[i];
        av[k] = NULL;
        execv(path, av);
        _exit(127);
    }
    size_t got = 0;
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    long long start = (long long)t0.tv_sec * 1000 + t0.tv_nsec / 1000000;
    int timed_out = 0;
    if (out) {
        close(pp[1]);
        for (;;) {
            struct timespec t;
            clock_gettime(CLOCK_MONOTONIC, &t);
            long long left = start + ms - ((long long)t.tv_sec * 1000 + t.tv_nsec / 1000000);
            if (left <= 0) { timed_out = 1; break; }
            struct pollfd p = { .fd = pp[0], .events = POLLIN };
            int r = poll(&p, 1, (int)(left > 1000 ? 1000 : left));
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) continue;
            char b[1024];
            ssize_t k = read(pp[0], b, sizeof b);
            if (k <= 0) break;
            for (ssize_t i = 0; i < k && got + 1 < cap; i++) out[got++] = b[i];
        }
        close(pp[0]);
        out[got] = 0;
        if (timed_out) kill(-pid, SIGKILL);       /* (then the wait below ends) */
    }
    int status = 0;
    for (;;) {
        pid_t w = waitpid(pid, &status, timed_out ? 0 : WNOHANG);
        if (w == pid) break;
        if (w < 0 && errno != EINTR) { status = 0; break; }        /* reaped elsewhere */
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        if (!timed_out && (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000 - start > ms) {
            timed_out = 1;
            kill(-pid, SIGKILL);
            continue;
        }
        if (w == 0) { struct timespec s = { 0, 20 * 1000000L }; nanosleep(&s, NULL); }
    }
    if (timed_out) { kill(-pid, SIGKILL); return -2; }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* ------------------------------------------------------------- events */
static int wants(const plug_t *p, const char *ev)
{
    char buf[sizeof p->events];
    snprintf(buf, sizeof buf, "%s", p->events);
    for (char *s = strtok(buf, ", "); s; s = strtok(NULL, ", "))
        if (!strcmp(s, "*") || !strcmp(s, ev)) return 1;
    return 0;
}

static int event_known(const char *ev)
{
    for (size_t i = 0; i < sizeof EVENTS / sizeof *EVENTS; i++) if (!strcmp(EVENTS[i], ev)) return 1;
    return 0;
}

/* every enabled plugin that wants it, one after the other */
static int dispatch(const char *ev, const char *arg, int verbose)
{
    if (!feature_on("PLUGINS")) { if (verbose) puts("plugins: the experimental feature PLUGINS is off"); return 0; }
    static plug_t all[PLUG_MAX];
    int n = plugin_list(all, PLUG_MAX), ran = 0;
    for (int i = 0; i < n; i++) {
        plug_t *p = &all[i];
        if (!p->on || p->problem[0] || !p->has_event || !wants(p, ev)) continue;
        char *args[3] = { (char *)ev, (char *)arg, NULL };
        int rc = run_part(p->name, "event", args, NULL, EVENT_MS, NULL, 0);
        ran++;
        if (verbose) printf("%s: %s\n", p->name, rc == -2 ? "timed out (killed)" : rc ? "failed" : "ok");
        if (rc) klog("plugin %s: event %s: %s", p->name, ev, rc == -2 ? "timed out" : "failed");
    }
    if (verbose && !ran) printf("no plugin that is on handles %s\n", ev);
    return 0;
}

/* in the background, for dsomod itself: returns at once */
void plugin_event(const char *ev, const char *arg)
{
    if (!feature_on("PLUGINS")) return;
    DIR *d = opendir(PLUGIN_DIR);
    if (!d) return;
    closedir(d);
    pid_t p = fork();
    if (p < 0) return;
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
            close_from(3);
            signal(SIGCHLD, SIG_DFL);
            signal(SIGTERM, SIG_DFL);
            signal(SIGHUP, SIG_IGN);
            dispatch(ev, arg, 0);
            _exit(0);
        }
        _exit(0);
    }
    while (waitpid(p, NULL, 0) < 0 && errno == EINTR) {}
}

/* ------------------------------------------------------------- SCPI */
/* ":PLUGin:NAME:REST" (case and the long form as SCPI allows) -> the
 * plugin's scpi program with REST; 1: handled (ans malloc'd), 0: not ours */
int plugin_scpi(const char *cmd, size_t len, char **ans, size_t *an)
{
    *ans = NULL; *an = 0;
    char c[300];
    if (len >= sizeof c) return 0;
    memcpy(c, cmd, len);
    c[len] = 0;
    char *s = c;
    while (*s == ' ') s++;
    if (*s == ':') s++;
    size_t hl = strcspn(s, ":");
    if (s[hl] != ':' || !((hl == 4 && !strncasecmp(s, "PLUG", 4)) || (hl == 6 && !strncasecmp(s, "PLUGIN", 6)))) return 0;
    if (!feature_on("PLUGINS")) return 0;
    s += hl + 1;
    size_t nl = strcspn(s, ": ?");
    char name[32] = "";
    if (nl && nl < sizeof name) {
        for (size_t i = 0; i < nl; i++) name[i] = (char)tolower((unsigned char)s[i]);
        name[nl] = 0;
    }
    if (!name_ok(name) || !plugin_on(name) || !part_x(name, "scpi")) {
        /* phoenix does not know :PLUGin either: an answer instead of a
         * query that waits for nothing; a command is dropped */
        if (!strchr(s, '?')) return 2;
        char *m = malloc(96);
        if (!m) return 2;
        *an = (size_t)snprintf(m, 96, "ERR no plugin %.24s that is on with SCPI commands", name_ok(name) ? name : "of that name");
        *ans = m;
        return 2;
    }
    char *rest = s + nl;
    if (*rest == ':') rest++;
    while (*rest == ' ') rest++;
    char *e = rest + strlen(rest);
    while (e > rest && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
    size_t cap = 64 * 1024;
    char *out = malloc(cap + 2);
    if (!out) return 0;
    char *args[2] = { rest, NULL };
    int rc = run_part(name, "scpi", args, NULL, SCPI_MS, out, cap);
    size_t n = strlen(out);
    while (n && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = 0;
    if (rc) klog("plugin %s: scpi %s: %s", name, rest, rc == -2 ? "timed out" : "failed");
    *ans = out;
    *an = n;
    return 1;
}

/* ------------------------------------------------------------- menu */
static void menu_file(const char *name, char *out, size_t n) { snprintf(out, n, PLUG_MENU_DIR "/90-plugin-%s.menu", name); }

static int menu_write(const plug_t *p)
{
    char src[160], dst[160], tmp[176], dir[160];
    snprintf(src, sizeof src, PLUGIN_DIR "/%s/menu", p->name);
    menu_file(p->name, dst, sizeof dst);
    dir_of(p->name, dir, sizeof dir);
    FILE *in = fopen(src, "r");
    if (!in) { unlink(dst); return 0; }
    mkdir(PLUG_MENU_DIR, 0755);
    snprintf(tmp, sizeof tmp, "%s.tmp", dst);
    FILE *o = fopen(tmp, "w");
    if (!o) { fclose(in); return -1; }
    fprintf(o, "# made by dsomod plugin enable %s from %s: do not edit, it is made again\n", p->name, src);
    char line[512];
    while (fgets(line, sizeof line, in)) {
        char *q;
        while ((q = strstr(line, "%PLUGIN%"))) {        /* the plugin's folder */
            char rest[512];
            snprintf(rest, sizeof rest, "%s", q + 8);
            snprintf(q, sizeof line - (size_t)(q - line), "%s%s", dir, rest);
        }
        fputs(line, o);
        if (line[strlen(line) - 1] != '\n') fputc('\n', o);
        char *t = line;                 /* (a "feature" line of its own adds to it: all must be on) */
        while (*t == ' ' || *t == '\t') t++;
        if (!strncmp(t, "item", 4) && (t[4] == '\n' || t[4] == '\r' || t[4] == ' ' || !t[4]))
            fputs("feature = PLUGINS\n", o);          /* off with the feature */
    }
    fclose(in);
    if (fclose(o) || rename(tmp, dst)) { unlink(tmp); return -1; }
    return 0;
}

static void menu_remove(const char *name)
{
    char p[160];
    menu_file(name, p, sizeof p);
    unlink(p);
}

/* ------------------------------------------------------------- files */
static int rm_tree(const char *path)
{
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode)) return unlink(path);
    DIR *d = opendir(path);
    if (!d) return -1;
    struct dirent *e;
    int rc = 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[512];
        if ((size_t)snprintf(p, sizeof p, "%s/%s", path, e->d_name) >= sizeof p) { rc = -1; continue; }
        if (rm_tree(p)) rc = -1;
    }
    closedir(d);
    return rmdir(path) || rc ? -1 : 0;
}

/* a path inside the plugin: parts of [A-Za-z0-9._-], none "." or "..",
 * none starting with '.' */
static int rel_ok(const char *r)
{
    if (!*r || *r == '/' || strlen(r) > 200) return 0;
    const char *s = r;
    while (*s) {
        size_t n = strcspn(s, "/");
        if (!n || s[0] == '.') return 0;
        for (size_t i = 0; i < n; i++)
            if (!(isalnum((unsigned char)s[i]) || s[i] == '.' || s[i] == '_' || s[i] == '-')) return 0;
        s += n;
        if (*s == '/') s++;
    }
    return 1;
}

static int mkdirs(const char *base, const char *rel)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s", base, rel);
    for (char *s = p + strlen(base) + 1; *s; s++)
        if (*s == '/') { *s = 0; if (mkdir(p, 0755) && errno != EEXIST) return -1; *s = '/'; }
    return mkdir(p, 0755) && errno != EEXIST ? -1 : 0;
}

typedef struct { const char *stage; char top[32]; int files; size_t bytes; char *err; size_t el; } inst_t;

/* one entry of the plugin: path "NAME/rel" */
static int put_entry(inst_t *x, const char *path, int is_dir, const char *data, size_t n, int exec)
{
    char top[32];
    size_t tl = strcspn(path, "/");
    if (!tl || tl >= sizeof top) { snprintf(x->err, x->el, "%.60s: not in a plugin folder", path); return -1; }
    memcpy(top, path, tl);
    top[tl] = 0;
    if (!x->top[0]) {
        if (!name_ok(top)) { snprintf(x->err, x->el, "folder %.30s: a plugin name is 1 to 24 of a-z 0-9 - _", top); return -1; }
        snprintf(x->top, sizeof x->top, "%s", top);
    } else if (strcmp(top, x->top)) { snprintf(x->err, x->el, "more than one folder (%.24s, %.24s)", x->top, top); return -1; }
    const char *rel = path + tl;
    while (*rel == '/') rel++;
    if (!*rel) return 0;                                   /* the folder itself */
    char r[256];
    snprintf(r, sizeof r, "%s", rel);
    size_t rl = strlen(r);
    while (rl && r[rl - 1] == '/') r[--rl] = 0;
    if (!rel_ok(r)) { snprintf(x->err, x->el, "%.80s: not a plain file name", path); return -1; }
    if (++x->files > TAR_MAX_FILES) { snprintf(x->err, x->el, "more than %d files", TAR_MAX_FILES); return -1; }
    x->bytes += n;
    if (x->bytes > TAR_MAX_BYTES) { snprintf(x->err, x->el, "more than %u MB", TAR_MAX_BYTES >> 20); return -1; }
    if (is_dir) return mkdirs(x->stage, r) ? (snprintf(x->err, x->el, "cannot make %.60s", r), -1) : 0;
    char *slash = strrchr(r, '/');
    if (slash) { *slash = 0; if (mkdirs(x->stage, r)) { snprintf(x->err, x->el, "cannot make %.60s", r); return -1; } *slash = '/'; }
    char p[512];
    snprintf(p, sizeof p, "%s/%s", x->stage, r);
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, exec ? 0755 : 0644);
    if (fd < 0) { snprintf(x->err, x->el, "cannot write %.60s", r); return -1; }
    size_t o = 0;
    while (o < n) { ssize_t w = write(fd, data + o, n - o); if (w <= 0) break; o += (size_t)w; }
    fchmod(fd, exec ? 0755 : 0644);
    if (close(fd) || o != n) { snprintf(x->err, x->el, "cannot write %.60s", r); return -1; }
    return 0;
}

static unsigned long octal(const char *s, size_t n)
{
    unsigned long v = 0;
    for (size_t i = 0; i < n && s[i]; i++) {
        if (s[i] == ' ') continue;
        if (s[i] < '0' || s[i] > '7') break;
        v = v * 8 + (unsigned long)(s[i] - '0');
    }
    return v;
}

/* a ustar archive (also GNU tar's and pax's long names) into x->stage */
static int untar(const char *file, inst_t *x)
{
    int fd = open(file, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { snprintf(x->err, x->el, "cannot open %.80s", file); return -1; }
    struct stat st;
    if (fstat(fd, &st) || st.st_size > (off_t)TAR_MAX_BYTES * 2) { close(fd); snprintf(x->err, x->el, "the archive is over %u MB", TAR_MAX_BYTES * 2 >> 20); return -1; }
    size_t len = (size_t)st.st_size;
    char *b = malloc(len + 1);
    size_t got = 0;
    while (b && got < len) { ssize_t r = read(fd, b + got, len - got); if (r <= 0) break; got += (size_t)r; }
    close(fd);
    if (!b || got != len) { free(b); snprintf(x->err, x->el, "cannot read %.80s", file); return -1; }
    size_t o = 0;
    char longname[256] = "";
    int rc = 0, any = 0;
    while (o + 512 <= len) {
        const char *h = b + o;
        int zero = 1;
        for (int i = 0; i < 512; i++) if (h[i]) { zero = 0; break; }
        if (zero) break;                                    /* the end */
        unsigned long sum = 0, want = octal(h + 148, 8);
        for (int i = 0; i < 512; i++) sum += (i >= 148 && i < 156) ? ' ' : (unsigned char)h[i];
        if (sum != want) { snprintf(x->err, x->el, "not a tar file (or a damaged one)"); rc = -1; break; }
        unsigned long size = octal(h + 124, 12);
        char type = h[156];
        size_t data = o + 512;
        if (size > len - data) { snprintf(x->err, x->el, "the archive ends too early"); rc = -1; break; }
        char name[260];
        if (longname[0]) { snprintf(name, sizeof name, "%s", longname); longname[0] = 0; }
        else if (!memcmp(h + 257, "ustar", 5) && h[345])
            snprintf(name, sizeof name, "%.155s/%.100s", h + 345, h);
        else snprintf(name, sizeof name, "%.100s", h);
        const char *nm = name;
        while (!strncmp(nm, "./", 2)) nm += 2;
        if (type == 'L') {                                  /* GNU: the next entry's name */
            snprintf(longname, sizeof longname, "%.*s", (int)(size < 255 ? size : 255), b + data);
        } else if (type == 'x') {                           /* pax: look for path= */
            const char *p = b + data, *e = p + size;
            while (p < e) {
                const char *sp = memchr(p, ' ', (size_t)(e - p));
                long rl = strtol(p, NULL, 10);
                if (!sp || rl <= 0 || p + rl > e) break;
                if (!strncmp(sp + 1, "path=", 5)) {
                    int k = (int)(p + rl - (sp + 6) - 1);
                    if (k > 0 && k < 255) snprintf(longname, sizeof longname, "%.*s", k, sp + 6);
                }
                p += rl;
            }
        } else if (type == 'g') {
            /* global pax header: nothing we need */
        } else if (type == '0' || type == 0 || type == '7') {
            if (*nm && put_entry(x, nm, 0, b + data, size, (octal(h + 100, 8) & 0111) != 0)) { rc = -1; break; }
            any = 1;
        } else if (type == '5') {
            if (*nm && put_entry(x, nm, 1, NULL, 0, 0)) { rc = -1; break; }
        } else {
            snprintf(x->err, x->el, "%.60s: links and special files are not allowed", nm);
            rc = -1;
            break;
        }
        o = data + (size + 511) / 512 * 512;
    }
    free(b);
    if (!rc && !any) { snprintf(x->err, x->el, "no files in the archive"); rc = -1; }
    return rc;
}

/* a folder NAME/ (or a folder that holds plugin.conf) into x->stage */
static int copy_tree(const char *src, const char *rel, inst_t *x)
{
    char sp[512];
    snprintf(sp, sizeof sp, "%s%s%s", src, *rel ? "/" : "", rel);
    DIR *d = opendir(sp);
    if (!d) { snprintf(x->err, x->el, "cannot read %.80s", sp); return -1; }
    struct dirent *e;
    int rc = 0;
    while (!rc && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char r[300], p[600], full[340];
        snprintf(r, sizeof r, "%.120s%s%.120s", rel, *rel ? "/" : "", e->d_name);
        snprintf(p, sizeof p, "%.300s/%.250s", sp, e->d_name);
        snprintf(full, sizeof full, "%.30s/%.300s", x->top, r);
        struct stat st;
        if (lstat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) {
            rc = put_entry(x, full, 1, NULL, 0, 0);
            if (!rc) rc = copy_tree(src, r, x);
        } else if (S_ISREG(st.st_mode)) {
            if (st.st_size > (off_t)TAR_MAX_BYTES) { snprintf(x->err, x->el, "%.60s is too large", r); rc = -1; break; }
            char *buf = malloc((size_t)st.st_size + 1);
            int fd = buf ? open(p, O_RDONLY | O_CLOEXEC) : -1;
            size_t got = 0;
            while (fd >= 0 && got < (size_t)st.st_size) { ssize_t k = read(fd, buf + got, (size_t)st.st_size - got); if (k <= 0) break; got += (size_t)k; }
            if (fd >= 0) close(fd);
            if (got != (size_t)st.st_size) { snprintf(x->err, x->el, "cannot read %.60s", r); rc = -1; }
            /* a FAT stick has no x bits: the parts dsomod runs become programs */
            int ex = (st.st_mode & 0111) || !strcmp(r, "event") || !strcmp(r, "scpi") || !strcmp(r, "measure") || !strncmp(r, "bin/", 4);
            if (!rc) rc = put_entry(x, full, 0, buf, got, ex);
            free(buf);
        } else { snprintf(x->err, x->el, "%.60s: links and special files are not allowed", r); rc = -1; }
    }
    closedir(d);
    return rc;
}

/* install or upgrade from an archive or a folder; prints what it did */
int plugin_install(const char *src, int enable, char *msg, size_t ml)
{
    static plug_t all[PLUG_MAX];
    char err[160] = "", stage[96];
    mkdir(CONF_DIR, 0755);
    mkdir(PLUGIN_DIR, 0755);
    snprintf(stage, sizeof stage, PLUGIN_DIR "/.install-%d", (int)getpid());
    rm_tree(stage);
    if (mkdir(stage, 0755)) { snprintf(msg, ml, "cannot make %s", stage); return 1; }
    inst_t x = { .stage = stage, .err = err, .el = sizeof err };
    struct stat st;
    int rc;
    if (stat(src, &st)) { snprintf(err, sizeof err, "no %.100s", src); rc = -1; }
    else if (S_ISDIR(st.st_mode)) {
        /* the folder is the plugin (it holds plugin.conf): its name is NAME */
        char mf[300];
        snprintf(mf, sizeof mf, "%s/plugin.conf", src);
        conf_t c = {0};
        if (conf_load(&c, mf)) { snprintf(err, sizeof err, "no plugin.conf in %.100s", src); rc = -1; }
        else if (!name_ok(conf_get(&c, "NAME", ""))) { snprintf(err, sizeof err, "NAME in plugin.conf: 1 to 24 of a-z 0-9 - _"); rc = -1; }
        else { snprintf(x.top, sizeof x.top, "%s", conf_get(&c, "NAME", "")); rc = copy_tree(src, "", &x); }
    } else rc = untar(src, &x);
    plug_t p;
    if (!rc) {
        load_at(stage, x.top, &p);
        if (p.problem[0]) { snprintf(err, sizeof err, "%s", p.problem); rc = -1; }
    }
    int n = plugin_list(all, PLUG_MAX);
    if (!rc) {
        reqctx_t c = { all, n, 0, err, sizeof err };
        rc = each_req(&p, req_check, &c) ? -1 : 0;
        if (!rc && !find(all, n, p.name) && n >= PLUG_MAX) { snprintf(err, sizeof err, "%d plugins at most", PLUG_MAX); rc = -1; }
    }
    if (rc) { rm_tree(stage); snprintf(msg, ml, "not installed: %s", err); return 1; }
    char dir[160], old[176];
    dir_of(p.name, dir, sizeof dir);
    snprintf(old, sizeof old, PLUGIN_DIR "/.old-%s", p.name);
    plug_t *was = find(all, n, p.name);
    char wasv[16] = "";
    if (was) snprintf(wasv, sizeof wasv, "%s", was->version);
    rm_tree(old);
    if (was && rename(dir, old)) { rm_tree(stage); snprintf(msg, ml, "not installed: cannot move the old version"); return 1; }
    if (rename(stage, dir)) {
        if (was) rename(old, dir);
        rm_tree(stage);
        snprintf(msg, ml, "not installed: cannot move it into place");
        return 1;
    }
    rm_tree(old);
    sync();
    load(p.name, &p);
    int on = p.on;
    if (on && p.has_menu) menu_write(&p); else if (!p.has_menu) menu_remove(p.name);
    int k = snprintf(msg, ml, "%s %s installed%s%s", p.name, p.version, was ? " in place of " : "", was ? wasv : "");
    if (enable && !on) {
        char em[160];
        int r = plugin_enable(p.name, 1, em, sizeof em);
        if ((size_t)k < ml) snprintf(msg + k, ml - (size_t)k, "; %s", em);
        return r;
    }
    if ((size_t)k < ml) snprintf(msg + k, ml - (size_t)k, on ? "; it is on" : "; it is off (enable it)");
    return 0;
}

int plugin_enable(const char *name, int on, char *msg, size_t ml)
{
    static plug_t all[PLUG_MAX];
    int n = plugin_list(all, PLUG_MAX);
    plug_t *p = find(all, n, name);
    if (!p) { snprintf(msg, ml, "no plugin %.30s", name); return 1; }
    if (on) {
        char err[160] = "";
        reqctx_t c = { all, n, 1, err, sizeof err };
        if (p->problem[0]) { snprintf(msg, ml, "%s: %s", name, p->problem); return 1; }
        if (each_req(p, req_check, &c)) { snprintf(msg, ml, "%s: %s", name, err); return 1; }
    } else {
        plug_t *q = needed_by(all, n, name, 1);
        if (q) { snprintf(msg, ml, "%s: plugin %s needs it: disable that first", name, q->name); return 1; }
    }
    if (set_on(name, on)) { snprintf(msg, ml, "cannot write " PLUGINS_CONF); return 1; }
    p->on = on;
    if (on && p->has_menu) menu_write(p); else menu_remove(name);
    sync();
    snprintf(msg, ml, "%s %s%s", name, on ? "on" : "off",
             p->has_menu ? ". Its menu items change at phoenix's next start (dsomod phoenix-restart)." : ".");
    return 0;
}

int plugin_remove(const char *name, char *msg, size_t ml)
{
    static plug_t all[PLUG_MAX];
    int n = plugin_list(all, PLUG_MAX);
    plug_t *p = find(all, n, name);
    if (!name_ok(name) || !p) { snprintf(msg, ml, "no plugin %.30s", name); return 1; }
    plug_t *q = needed_by(all, n, name, 0);
    if (q) { snprintf(msg, ml, "%s: plugin %s needs it: remove that first", name, q->name); return 1; }
    menu_remove(name);
    set_on(name, 0);
    char dir[160], gone[176];
    dir_of(name, dir, sizeof dir);
    snprintf(gone, sizeof gone, PLUGIN_DIR "/.remove-%s", name);
    rm_tree(gone);
    if (rename(dir, gone) || rm_tree(gone)) { snprintf(msg, ml, "%s: could not remove all of it", name); return 1; }
    char logp[96];
    snprintf(logp, sizeof logp, PLUG_TMP "/%s.log", name);
    unlink(logp);
    sync();
    snprintf(msg, ml, "%s %s removed%s", name, p->version, p->has_menu ? "; its menu items go at phoenix's next start" : "");
    return 0;
}

/* ------------------------------------------------------------- measurements */
typedef struct { int shown, pid; char error[96]; } mstate_t;

static void mstate_write(const mstate_t *s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, PLUGMEAS_STATE ".%d", (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# dsomod plugin measurements (plugin.c)\nSHOWN=%d\nPID=%d\nERROR=%s\n", s->shown, s->pid, s->error);
    if (fclose(f) || rename(tmp, PLUGMEAS_STATE)) unlink(tmp);
}

static void mstate_read(mstate_t *s)
{
    memset(s, 0, sizeof *s);
    conf_t c = {0};
    if (conf_load(&c, PLUGMEAS_STATE)) return;
    s->shown = (int)conf_int(&c, "SHOWN", 0);
    s->pid = (int)conf_int(&c, "PID", 0);
    snprintf(s->error, sizeof s->error, "%s", conf_get(&c, "ERROR", ""));
}

static int meas_alive(void)
{
    int fd = open(MEAS_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

static volatile sig_atomic_t g_stop;
static void on_stop(int s) { (void)s; g_stop = 1; }

static void nap(long ms)
{
    for (long t = 0; t < ms && !g_stop; t += 50) { struct timespec s = { 0, 50 * 1000000L }; nanosleep(&s, NULL); }
}

/* the record as CSV, at most MEAS_MAX_ROWS rows (every k-th sample);
 * the sample rate of the rows in *fs */
static int write_csv(const rec_t *r, double *fs, int *rows, char *chs, size_t cn)
{
    int step = (r->n + MEAS_MAX_ROWS - 1) / MEAS_MAX_ROWS;
    if (step < 1) step = 1;
    *fs = r->fs / step;
    mkdir(PLUG_TMP, 0755);
    FILE *f = fopen(MEAS_CSV ".tmp", "w");
    if (!f) return -1;
    chs[0] = 0;
    fputs("t", f);
    for (int c = 0; c < 2; c++) if (r->x[c]) { fprintf(f, ",CH%d", c + 1); size_t l = strlen(chs); snprintf(chs + l, cn - l, "%sCH%d", l ? "," : "", c + 1); }
    fputc('\n', f);
    int k = 0;
    for (int i = 0; i < r->n; i += step, k++) {
        fprintf(f, "%.9g", i / r->fs);
        for (int c = 0; c < 2; c++) if (r->x[c]) fprintf(f, ",%.6g", (r->x[c][i] - r->off[c]) * r->vdiv[c] / 25.0);
        fputc('\n', f);
    }
    *rows = k;
    if (fclose(f) || rename(MEAS_CSV ".tmp", MEAS_CSV)) { unlink(MEAS_CSV ".tmp"); return -1; }
    return 0;
}

static void meas_show(ovl_t *o, char lines[][OVL_COLS + 1], const uint32_t *col, int n)
{
    if (!o) return;
    ovl_panel_t *p = ovl_begin(o, OVL_P_PLUG);
    uint32_t seq = p->seq;
    memset(p, 0, sizeof *p);
    p->seq = seq;
    for (int i = 0; i < n && i < OVL_LINES; i++) ovl_line(p, i, col[i], "%s", lines[i]);
    p->corner = OVL_BL; p->box = OVL_BOX_DIM; p->ttl = 8; p->show = 1;
    ovl_end(o, OVL_P_PLUG);
}

static int meas_job(int bg)
{
    int lk = open(MEAS_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "plugin: the measurements are shown already; dsomod plugin measure 0 first\n");
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    ovl_t *o = ovl_map();
    mstate_t st = { .shown = 1, .pid = (int)getpid() };
    mstate_write(&st);
    static plug_t all[PLUG_MAX];
    while (!g_stop) {
        char lines[OVL_LINES][OVL_COLS + 1];
        uint32_t col[OVL_LINES];
        int nl = 0;
        snprintf(lines[nl], sizeof lines[nl], "Plugin measurements"); col[nl++] = 0x88c0d0;
        int n = plugin_list(all, PLUG_MAX), nm = 0;
        for (int i = 0; i < n; i++) nm += all[i].on && !all[i].problem[0] && all[i].has_measure;
        char err[160] = "";
        rec_t r;
        int rows = 0;
        double fs = 0;
        char chs[16] = "";
        if (!feature_on("PLUGINS")) break;               /* (its menu item goes too) */
        if (!nm) snprintf(err, sizeof err, "no plugin that is on measures");
        else {
            sigset_t ss, old;
            sigemptyset(&ss);
            sigaddset(&ss, SIGTERM); sigaddset(&ss, SIGINT); sigaddset(&ss, SIGHUP);
            sigprocmask(SIG_BLOCK, &ss, &old);                /* (phoenix's one read position) */
            int bad = wave_record(&r, err, sizeof err);
            sigprocmask(SIG_SETMASK, &old, NULL);
            if (!bad) {
                if (!r.x[0] && !r.x[1]) snprintf(err, sizeof err, "CH1 and CH2 are off");
                else if (write_csv(&r, &fs, &rows, chs, sizeof chs)) snprintf(err, sizeof err, "cannot write " MEAS_CSV);
                wave_record_free(&r);
            }
        }
        if (err[0]) {
            snprintf(lines[nl], sizeof lines[nl], "%.46s", err); col[nl++] = 0xff5a5a;
        } else {
            char e1[64], e2[48], e3[40], e4[40];
            snprintf(e1, sizeof e1, "DSOMOD_CSV=%s", MEAS_CSV);
            snprintf(e2, sizeof e2, "DSOMOD_FS=%.9g", fs);
            snprintf(e3, sizeof e3, "DSOMOD_ROWS=%d", rows);
            snprintf(e4, sizeof e4, "DSOMOD_CHANNELS=%s", chs);
            char *envs[] = { e1, e2, e3, e4, NULL };
            for (int i = 0; i < n && nl < OVL_LINES && !g_stop; i++) {
                plug_t *p = &all[i];
                if (!p->on || p->problem[0] || !p->has_measure) continue;
                char out[1024];
                int rc = run_part(p->name, "measure", NULL, envs, MEASURE_MS, out, sizeof out);
                if (rc) {
                    snprintf(lines[nl], sizeof lines[nl], "%.20s: %s", p->name, rc == -2 ? "timed out" : "failed");
                    col[nl++] = 0xff5a5a;
                    continue;
                }
                for (char *ln = strtok(out, "\n"); ln && nl < OVL_LINES; ln = strtok(NULL, "\n")) {
                    ext_reading_t rd[8];
                    int k = ext_parse(ln, rd, 8);
                    for (int j = 0; j < k && nl < OVL_LINES; j++) {
                        snprintf(lines[nl], sizeof lines[nl], "%-12.12s %12.23s %.11s", rd[j].name, rd[j].value, rd[j].unit);
                        col[nl++] = 0xe5e9f0;
                    }
                }
            }
        }
        if (strcmp(st.error, err)) { snprintf(st.error, sizeof st.error, "%.95s", err); mstate_write(&st); }
        meas_show(o, lines, col, nl);
        if (!bg) { for (int i = 1; i < nl; i++) puts(lines[i]); puts(""); fflush(stdout); }
        nap(2000);
    }
    if (o) ovl_hide(o, OVL_P_PLUG);
    st.shown = 0;
    st.pid = 0;
    mstate_write(&st);
    menu_sync();
    close(lk);
    return 0;
}

static int meas_start(void)
{
    mstate_t was;
    mstate_read(&was);
    for (int i = 0; i < 140 && !was.shown && meas_alive(); i++) { struct timespec t = { 0, 50 * 1000000L }; nanosleep(&t, NULL); }
    if (meas_alive()) { puts("Plugin Meas: shown already"); return 0; }
    char self[256] = "/usr/bin/dsomod";
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k > 0) self[k] = 0;
    mstate_t s = { .shown = 1 };
    mstate_write(&s);
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { s.shown = 0; mstate_write(&s); puts("Plugin Meas: cannot start"); return 1; }
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
            close_from(3);
            execl(self, "dsomod", "plugin", "run", "--bg", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    menu_sync();
    puts("Plugin Meas: every 2 s at the bottom left");
    return 0;
}

static int meas_stop(void)
{
    mstate_t s;
    mstate_read(&s);
    if (meas_alive() && s.pid > 1) kill(s.pid, SIGTERM);
    s.shown = 0;
    mstate_write(&s);
    ovl_t *o = ovl_map();
    if (o) ovl_hide(o, OVL_P_PLUG);
    menu_sync();
    puts("Plugin Meas: off");
    return 0;
}

int plugin_meas_switch(const char *v)
{
    if (v && !strcmp(v, "0")) return meas_stop();
    if (v && !strcmp(v, "1")) return meas_start();
    puts("usage: dsomod native plugin-meas 0|1");
    return 2;
}

int plugin_meas_busy(void) { return meas_alive(); }

/* ------------------------------------------------------------- the web page */
static void js_add(char **b, size_t *n, size_t *cap, const char *s)
{
    size_t l = strlen(s);
    if (*n + l + 1 > *cap) {
        size_t c = (*cap ? *cap * 2 : 4096) + l;
        char *nb = realloc(*b, c);
        if (!nb) return;
        *b = nb; *cap = c;
    }
    memcpy(*b + *n, s, l + 1);
    *n += l;
}

static void js_str(char **b, size_t *n, size_t *cap, const char *s)
{
    char o[8];
    js_add(b, n, cap, "\"");
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { o[0] = '\\'; o[1] = (char)ch; o[2] = 0; }
        else if (ch < 32) snprintf(o, sizeof o, "\\u%04x", ch);
        else { o[0] = (char)ch; o[1] = 0; }
        js_add(b, n, cap, o);
    }
    js_add(b, n, cap, "\"");
}

/* GET /api/plugins: {"plugins": [...], "events": [...]}, malloc'd */
char *plugin_json(void)
{
    static plug_t all[PLUG_MAX];
    int np = plugin_list(all, PLUG_MAX);
    char *b = NULL, t[64];
    size_t n = 0, cap = 0;
    js_add(&b, &n, &cap, "{\"plugins\":[");
    for (int i = 0; i < np; i++) {
        const plug_t *p = &all[i];
        const char *k[] = { "name", "version", "title", "description", "author", "dsomod", "requires", "events", "problem" };
        const char *v[] = { p->name, p->version, p->title, p->desc, p->author, p->dsomod, p->requires, p->events, p->problem };
        js_add(&b, &n, &cap, i ? ",{" : "{");
        for (int j = 0; j < 9; j++) {
            snprintf(t, sizeof t, "%s\"%s\":", j ? "," : "", k[j]);
            js_add(&b, &n, &cap, t);
            js_str(&b, &n, &cap, v[j]);
        }
        snprintf(t, sizeof t, ",\"on\":%s,\"parts\":[", p->on ? "true" : "false");
        js_add(&b, &n, &cap, t);
        int f = 0;
        const char *pn[] = { "menu", "event", "scpi", "measure", "web" };
        int ph[] = { p->has_menu, p->has_event, p->has_scpi, p->has_measure, p->has_web };
        for (int j = 0; j < 5; j++) if (ph[j]) { js_add(&b, &n, &cap, f++ ? "," : ""); js_str(&b, &n, &cap, pn[j]); }
        js_add(&b, &n, &cap, "]}");
    }
    js_add(&b, &n, &cap, "],\"events\":[");
    for (size_t i = 0; i < sizeof EVENTS / sizeof *EVENTS; i++) { js_add(&b, &n, &cap, i ? "," : ""); js_str(&b, &n, &cap, EVENTS[i]); }
    snprintf(t, sizeof t, "],\"measuring\":%s}", meas_alive() ? "true" : "false");
    js_add(&b, &n, &cap, t);
    return b;
}

/* a file of a plugin that is on, for /plugins/NAME/PATH: its www/PATH */
int plugin_web_file(const char *name, const char *rel, char *path, size_t n)
{
    if (!feature_on("PLUGINS") || !name_ok(name) || !rel_ok(rel) || !plugin_on(name)) return -1;
    snprintf(path, n, PLUGIN_DIR "/%s/www/%s", name, rel);
    struct stat st;
    return !stat(path, &st) && S_ISREG(st.st_mode) ? 0 : -1;
}

int plugin_infos(plugin_info_t *out, int max)
{
    static plug_t all[PLUG_MAX];
    int n = plugin_list(all, PLUG_MAX);
    if (n > max) n = max;
    for (int i = 0; i < n; i++) {
        plugin_info_t *o = &out[i];
        memset(o, 0, sizeof *o);
        snprintf(o->name, sizeof o->name, "%.24s", all[i].name);
        snprintf(o->version, sizeof o->version, "%.15s", all[i].version);
        snprintf(o->title, sizeof o->title, "%.63s", all[i].title);
        snprintf(o->desc, sizeof o->desc, "%.95s", all[i].desc);
        snprintf(o->problem, sizeof o->problem, "%.111s", all[i].problem);
        o->on = all[i].on;
    }
    return n;
}

/* ------------------------------------------------------------- commands */
static void usage(void)
{
    fprintf(stderr, "usage: dsomod plugin [list] | info NAME | install FILE.tar|DIR [--enable] | remove NAME |\n"
                    "       enable NAME | disable NAME | event EVENT [ARG] | scpi COMMAND | measure 0|1 | run\n");
}

static void print_one(const plug_t *p, int full)
{
    printf("%-16s %-9s %-3s %s%s%s\n", p->name, p->version[0] ? p->version : "?", p->on ? "on" : "off", p->title,
           p->problem[0] ? "  !! " : "", p->problem);
    if (!full) return;
    if (p->desc[0]) printf("  %s\n", p->desc);
    if (p->author[0]) printf("  author: %s\n", p->author);
    if (p->dsomod[0]) printf("  needs dsomod: %s or later\n", p->dsomod);
    if (p->requires[0]) printf("  needs plugins: %s\n", p->requires);
    printf("  parts:%s%s%s%s%s\n", p->has_menu ? " menu" : "", p->has_event ? " event" : "", p->has_scpi ? " scpi" : "",
           p->has_measure ? " measure" : "", p->has_web ? " web" : "");
    if (p->has_event) printf("  events: %s\n", p->events[0] ? p->events : "(none listed in EVENTS)");
    if (p->has_scpi) printf("  SCPI: :PLUGin:%s:...\n", p->name);
    printf("  folder: " PLUGIN_DIR "/%s, log: " PLUG_TMP "/%s.log\n", p->name, p->name);
}

int cmd_plugin(int argc, char **argv)
{
    static plug_t all[PLUG_MAX];
    const char *c = argc > 1 ? argv[1] : "list";
    char msg[256];
    if (!strcmp(c, "list")) {
        int n = plugin_list(all, PLUG_MAX);
        if (!feature_on("PLUGINS")) puts("(the experimental feature PLUGINS is off: no plugin runs)");
        if (!n) puts("no plugins in " PLUGIN_DIR);
        for (int i = 0; i < n; i++) print_one(&all[i], 0);
        return 0;
    }
    if (!strcmp(c, "info") && argc > 2) {
        int n = plugin_list(all, PLUG_MAX);
        plug_t *p = find(all, n, argv[2]);
        if (!p) { fprintf(stderr, "plugin: no plugin %s\n", argv[2]); return 1; }
        print_one(p, 1);
        plug_t *q = needed_by(all, n, p->name, 0);
        if (q) printf("  needed by: %s\n", q->name);
        return 0;
    }
    if (!strcmp(c, "install") && argc > 2) {
        int r = plugin_install(argv[2], argc > 3 && !strcmp(argv[3], "--enable"), msg, sizeof msg);
        puts(msg);
        return r;
    }
    if ((!strcmp(c, "remove") || !strcmp(c, "uninstall")) && argc > 2) {
        int r = plugin_remove(argv[2], msg, sizeof msg);
        puts(msg);
        return r;
    }
    if ((!strcmp(c, "enable") || !strcmp(c, "disable")) && argc > 2) {
        int r = plugin_enable(argv[2], c[0] == 'e', msg, sizeof msg);
        puts(msg);
        return r;
    }
    if (!strcmp(c, "event") && argc > 2) {
        if (!event_known(argv[2])) {
            fprintf(stderr, "plugin: events are boot, phoenix-start, network-up, usb-in, usb-out, saved\n");
            return 2;
        }
        return dispatch(argv[2], argc > 3 ? argv[3] : NULL, 1);
    }
    if (!strcmp(c, "scpi") && argc > 2) {
        char line[300] = "";
        for (int i = 2; i < argc; i++) { size_t l = strlen(line); snprintf(line + l, sizeof line - l, "%s%s", i > 2 ? " " : "", argv[i]); }
        char *ans;
        size_t n;
        int h = plugin_scpi(line, strlen(line), &ans, &n);
        if (h != 1) {
            fprintf(stderr, "plugin: %s\n", h && n ? ans : "not a command of a plugin that is on (:PLUGin:NAME:...)");
            free(ans);
            return 1;
        }
        if (n) puts(ans);
        free(ans);
        return 0;
    }
    if (!strcmp(c, "measure")) return plugin_meas_switch(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "run")) return meas_job(argc > 2 && !strcmp(argv[2], "--bg"));
    usage();
    return 2;
}
