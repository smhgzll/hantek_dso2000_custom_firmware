/* netacl.c - NET_ALLOW: which IPv4 addresses may use the network services.
 *
 *   dsomod net-allow                the list in use, and what is wrong with it
 *   dsomod net-allow ADDR...        is each address allowed?
 *   dsomod net-allow --test LIST [ADDR...]   the same for a list given here
 *                                   (exit 1: the list has entries that are skipped)
 *   dsomod net-gate -p PORT -- PROGRAM ARGS...
 *                                   listen on PORT; for each connection from an
 *                                   allowed address run PROGRAM with the socket
 *                                   as stdin/stdout (inetd style). dsomod-net
 *                                   runs SSH through it ("dropbear -i") while
 *                                   NET_ALLOW is set: dropbear 2017.75 has no
 *                                   address list of its own.
 *
 * NET_ALLOW in /etc/dsomod/network.conf (dsomod-net imports it from
 * dsomod_wifi.txt): IPv4 addresses and a.b.c.d/N blocks, separated by
 * spaces or commas, e.g. "192.168.1.0/24 10.0.0.5". Empty or missing: every
 * address may connect, as before. The scope itself (127.0.0.0/8) is always
 * allowed. An entry that is not an address or a block is skipped and
 * reported; a list in which nothing is valid allows only the scope itself
 * (a typo must not open the services to everyone).
 *
 * Each network service checks a new connection with net_allow_ok() right
 * after accept() and closes it at once when the address is not allowed.
 * This is a check in the services, not a firewall: the kernel has no
 * netfilter (docs/SECURITY.md).
 */
#include "dsomod.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#ifndef NET_ALLOW_CONF
#define NET_ALLOW_CONF CONF_DIR "/network.conf"
#endif

static struct {
    int loaded;                          /* the file was read (or found missing) */
    dev_t dev; ino_t ino; off_t size; time_t mtime;
    net_acl_t acl;
} g_cache;

static int parse_addr(const char *s, size_t n, uint32_t *out)
{
    uint32_t a = 0;
    int parts = 0;
    size_t i = 0;
    while (parts < 4) {
        if (i >= n || s[i] < '0' || s[i] > '9') return -1;
        unsigned v = 0; size_t d = 0;
        while (i < n && s[i] >= '0' && s[i] <= '9') {
            v = v * 10 + (unsigned)(s[i++] - '0');
            if (++d > 3 || v > 255) return -1;
        }
        a = a << 8 | v;
        parts++;
        if (parts < 4) { if (i >= n || s[i] != '.') return -1; i++; }
    }
    if (i != n) return -1;
    *out = a;
    return 0;
}

int net_acl_parse(const char *s, net_acl_t *acl, char *err, size_t el)
{
    memset(acl, 0, sizeof *acl);
    if (err && el) err[0] = 0;
    int bad = 0;
    while (*s) {
        size_t sp = strspn(s, " \t,;");
        s += sp;
        if (!*s) break;
        size_t n = strcspn(s, " \t,;");
        acl->given++;
        const char *slash = memchr(s, '/', n);
        uint32_t a = 0, mask = 0xffffffffu;
        int ok = !parse_addr(s, slash ? (size_t)(slash - s) : n, &a);
        if (ok && slash) {
            const char *p = slash + 1;
            size_t pl = n - (size_t)(p - s);
            unsigned bits = 0;
            ok = pl >= 1 && pl <= 2;
            for (size_t i = 0; ok && i < pl; i++) {
                if (p[i] < '0' || p[i] > '9') ok = 0;
                else bits = bits * 10 + (unsigned)(p[i] - '0');
            }
            if (ok && bits > 32) ok = 0;
            mask = bits ? 0xffffffffu << (32 - bits) : 0;
        }
        if (ok && acl->n >= NET_ACL_MAX) {
            if (!bad++ && err && el) snprintf(err, el, "more than %d entries: the rest are ignored", NET_ACL_MAX);
            break;
        }
        if (!ok) {
            if (!bad++ && err && el) snprintf(err, el, "\"%.*s\" is not an address or a.b.c.d/N block", (int)(n > 40 ? 40 : n), s);
        } else {
            acl->net[acl->n] = a & mask;
            acl->mask[acl->n] = mask;
            acl->n++;
        }
        s += n;
    }
    acl->bad = bad;
    return bad ? -1 : 0;
}

int net_acl_ok(const net_acl_t *acl, uint32_t addr_be)
{
    uint32_t a = ntohl(addr_be);
    if ((a >> 24) == 127) return 1;      /* the scope itself */
    if (!acl->given) return 1;           /* no list: everyone */
    for (int i = 0; i < acl->n; i++)
        if ((a & acl->mask[i]) == acl->net[i]) return 1;
    return 0;
}

/* the NET_ALLOW= line of a KEY=VALUE file, without comment and quotes */
static int read_value(const char *path, char *out, size_t n)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[NET_ACL_TEXT + 32];
    out[0] = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "NET_ALLOW=", 10)) continue;
        p += 10;
        char *h = strchr(p, '#'); if (h) *h = 0;
        p[strcspn(p, "\r\n")] = 0;
        size_t l = strlen(p);
        while (l && (p[l - 1] == ' ' || p[l - 1] == '\t')) p[--l] = 0;
        while (*p == ' ' || *p == '\t') { p++; l--; }
        if (l >= 2 && (*p == '"' || *p == '\'') && p[l - 1] == *p) { p[l - 1] = 0; p++; }
        snprintf(out, n, "%s", p);         /* the last line wins, as in conf.c */
    }
    fclose(f);
    return 0;
}

static const net_acl_t *current(void)
{
    struct stat st;
    int have = !stat(NET_ALLOW_CONF, &st);
    if (g_cache.loaded && (have ? st.st_dev == g_cache.dev && st.st_ino == g_cache.ino &&
                                  st.st_size == g_cache.size && st.st_mtime == g_cache.mtime
                                : !g_cache.dev && !g_cache.ino))
        return &g_cache.acl;
    char v[NET_ACL_TEXT], err[96];
    v[0] = 0;
    if (have) read_value(NET_ALLOW_CONF, v, sizeof v);
    net_acl_parse(v, &g_cache.acl, err, sizeof err);
    snprintf(g_cache.acl.text, sizeof g_cache.acl.text, "%s", v);
    if (g_cache.acl.bad) fprintf(stderr, "net-allow: NET_ALLOW: %s\n", err);
    g_cache.loaded = 1;
    g_cache.dev = have ? st.st_dev : 0; g_cache.ino = have ? st.st_ino : 0;
    g_cache.size = have ? st.st_size : 0; g_cache.mtime = have ? st.st_mtime : 0;
    return &g_cache.acl;
}

int net_allow_ok(uint32_t addr_be)
{
    return net_acl_ok(current(), addr_be);
}

int net_allow_text(char *out, size_t n)
{
    const net_acl_t *a = current();
    snprintf(out, n, "%s", a->given ? a->text : "");
    return a->given;
}

static void show(const net_acl_t *a)
{
    if (!a->given) { puts("NET_ALLOW: empty - every address may connect"); return; }
    printf("NET_ALLOW: %s\n", a->text);
    for (int i = 0; i < a->n; i++) {
        struct in_addr x = { htonl(a->net[i]) };
        int bits = 0;
        for (uint32_t m = a->mask[i]; m; m <<= 1) bits++;
        printf("  allowed: %s/%d\n", inet_ntoa(x), bits);
    }
    puts("  allowed: 127.0.0.0/8 (the scope itself, always)");
    if (a->bad) printf("  %d entr%s skipped (not an address or block)%s\n", a->bad, a->bad == 1 ? "y" : "ies",
                       a->n ? "" : ": only the scope itself may connect");
}

int cmd_net_allow(int argc, char **argv)
{
    net_acl_t own;
    const net_acl_t *a;
    int first = 1;
    if (argc > 2 && !strcmp(argv[1], "--test")) {
        char err[96];
        if (net_acl_parse(argv[2], &own, err, sizeof err)) fprintf(stderr, "net-allow: %s\n", err);
        snprintf(own.text, sizeof own.text, "%s", argv[2]);
        a = &own;
        first = 3;
    } else if (argc > 1 && argv[1][0] == '-') {
        fprintf(stderr, "usage: dsomod net-allow [ADDR...] | --test LIST [ADDR...]\n");
        return 2;
    } else a = current();
    if (argc <= first) { show(a); return a->bad ? 1 : 0; }   /* 1: entries skipped */
    int rc = 0;
    for (int i = first; i < argc; i++) {
        struct in_addr x;
        if (!inet_aton(argv[i], &x)) { fprintf(stderr, "net-allow: %s is not an address\n", argv[i]); rc = 2; continue; }
        int ok = net_acl_ok(a, x.s_addr);
        printf("%s %s\n", argv[i], ok ? "allowed" : "refused");
        if (!ok && !rc) rc = 1;
    }
    return rc;
}

/* ------------------------------------------------------------- net-gate */
#define GATE_MAX     10                  /* connections at once */
#define GATE_PER_IP  4                   /* from one address at once */

static struct { pid_t pid; uint32_t ip; } g_kids[GATE_MAX];
static volatile sig_atomic_t g_gate_stop;
static void gate_stop(int s) { (void)s; g_gate_stop = 1; }

static void gate_reap(void)
{
    pid_t p;
    while ((p = waitpid(-1, NULL, WNOHANG)) > 0)
        for (int i = 0; i < GATE_MAX; i++) if (g_kids[i].pid == p) g_kids[i].pid = 0;
}

int cmd_net_gate(int argc, char **argv)
{
    int port = 0, i = 1;
    for (; i < argc && strcmp(argv[i], "--"); i++)
        if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else break;
    if (port <= 0 || port > 65535 || i >= argc || strcmp(argv[i], "--") || i + 1 >= argc || argv[i + 1][0] != '/') {
        fprintf(stderr, "usage: dsomod net-gate -p PORT -- /PROGRAM ARGS...\n");
        return 2;
    }
    char **prog = argv + i + 1;
    int ls = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), one = 1;
    if (ls < 0) { perror("net-gate: socket"); return 1; }
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = INADDR_ANY };
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 8)) {
        fprintf(stderr, "net-gate: port %d: %s\n", port, strerror(errno));
        close(ls);
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = gate_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sa.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    char acl[NET_ACL_TEXT];
    net_allow_text(acl, sizeof acl);
    fprintf(stderr, "net-gate: port %d for %s, NET_ALLOW: %s\n", port, prog[0], acl[0] ? acl : "(empty: everyone)");
    time_t last_log = 0;
    int quiet = 0;
    while (!g_gate_stop) {
        gate_reap();
        struct sockaddr_in ca;
        socklen_t cl = sizeof ca;
        int fd = accept(ls, (struct sockaddr *)&ca, &cl);
        if (fd < 0) {
            if (errno != EINTR) { struct timespec t = { 0, 200000000L }; nanosleep(&t, NULL); }
            continue;
        }
        gate_reap();
        uint32_t ip = ca.sin_addr.s_addr;
        int n = 0, same = 0, slot = -1;
        for (int k = 0; k < GATE_MAX; k++) {
            if (g_kids[k].pid) { n++; same += g_kids[k].ip == ip; }
            else if (slot < 0) slot = k;
        }
        const char *why = !net_allow_ok(ip) ? "not in NET_ALLOW" :
                          slot < 0 ? "too many connections" : same >= GATE_PER_IP ? "too many from it" : NULL;
        if (why) {
            time_t now = time(NULL);                 /* at most one line every 10 s */
            if (now - last_log >= 10) {
                char b[INET_ADDRSTRLEN];
                fprintf(stderr, "net-gate: port %d: %s refused (%s)%s\n", port,
                        inet_ntop(AF_INET, &ca.sin_addr, b, sizeof b) ? b : "?", why,
                        quiet ? " and others" : "");
                last_log = now;
                quiet = 0;
            } else quiet = 1;
            close(fd);
            continue;
        }
        pid_t p = fork();
        if (p == 0) {
            close(ls);
            signal(SIGTERM, SIG_DFL); signal(SIGINT, SIG_DFL);
            signal(SIGPIPE, SIG_DFL); signal(SIGHUP, SIG_DFL);
            setsid();
            dup2(fd, 0);
            dup2(fd, 1);                     /* stderr stays the log */
            if (fd > 2) close(fd);
            execv(prog[0], prog);
            fprintf(stderr, "net-gate: %s: %s\n", prog[0], strerror(errno));
            _exit(127);
        }
        if (p > 0) { g_kids[slot].pid = p; g_kids[slot].ip = ip; }
        close(fd);
    }
    close(ls);
    return 0;
}
