/* scpi.c - SCPI commands to phoenix through nograb.so (see pscpi.c).
 *
 *   dsomod scpi 'CMD' ['CMD'...]   run each, print the answers
 *   dsomod scpi                    read commands from stdin, one per line
 *
 * Works whatever the USB port is doing (WiFi dongle, stick, nothing): the
 * commands go to phoenix's own SCPI parser, as if they came over USB.
 */
#include "dsomod.h"
#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

#define SCPI_SOCK "dsomod-scpi"

static int read_full(int fd, void *p, size_t n, int timeout_ms)
{
    char *b = p;
    while (n) {
        struct pollfd pf = { fd, POLLIN, 0 };
        int r = poll(&pf, 1, timeout_ms);
        if (r <= 0) return -1;
        ssize_t k = read(fd, b, n);
        if (k <= 0) return -1;
        b += k; n -= (size_t)k;
    }
    return 0;
}

/* connection to nograb.so's SCPI socket; several commands may be sent on it */
int scpi_open(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return SCPI_NOSOCK;
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path + 1, SCPI_SOCK, strlen(SCPI_SOCK));
    socklen_t al = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(SCPI_SOCK));
    if (connect(fd, (struct sockaddr *)&a, al)) { close(fd); return SCPI_NOSOCK; }
    return fd;
}

static int ask_line(int fd, const char *line, size_t n, char **out, size_t *outlen, int timeout_ms);

/* one command on an open connection; the answer in *out (malloc'd, 0 ended) */
int scpi_ask(int fd, const char *cmd, size_t n, char **out, size_t *outlen, int timeout_ms)
{
    *out = NULL; *outlen = 0;
    while (n && (cmd[n - 1] == '\n' || cmd[n - 1] == '\r')) n--;
    char *line = malloc(n + 1);
    if (!line) return SCPI_FAIL;
    memcpy(line, cmd, n); line[n] = '\n';
    for (size_t i = 0; i < n; i++) if (line[i] == '\n' || line[i] == '\r') line[i] = ' ';
    int rc = ask_line(fd, line, n + 1, out, outlen, timeout_ms);
    free(line);
    return rc;
}

/* "HEAD #<d><len><data>\n": a command with a binary block (IEEE 488.2
 * definite length), sent as it is; nograb.so takes the block whole */
int scpi_ask_block(int fd, const char *head, const void *data, size_t dlen,
                   char **out, size_t *outlen, int timeout_ms)
{
    *out = NULL; *outlen = 0;
    char pre[96], num[16];
    int nd = snprintf(num, sizeof num, "%zu", dlen);
    int np = snprintf(pre, sizeof pre, "%s #%d%s", head, nd, num);
    if (np <= 0 || (size_t)np >= sizeof pre) return SCPI_FAIL;
    char *line = malloc((size_t)np + dlen + 1);
    if (!line) return SCPI_FAIL;
    memcpy(line, pre, (size_t)np);
    memcpy(line + np, data, dlen);
    line[np + dlen] = '\n';
    int rc = ask_line(fd, line, (size_t)np + dlen + 1, out, outlen, timeout_ms);
    free(line);
    return rc;
}

static int ask_line(int fd, const char *line, size_t n, char **out, size_t *outlen, int timeout_ms)
{
    *out = NULL; *outlen = 0;
    for (size_t at = 0; at < n; ) {
        ssize_t w = send(fd, line + at, n - at, MSG_NOSIGNAL);
        if (w <= 0) return SCPI_FAIL;
        at += (size_t)w;
    }
    size_t cap = 0, len = 0;
    char *buf = NULL;
    for (;;) {
        uint8_t h[4];
        if (read_full(fd, h, 4, timeout_ms)) { free(buf); return SCPI_TIMEOUT; }
        uint32_t k = h[0] | h[1] << 8 | h[2] << 16 | (uint32_t)h[3] << 24;
        if (!k) break;
        if (k > SCPI_MAX_ANSWER || len + k > SCPI_MAX_ANSWER) { free(buf); return SCPI_FAIL; }
        if (len + k + 1 > cap) {
            cap = (len + k + 1) * 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); return SCPI_FAIL; }
            buf = nb;
        }
        if (read_full(fd, buf + len, k, timeout_ms)) { free(buf); return SCPI_TIMEOUT; }
        len += k;
    }
    if (!buf) buf = calloc(1, 1);
    if (!buf) return SCPI_FAIL;
    buf[len] = 0;
    *out = buf; *outlen = len;
    return 0;
}

int scpi_call(const char *cmd, size_t n, char **out, size_t *outlen, int timeout_ms)
{
    *out = NULL; *outlen = 0;
    /* :PLUGin:NAME:... goes to the plugin (plugin.c), not to phoenix: port
     * 5025, the web page's SCPI and dsomod scpi all come through here */
    if (plugin_scpi(cmd, n, out, outlen)) {
        if (!*outlen) { free(*out); *out = NULL; }
        return 0;
    }
    /* :SPECtrum:... is the spectrum analyzer's (spec_scpi.c), not phoenix's */
    if (spec_scpi(cmd, n, out, outlen)) {
        if (!*outlen) { free(*out); *out = NULL; }
        return 0;
    }
    int fd = scpi_open();
    if (fd < 0) return fd;
    int rc = scpi_ask(fd, cmd, n, out, outlen, timeout_ms);
    close(fd);
    if (!rc && !*outlen) { free(*out); *out = NULL; }     /* as before: no answer = NULL */
    return rc;
}

/* nograb.so's SCPI socket is there (phoenix 20250418 running with it) */
int scpi_available(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path + 1, SCPI_SOCK, strlen(SCPI_SOCK));
    int ok = !connect(fd, (struct sockaddr *)&a,
                      (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(SCPI_SOCK)));
    close(fd);
    return ok;
}

const char *scpi_strerror(int rc)
{
    return rc == SCPI_NOSOCK ? "SCPI not available: phoenix not running, or not phoenix 20250418 with dsomod's nograb.so" :
           rc == SCPI_TIMEOUT ? "no answer (timeout) - phoenix busy or not ready" : "SCPI error";
}

static int one(const char *cmd)
{
    char *ans; size_t n;
    int rc = scpi_call(cmd, strlen(cmd), &ans, &n, 5000);
    if (rc) { fprintf(stderr, "scpi: %s\n", scpi_strerror(rc)); return 1; }
    if (n) { fwrite(ans, 1, n, stdout); if (ans[n - 1] != '\n') putchar('\n'); }
    fflush(stdout);
    free(ans);
    return 0;
}

int cmd_scpi(int argc, char **argv)
{
    int rc = 0;
    if (argc > 1) {
        for (int i = 1; i < argc; i++) rc |= one(argv[i]);
        return rc;
    }
    char line[4096];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) rc |= one(line);
    }
    return rc;
}

/* ================================================== network SCPI: password
 *
 *   dsomod scpi-password                     state
 *   dsomod scpi-password set NEW|-           an own password (- reads stdin)
 *   dsomod scpi-password web                 the web page's login password
 *   dsomod scpi-password random              a new random one, printed once
 *   dsomod scpi-password off                 none (as before)
 *   dsomod scpi-password menu off|web|own    Utility > SCPI Password (own:
 *                                            random, shown 60 s on screen)
 *
 * /etc/dsomod/scpi_auth.conf (mode 600): MODE=off|web|own, HASH=$5$... (own:
 * SHA-256 crypt as in /etc/shadow, passwd.c). With a password, a connection
 * to port 5025 (web.c, one process per connection) starts locked: only
 *   :SYSTem:PASSword[:CENable] <password>    unlock (a string, "..." or '...')
 *   :SYSTem:PASSword:CENable:STATe?          1 unlocked (or no password), 0 locked
 *   :SYSTem:PASSword:CDISable [<password>]   lock again
 *   :SYSTem:ERRor[:NEXT]?, :SYSTem:ERRor:COUNt?, *CLS   this connection's errors
 * are taken. Anything else is not run and adds -203,"Command protected" to
 * the connection's error queue (a query gets no answer, as SCPI has it). A
 * wrong password: -224 after a 1 s pause; 5 wrong ones from one address lock
 * it out for 30 s, doubling with each lock-out up to 16 min; 20 wrong ones
 * from all addresses within a minute lock everyone out for 60 s. The counts
 * are shared by all connections (SCPI_FAILS, flock). A change of the setting
 * locks the open connections again.
 */
#include <fcntl.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/file.h>
#include <sys/stat.h>
#include "overlay.h"

#define SCPI_FAILS "/tmp/dsomod-scpi-fails"
enum { SA_OFF, SA_WEB, SA_OWN };
static const char *const SA_NAMES[] = { "off", "web", "own" };

static int auth_load(char *hash, size_t n)
{
    conf_t c = {0};
    if (hash && n) hash[0] = 0;
    if (conf_load(&c, SCPI_AUTH_CONF)) return SA_OFF;
    const char *m = conf_get(&c, "MODE", "off");
    if (!strcmp(m, "web")) return SA_WEB;
    if (!strcmp(m, "own")) {
        const char *h = conf_get(&c, "HASH", "");
        if (strncmp(h, "$5$", 3)) return SA_OFF;   /* no hash: nothing to check against */
        if (hash) snprintf(hash, n, "%s", h);
        return SA_OWN;
    }
    return SA_OFF;
}

/* written whole and renamed into place, mode 600; only this file is synced
 * (a full sync() can take seconds, and the menu item has 3 s) */
static int auth_save(int mode, const char *hash)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.tmp", SCPI_AUTH_CONF);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    char b[256];
    int n = snprintf(b, sizeof b, "# network SCPI password (dsomod scpi-password, docs/SECURITY.md)\n"
                     "MODE=%s\n%s%s%s", SA_NAMES[mode], mode == SA_OWN ? "HASH=" : "",
                     mode == SA_OWN ? hash : "", mode == SA_OWN ? "\n" : "");
    int bad = n <= 0 || (size_t)n >= sizeof b || write(fd, b, (size_t)n) != n;
    fchmod(fd, 0600);
    if (fsync(fd)) bad = 1;
    if (close(fd)) bad = 1;
    if (bad || rename(tmp, SCPI_AUTH_CONF)) { unlink(tmp); return -1; }
    int d = open(CONF_DIR, O_RDONLY | O_CLOEXEC);
    if (d >= 0) { fsync(d); close(d); }
    return 0;
}

/* ------------------------------------------------ wrong-password counts */
typedef struct { uint32_t ip; uint16_t fails, strikes; int64_t until, last; } sfail_t;
#define NFAIL 32
#define ALL_IPS 0xffffffffu                   /* the entry that counts every address */

static int64_t mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static sfail_t *fail_slot(sfail_t *f, uint32_t ip, int64_t now)
{
    int old = 0;
    for (int i = 0; i < NFAIL; i++) {
        if (f[i].ip == ip && (f[i].until || f[i].last)) return &f[i];
        if (f[i].until < f[old].until || (f[i].until == f[old].until && f[i].last < f[old].last)) old = i;
    }
    if (f[old].until > now) return NULL;        /* all busy with lock-outs: no new entry */
    memset(&f[old], 0, sizeof f[old]);
    f[old].ip = ip;
    return &f[old];
}

/* what: 0 = may it try? 1 = a wrong password, 2 = right. Returns the
 * seconds to wait (0: go on) */
static int fails_note(uint32_t ip, int what)
{
    sfail_t f[NFAIL];
    memset(f, 0, sizeof f);
    int fd = open(SCPI_FAILS, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    flock(fd, LOCK_EX);
    if (pread(fd, f, sizeof f, 0) < 0) memset(f, 0, sizeof f);
    int64_t now = mono_ms(), wait = 0;
    sfail_t *e = fail_slot(f, ip, now), *all = fail_slot(f, ALL_IPS, now);
    if (what == 0) {
        if (e && e->until > now) wait = e->until - now;
        if (all && all->until > now && all->until - now > wait) wait = all->until - now;
        if (!e) wait = 30000;                   /* table full of lock-outs */
    } else if (what == 1) {
        if (e) {
            if (now - e->last > 600000) e->fails = 0;   /* 10 min without a wrong one */
            e->last = now;
            if (++e->fails >= 5) {
                int k = e->strikes < 5 ? e->strikes : 5;
                e->until = now + (30000LL << k);
                e->strikes++;
                e->fails = 0;
            }
        }
        if (all) {
            if (now - all->last > 60000) all->fails = 0;
            all->last = now;
            if (++all->fails >= 20) { all->until = now + 60000; all->fails = 0; }
        }
    } else if (e) {
        e->fails = 0; e->strikes = 0; e->until = 0;
    }
    if (pwrite(fd, f, sizeof f, 0) != (ssize_t)sizeof f) { /* best effort */ }
    flock(fd, LOCK_UN);
    close(fd);
    return (int)((wait + 999) / 1000);
}

/* ------------------------------------------------------------- the session */
static struct {
    int begun, mode, ok;
    uint32_t peer;
    char hash[128];
    struct stat seen;                         /* SCPI_AUTH_CONF as loaded */
    int nerr;
    struct { int code; char text[64]; } err[8];
} g_net;

static void net_err(int code, const char *text)
{
    if (g_net.nerr == 8) { g_net.err[7].code = -350; snprintf(g_net.err[7].text, 64, "Queue overflow"); return; }
    g_net.err[g_net.nerr].code = code;
    snprintf(g_net.err[g_net.nerr].text, 64, "%s", text);
    g_net.nerr++;
}

static void net_load(void)
{
    struct stat st;
    if (stat(SCPI_AUTH_CONF, &st)) memset(&st, 0, sizeof st);
    if (g_net.begun && st.st_ino == g_net.seen.st_ino && st.st_mtime == g_net.seen.st_mtime &&
        st.st_size == g_net.seen.st_size && st.st_dev == g_net.seen.st_dev) return;
    char hash[128];
    int mode = auth_load(hash, sizeof hash);
    /* a new setting locks a connection that was open under the old one */
    if (!g_net.begun || mode != g_net.mode || strcmp(hash, g_net.hash)) g_net.ok = mode == SA_OFF;
    g_net.mode = mode;
    memcpy(g_net.hash, hash, sizeof hash);
    g_net.seen = st;
    g_net.begun = 1;
}

void scpi_net_begin(uint32_t peer_be)
{
    g_net.begun = 0;
    g_net.peer = peer_be;
    g_net.nerr = 0;
    net_load();
}

/* one header node: the short form (the capitals of LONG) or LONG itself */
static int node(const char **p, const char *end, const char *lng)
{
    const char *s = *p;
    size_t n = 0;
    while (s + n < end && s[n] != ':' && s[n] != '?' && s[n] != ' ' && s[n] != '\t') n++;
    size_t sl = 0;
    while (lng[sl] && lng[sl] >= 'A' && lng[sl] <= 'Z') sl++;
    int ok = (n == sl && !strncasecmp(s, lng, sl)) || (n == strlen(lng) && !strncasecmp(s, lng, n));
    if (ok) *p = s + n;
    return ok;
}

/* the header of cmd: :A:B:C or *X, '?', and where the parameters start */
enum { H_OTHER, H_PASS, H_STATE, H_CDIS, H_ERR, H_ERRCOUNT, H_CLS };

static int header(const char *cmd, size_t len, const char **param)
{
    const char *p = cmd, *e = cmd + len;
    *param = e;
    if (len >= 4 && !strncasecmp(cmd, "*CLS", 4) && (len == 4 || cmd[4] == ' ' || cmd[4] == '\t')) return H_CLS;
    if (p < e && *p == ':') p++;
    int kind = H_OTHER;
    if (node(&p, e, "SYSTem") && p < e && *p == ':' && (++p, 1)) {
        if (node(&p, e, "PASSword")) {
            kind = H_PASS;
            if (p < e && *p == ':') {
                p++;
                if (node(&p, e, "CDISable")) kind = H_CDIS;
                else if (node(&p, e, "CENable")) {
                    if (p < e && *p == ':') { p++; kind = node(&p, e, "STATe") && p < e && *p == '?' ? (p++, H_STATE) : H_OTHER; }
                } else kind = H_OTHER;
            }
            if (kind != H_STATE && p < e && *p == '?') kind = H_OTHER;
        } else if (node(&p, e, "ERRor")) {
            kind = H_ERR;
            if (p < e && *p == ':') {
                p++;
                kind = node(&p, e, "NEXT") ? H_ERR : node(&p, e, "COUNt") ? H_ERRCOUNT : H_OTHER;
            }
            if (kind != H_OTHER) kind = p < e && *p == '?' ? (p++, kind) : H_OTHER;
        }
    }
    if (kind != H_OTHER && p < e && *p != ' ' && *p != '\t') return H_OTHER;   /* more header */
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    *param = p;
    return kind;
}

/* the password parameter: "..." or '...' (a doubled quote is one quote), or
 * the rest of the line as it is; -1: junk after the closing quote */
static int pw_param(const char *p, const char *e, char *out, size_t n)
{
    size_t k = 0;
    if (p < e && (*p == '"' || *p == '\'')) {
        char q = *p++;
        for (;;) {
            if (p >= e) return -1;
            if (*p == q) {
                if (p + 1 < e && p[1] == q) { p++; } else { p++; break; }
            }
            if (k + 1 < n) out[k++] = *p;
            p++;
        }
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (p != e) return -1;
    } else {
        while (p < e && k + 1 < n) out[k++] = *p++;
    }
    out[k] = 0;
    return 0;
}

static int answer(char **ans, size_t *an, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static int answer(char **ans, size_t *an, const char *fmt, ...)
{
    char b[128];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    if ((size_t)n >= sizeof b) n = sizeof b - 1;
    *ans = malloc((size_t)n + 2);
    if (!*ans) { *an = 0; return 1; }
    memcpy(*ans, b, (size_t)n);
    (*ans)[n] = '\n'; (*ans)[n + 1] = 0;
    *an = (size_t)n + 1;
    return 1;
}

static int check_pw(const char *pw)
{
    if (g_net.mode == SA_OWN) return pw_hash_ok(pw, g_net.hash);
    if (g_net.mode == SA_WEB) {
        char w[WEB_PASSWORD_MAX + 2];
        web_password_get(w, sizeof w);
        int ok = strcmp(w, WEB_DEFAULT_PASSWORD) && pw_equal(pw, w);   /* never the default */
        memset(w, 0, sizeof w);
        return ok;
    }
    return 1;
}

int scpi_net_filter(const char *cmd, size_t len, char **ans, size_t *an)
{
    *ans = NULL; *an = 0;
    net_load();
    const char *param;
    int h = header(cmd, len, &param);
    const char *e = cmd + len;
    char ip[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, &g_net.peer, ip, sizeof ip);

    if (h == H_STATE) return answer(ans, an, "%d", g_net.ok);
    if (h == H_CDIS) { if (g_net.mode != SA_OFF) g_net.ok = 0; return 1; }
    if (h == H_PASS) {
        char pw[WEB_PASSWORD_MAX + 2];
        if (g_net.mode == SA_OFF) return 1;                 /* nothing to unlock */
        int wait = fails_note(g_net.peer, 0);
        if (wait) {
            char t[64];
            snprintf(t, sizeof t, "Command protected;locked out, try in %d s", wait);
            net_err(-203, t);
            return 1;
        }
        if (param >= e) { net_err(-109, "Missing parameter;the password"); return 1; }
        if (pw_param(param, e, pw, sizeof pw)) { net_err(-102, "Syntax error;text after the password string"); return 1; }
        if (check_pw(pw)) {
            g_net.ok = 1;
            g_net.nerr = 0;
            fails_note(g_net.peer, 2);
            fprintf(stderr, "scpi: %s unlocked with the password\n", ip);
        } else {
            g_net.ok = 0;
            fails_note(g_net.peer, 1);
            fprintf(stderr, "scpi: wrong password from %s\n", ip);
            struct timespec d = { 1, 0 };
            nanosleep(&d, NULL);                            /* one guess a second per connection */
            net_err(-224, "Illegal parameter value;wrong password");
        }
        memset(pw, 0, sizeof pw);
        return 1;
    }
    if (h == H_ERR && (g_net.nerr || !g_net.ok)) {
        if (!g_net.nerr) return answer(ans, an, "0,\"No error\"");
        int c = g_net.err[0].code;
        char t[64];
        memcpy(t, g_net.err[0].text, sizeof t);
        memmove(&g_net.err[0], &g_net.err[1], sizeof g_net.err[0] * (size_t)(g_net.nerr - 1));
        g_net.nerr--;
        return answer(ans, an, "%d,\"%s\"", c, t);
    }
    if (h == H_ERRCOUNT && !g_net.ok) return answer(ans, an, "%d", g_net.nerr);
    if (h == H_CLS) { g_net.nerr = 0; if (!g_net.ok) return 1; }
    if (g_net.ok) return 0;
    net_err(-203, "Command protected;send :SYSTem:PASSword first");
    return 1;
}

/* ------------------------------------------------------------- command */
#define SHOWN_TITLE "SCPI password (shown for 60 s)"

/* a password still on screen is no longer the one in use: take it away,
 * and its text out of the shared overlay file too */
static void hide_shown(void)
{
    ovl_t *o = ovl_map();
    if (!o) return;
    ovl_panel_t *p = &o->panel[OVL_P_USER];
    if (strncmp(p->line[0].text, SHOWN_TITLE, sizeof SHOWN_TITLE - 1)) return;
    p = ovl_begin(o, OVL_P_USER);
    uint32_t seq = p->seq;
    memset(p, 0, sizeof *p);
    p->seq = seq;
    ovl_end(o, OVL_P_USER);
}

static int show_once(const char *pw)
{
    ovl_t *o = ovl_map();
    if (!o) return -1;
    ovl_panel_t *p = ovl_begin(o, OVL_P_USER);
    uint32_t seq = p->seq;
    memset(p, 0, sizeof *p);
    p->seq = seq;
    ovl_line(p, 0, 0xf2c230, "%s", SHOWN_TITLE);
    ovl_line(p, 1, 0xd8dee9, "%s", pw);
    ovl_line(p, 2, 0x9aa5b1, ":SYSTem:PASSword \"%s\"", pw);
    p->corner = OVL_TC; p->box = OVL_BOX_DIM; p->ttl = 60;
    p->show = 1;
    ovl_end(o, OVL_P_USER);
    return 0;
}

static void state_line(char *out, size_t n)
{
    int m = auth_load(NULL, 0);
    snprintf(out, n, "SCPI password: %s", m == SA_OWN ? "own (stored as a hash)" :
             m == SA_WEB ? "the web page's login" : "off (anyone on the network)");
}

int cmd_scpi_password(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "status";
    int menu = !strcmp(sub, "menu");
    if (menu) {
        if (argc < 3) return 2;
        sub = !strcmp(argv[2], "own") ? "random" : argv[2];
    }
    char line[96];
    if (!strcmp(sub, "status")) {
        state_line(line, sizeof line);
        puts(line);
        char acl[NET_ACL_TEXT];
        if (net_allow_text(acl, sizeof acl)) printf("NET_ALLOW: %s\n", acl);
        return 0;
    }
    if (!strcmp(sub, "off")) {
        if (auth_save(SA_OFF, NULL)) { printf("cannot write %s\n", SCPI_AUTH_CONF); return 1; }
        hide_shown();
        puts(menu ? "SCPI password off: anyone on the network" : "SCPI password: off");
        return 0;
    }
    if (!strcmp(sub, "web")) {
        if (web_password_is_default()) {
            puts(menu ? "Web login still default: set it first" :
                 "scpi-password: the web page still has the default password; set a new one first (dsomod password)");
            return 1;
        }
        if (auth_save(SA_WEB, NULL)) { printf("cannot write %s\n", SCPI_AUTH_CONF); return 1; }
        hide_shown();
        puts(menu ? "SCPI password = web login password" : "SCPI password: the web page's login password");
        return 0;
    }
    char pw[WEB_PASSWORD_MAX + 2], hash[128];
    if (!strcmp(sub, "random")) {
        if (pw_random(pw, 10)) { puts("no random numbers"); return 1; }
    } else if (!strcmp(sub, "set") && argc > 2) {
        if (!strcmp(argv[2], "-")) {
            if (!fgets(pw, sizeof pw, stdin)) return 1;
            pw[strcspn(pw, "\r\n")] = 0;
        } else snprintf(pw, sizeof pw, "%s", argv[2]);
        const char *why = web_password_check(pw);
        if (why) { fprintf(stderr, "scpi-password: %s\n", why); return 2; }
    } else {
        fprintf(stderr, "usage: dsomod scpi-password [status] | set NEW|- | random | web | off\n");
        return 2;
    }
    if (pw_hash(pw, hash, sizeof hash) || auth_save(SA_OWN, hash)) {
        printf("cannot write %s\n", SCPI_AUTH_CONF);
        return 1;
    }
    hide_shown();
    if (menu) {
        int shown = !show_once(pw);
        printf("SCPI password: %s%s\n", pw, shown ? " (on screen 60 s)" : "");
    } else if (!strcmp(sub, "random")) printf("SCPI password: %s (stored only as a hash: note it now)\n", pw);
    else puts("SCPI password: set");
    memset(pw, 0, sizeof pw);
    return 0;
}
