/* mqtt.c - "dsomod mqtt": an MQTT 3.1.1 client that sends the scope's
 * measurements and state to a broker (experimental feature MQTT,
 * docs/MQTT.md).
 *
 *   dsomod mqtt run            the client; dsomod-net (70-network) keeps it
 *                              running while the network is up, the feature
 *                              is on and ENABLED=1
 *   dsomod mqtt switch 0|1     Utility > MQTT: ENABLED in mqtt.conf
 *   dsomod mqtt info           one line (Utility > MQTT Info)
 *   dsomod mqtt status         the client's state and the settings
 *   dsomod mqtt set KEY VALUE  one setting (checked); the client starts again
 *   dsomod mqtt import FILE    settings from a file, dsomod_mqtt.txt on a USB
 *                              stick (dsomod-net imports it when it changes)
 *
 * Topics, under TOPIC (default dsomod/<host name>):
 *   TOPIC/status   "online" when connected, "offline" when it stops (and as
 *                  the broker's will if the connection is lost); retained
 *   TOPIC/meas     every EVERY seconds while there are values: the
 *                  measurements on the scope's screen, as JSON
 *   TOPIC/state    run state, time base, channels, sweep, as JSON; retained,
 *                  sent when it changes (looked at every max(EVERY, 5) s)
 *   TOPIC/cmd      with COMMANDS=1 only: run, stop, single, meas, state
 *                  (retained messages are ignored); the answer goes to
 *                  TOPIC/cmd/result
 * QoS 0 or 1 (QOS), clean session, keep-alive pings, reconnects 2 s after a
 * failure and up to 60 s apart. QoS 1: one message in flight, sent again
 * after 10 s without PUBACK (DUP set); a measurement due meanwhile is
 * skipped. A message without PUBACK when the connection ends is not sent
 * again: the next measurement follows, and the state is sent again after
 * each reconnect.
 * TLS (TLS=1, BearSSL): the broker's certificate must chain to a certificate
 * in CA and carry the name TLS_NAME (default BROKER); the scope's clock must
 * be right (NTP), or the certificate's dates do not check.
 *
 * Settings: /etc/dsomod/mqtt.conf (mode 0600: it holds PASS).
 * State: /tmp/dsomod-mqtt/state (STATE, PID, BROKER, SINCE, SENT, CMDS, ERROR).
 */
#include "dsomod.h"
#include "meas.h"
#include "web_tls.h"
#include <bearssl.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MQTT_CONF   CONF_DIR "/mqtt.conf"
#define MQTT_CA     CONF_DIR "/mqtt-ca.pem"
#define MQTT_RUN    "/tmp/dsomod-mqtt"
#define MQTT_STATE  MQTT_RUN "/state"
#define NET_PIDFILE "/tmp/dsomod-net/mqtt.pid"     /* dsomod-net: the running client */
#define NET_TICK    "/tmp/dsomod-net/tick"
#define PKT_MAX     (16 * 1024)                    /* incoming packets larger than this end the session */
#define IO_TIMEOUT  20                             /* s: a started read or write */
#define ACK_WAIT    10000                          /* ms: PUBACK before sending again */

/* ------------------------------------------------------------ settings */
static const struct { const char *key, *def, *what; } KEYS[] = {
    { "ENABLED",   "0",     "0 or 1: the client runs while the network is up" },
    { "BROKER",    "",      "the broker: host name or IPv4 address" },
    { "PORT",      "",      "1-65535 (empty: 1883, with TLS 8883)" },
    { "TLS",       "0",     "0 or 1" },
    { "CA",        MQTT_CA, "with TLS: the CA certificate(s), PEM, that signed the broker's" },
    { "TLS_NAME",  "",      "with TLS: the name in the broker's certificate (empty: BROKER)" },
    { "USER",      "",      "user name (empty: none)" },
    { "PASS",      "",      "password (with USER)" },
    { "CLIENT_ID", "",      "1-23 letters, digits, - or _ (empty: dsomod- and 8 random hex digits)" },
    { "TOPIC",     "",      "topic prefix, no + or # (empty: dsomod/<host name>)" },
    { "EVERY",     "10",    "seconds between measurement messages, 1-3600" },
    { "QOS",       "0",     "0 or 1" },
    { "KEEPALIVE", "60",    "seconds, 10-600" },
    { "COMMANDS",  "0",     "0 or 1: accept run, stop, single, meas, state on TOPIC/cmd" },
};
#define NKEYS ((int)(sizeof KEYS / sizeof KEYS[0]))

typedef struct {
    char broker[96], user[96], pass[96], client[32], topic[100], ca[96], tls_name[96];
    int enabled, port, tls, every, qos, keepalive, commands;
} cfg_t;

static int key_index(const char *k)
{
    for (int i = 0; i < NKEYS; i++) if (!strcmp(KEYS[i].key, k)) return i;
    return -1;
}

static int is_num(const char *v, long lo, long hi, long *out)
{
    char *e;
    if (!*v) return 0;
    long x = strtol(v, &e, 10);
    if (*e || x < lo || x > hi) return 0;
    if (out) *out = x;
    return 1;
}

/* NULL = the value is fine for the key, else why not */
static const char *check(const char *k, const char *v)
{
    size_t n = strlen(v);
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)v[i] < 0x20 || v[i] == 0x7f) return "control characters are not allowed";
    if (n > 95) return "longer than 95 characters";
    if (strchr(v, '#')) return "# is not allowed (it starts a comment in the settings file)";
    if (n && (isspace((unsigned char)v[0]) || isspace((unsigned char)v[n - 1]))) return "no spaces at the start or the end";
    if (!strcmp(k, "ENABLED") || !strcmp(k, "TLS") || !strcmp(k, "COMMANDS") || !strcmp(k, "QOS"))
        return is_num(v, 0, 1, NULL) ? NULL : "must be 0 or 1";
    if (!strcmp(k, "BROKER")) {
        for (size_t i = 0; i < n; i++)
            if (!isalnum((unsigned char)v[i]) && v[i] != '.' && v[i] != '-') return "a host name or an IPv4 address";
        return NULL;
    }
    if (!strcmp(k, "PORT")) return !n || is_num(v, 1, 65535, NULL) ? NULL : "must be 1-65535";
    if (!strcmp(k, "EVERY")) return is_num(v, 1, 3600, NULL) ? NULL : "must be 1-3600 (seconds)";
    if (!strcmp(k, "KEEPALIVE")) return is_num(v, 10, 600, NULL) ? NULL : "must be 10-600 (seconds)";
    if (!strcmp(k, "CLIENT_ID")) {
        if (n > 23) return "at most 23 characters";
        for (size_t i = 0; i < n; i++)
            if (!isalnum((unsigned char)v[i]) && v[i] != '-' && v[i] != '_') return "letters, digits, - and _ only";
        return NULL;
    }
    if (!strcmp(k, "TOPIC")) {
        if (strpbrk(v, "+#")) return "no + or # (they are wildcards)";
        if (n && (v[0] == '/' || v[n - 1] == '/')) return "must not start or end with /";
        return NULL;
    }
    if (!strcmp(k, "CA")) return !n || v[0] == '/' ? NULL : "an absolute path";
    if (!strcmp(k, "TLS_NAME")) {
        for (size_t i = 0; i < n; i++)
            if (!isalnum((unsigned char)v[i]) && v[i] != '.' && v[i] != '-' && v[i] != '*') return "a host name";
        return NULL;
    }
    return NULL;                                  /* USER, PASS: any printable text */
}

static void cfg_load(cfg_t *c, conf_t *cf)
{
    memset(cf, 0, sizeof *cf);
    conf_load(cf, MQTT_CONF);
    memset(c, 0, sizeof *c);
#define S(f, k) snprintf(c->f, sizeof c->f, "%s", conf_get(cf, k, KEYS[key_index(k)].def))
    S(broker, "BROKER"); S(user, "USER"); S(pass, "PASS"); S(client, "CLIENT_ID");
    S(topic, "TOPIC"); S(ca, "CA"); S(tls_name, "TLS_NAME");
#undef S
    c->enabled = conf_int(cf, "ENABLED", 0) == 1;
    c->tls = conf_int(cf, "TLS", 0) == 1;
    c->port = (int)conf_int(cf, "PORT", 0);
    if (c->port < 1 || c->port > 65535) c->port = c->tls ? 8883 : 1883;
    c->every = (int)conf_int(cf, "EVERY", 10);
    if (c->every < 1 || c->every > 3600) c->every = 10;
    c->qos = conf_int(cf, "QOS", 0) == 1;
    c->keepalive = (int)conf_int(cf, "KEEPALIVE", 60);
    if (c->keepalive < 10 || c->keepalive > 600) c->keepalive = 60;
    c->commands = conf_int(cf, "COMMANDS", 0) == 1;
    if (!c->ca[0]) snprintf(c->ca, sizeof c->ca, "%s", MQTT_CA);
    if (!c->topic[0]) {
        char h[64] = "";
        if (gethostname(h, sizeof h - 1)) h[0] = 0;
        h[sizeof h - 1] = 0;
        for (char *p = h; *p; p++) if (*p == '+' || *p == '#' || *p == '/') *p = '_';
        snprintf(c->topic, sizeof c->topic, "dsomod/%s", h[0] ? h : "scope");
    }
}

static int cfg_save(conf_t *cf)
{
    mkdir(CONF_DIR, 0755);
    int r = conf_save(cf, MQTT_CONF, "# dsomod MQTT client (docs/MQTT.md): dsomod mqtt set KEY VALUE\n");
    chmod(MQTT_CONF, 0600);                       /* PASS */
    return r;
}

/* ------------------------------------------------------------ state file */
static struct { char state[24], broker[110], error[160]; long since, sent, cmds; } S;

static void state_write(void)
{
    mkdir(MQTT_RUN, 0755);
    FILE *f = fopen(MQTT_STATE ".new", "w");
    if (!f) return;
    fprintf(f, "STATE=%s\nPID=%d\nBROKER=%s\nSINCE=%ld\nSENT=%ld\nCMDS=%ld\nERROR=%s\n",
            S.state, (int)getpid(), S.broker, S.since, S.sent, S.cmds, S.error);
    fclose(f);
    rename(MQTT_STATE ".new", MQTT_STATE);
}

static void set_state(const char *st, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void set_state(const char *st, const char *fmt, ...)
{
    if (strcmp(S.state, st)) S.since = (long)time(NULL);
    snprintf(S.state, sizeof S.state, "%s", st);
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(S.error, sizeof S.error, fmt, ap);
        va_end(ap);
        fprintf(stderr, "mqtt: %s: %s\n", st, S.error);
    } else S.error[0] = 0;
    state_write();
}

/* ------------------------------------------------------------ connection */
static volatile sig_atomic_t g_stop;
static void on_signal(int s) { (void)s; g_stop = 1; }

static long long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

typedef struct {
    int fd, tls;
    br_ssl_client_context sc;
    br_x509_minimal_context xc;
    br_sslio_context io;
    br_x509_trust_anchor ta[8];
    size_t nta;
    unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
} conn_t;

static int sock_read(void *ctx, unsigned char *b, size_t n)
{
    for (;;) {
        ssize_t r = read(*(int *)ctx, b, n);
        if (r > 0) return (int)r;
        if (r < 0 && errno == EINTR && !g_stop) continue;
        return -1;
    }
}

static int sock_write(void *ctx, const unsigned char *b, size_t n)
{
    for (;;) {
        ssize_t r = write(*(int *)ctx, b, n);
        if (r > 0) return (int)r;
        if (r < 0 && errno == EINTR && !g_stop) continue;
        return -1;
    }
}

static int c_write(conn_t *k, const void *p, size_t n)
{
    if (k->tls) return br_sslio_write_all(&k->io, p, n) || br_sslio_flush(&k->io) ? -1 : 0;
    const unsigned char *b = p;
    while (n) {
        int w = sock_write(&k->fd, b, n);
        if (w <= 0) return -1;
        b += w; n -= (size_t)w;
    }
    return 0;
}

static int c_read(conn_t *k, void *p, size_t n)
{
    if (k->tls) return br_sslio_read_all(&k->io, p, n) ? -1 : 0;
    unsigned char *b = p;
    while (n) {
        int r = sock_read(&k->fd, b, n);
        if (r <= 0) return -1;
        b += r; n -= (size_t)r;
    }
    return 0;
}

/* decrypted bytes waiting inside BearSSL (poll() on the socket would not see them) */
static int c_pending(conn_t *k)
{
    return k->tls && (br_ssl_engine_current_state(&k->sc.eng) & BR_SSL_RECVAPP);
}

static const char *tls_error(conn_t *k, const char *name)
{
    static char m[160];
    int e = k->tls ? br_ssl_engine_last_error(&k->sc.eng) : 0;
    switch (e) {
    case 0: return NULL;
    case BR_ERR_X509_NOT_TRUSTED: return "TLS: the broker's certificate is not signed by a certificate in CA";
    case BR_ERR_X509_EXPIRED:     return "TLS: the certificate is not valid at the scope's time (set the clock: NTP)";
    case BR_ERR_X509_BAD_SERVER_NAME:
        snprintf(m, sizeof m, "TLS: the certificate is not for \"%.60s\" (TLS_NAME)", name);
        return m;
    default:
        snprintf(m, sizeof m, "TLS error %d (BearSSL)", e);
        return m;
    }
}

/* the CA file's certificates as trust anchors (BearSSL's tools/certs.c, in short) */
typedef struct { unsigned char *b; size_t n; } dn_t;
static void dn_add(void *ctx, const void *p, size_t n)
{
    dn_t *d = ctx;
    unsigned char *b = realloc(d->b, d->n + n);
    if (!b) return;
    memcpy(b + d->n, p, n);
    d->b = b; d->n += n;
}

static void *dup_mem(const void *p, size_t n)
{
    void *d = malloc(n ? n : 1);
    if (d && n) memcpy(d, p, n);
    return d;
}

static int load_anchors(conn_t *k, const char *path, char *err, size_t en)
{
    tls_obj_t o[8];
    int n = tls_file_objects(path, o, 8);
    if (n < 0) { snprintf(err, en, "TLS: cannot read the CA file %.80s", path); return -1; }
    k->nta = 0;
    for (int i = 0; i < n; i++) {
        if ((!o[i].name[0] || strstr(o[i].name, "CERTIFICATE")) && k->nta < 8) {
            br_x509_decoder_context xd;
            dn_t dn = {0};
            br_x509_decoder_init(&xd, dn_add, &dn);
            br_x509_decoder_push(&xd, o[i].der, o[i].len);
            const br_x509_pkey *pk = br_x509_decoder_get_pkey(&xd);
            if (pk && dn.b) {
                br_x509_trust_anchor *t = &k->ta[k->nta];
                t->dn.data = dn.b; t->dn.len = dn.n; dn.b = NULL;
                t->flags = br_x509_decoder_isCA(&xd) ? BR_X509_TA_CA : 0;
                t->pkey.key_type = pk->key_type;
                if (pk->key_type == BR_KEYTYPE_RSA) {
                    t->pkey.key.rsa.n = dup_mem(pk->key.rsa.n, pk->key.rsa.nlen);
                    t->pkey.key.rsa.nlen = pk->key.rsa.nlen;
                    t->pkey.key.rsa.e = dup_mem(pk->key.rsa.e, pk->key.rsa.elen);
                    t->pkey.key.rsa.elen = pk->key.rsa.elen;
                } else {
                    t->pkey.key.ec.curve = pk->key.ec.curve;
                    t->pkey.key.ec.q = dup_mem(pk->key.ec.q, pk->key.ec.qlen);
                    t->pkey.key.ec.qlen = pk->key.ec.qlen;
                }
                k->nta++;
            }
            free(dn.b);
        }
        free(o[i].der);
    }
    if (!k->nta) { snprintf(err, en, "TLS: no certificate in the CA file %.80s", path); return -1; }
    return 0;
}

static void free_anchors(conn_t *k)
{
    for (size_t i = 0; i < k->nta; i++) {
        br_x509_trust_anchor *t = &k->ta[i];
        free(t->dn.data);
        if (t->pkey.key_type == BR_KEYTYPE_RSA) { free(t->pkey.key.rsa.n); free(t->pkey.key.rsa.e); }
        else free(t->pkey.key.ec.q);
    }
    k->nta = 0;
}

static int tcp_connect(uint32_t ip_be, int port, char *err, size_t en)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) { snprintf(err, en, "socket: %s", strerror(errno)); return -1; }
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    a.sin_addr.s_addr = ip_be;
    int fl = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int r = connect(fd, (struct sockaddr *)&a, sizeof a);
    if (r && errno == EINPROGRESS) {
        struct pollfd p = { fd, POLLOUT, 0 };
        r = poll(&p, 1, 10000);
        if (r == 1) {
            int so = 0;
            socklen_t sl = sizeof so;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &so, &sl);
            r = so ? (errno = so, -1) : 0;
        } else { errno = r == 0 ? ETIMEDOUT : errno; r = -1; }
    }
    if (r) {
        snprintf(err, en, "%s:%d: %s", inet_ntoa(a.sin_addr), port, strerror(errno));
        close(fd);
        return -1;
    }
    fcntl(fd, F_SETFL, fl);
    struct timeval tv = { IO_TIMEOUT, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
    return fd;
}

static conn_t *open_conn(const cfg_t *c, char *err, size_t en)
{
    struct in_addr ia;
    uint32_t ips[4];
    int nip = 0;
    if (inet_aton(c->broker, &ia)) ips[nip++] = ia.s_addr;
    else {
        char e[120] = "";
        nip = dns_lookup(c->broker, ips, 4, e, sizeof e);
        if (nip <= 0) { snprintf(err, en, "%.60s: %s", c->broker, e[0] ? e : "no address"); return NULL; }
    }
    const char *name = c->tls_name[0] ? c->tls_name : c->broker;
    if (c->tls && inet_aton(name, &ia)) {
        snprintf(err, en, "TLS: BROKER is an address; set TLS_NAME to the name in the broker's certificate");
        return NULL;
    }
    conn_t *k = calloc(1, sizeof *k);
    if (!k) { snprintf(err, en, "out of memory"); return NULL; }
    k->fd = -1;
    if (c->tls && load_anchors(k, c->ca, err, en)) { free(k); return NULL; }
    for (int i = 0; i < nip && k->fd < 0; i++) k->fd = tcp_connect(ips[i], c->port, err, en);
    if (k->fd < 0) { free_anchors(k); free(k); return NULL; }
    if (c->tls) {
        k->tls = 1;
        br_ssl_client_init_full(&k->sc, &k->xc, k->ta, k->nta);
        br_ssl_engine_set_buffer(&k->sc.eng, k->iobuf, sizeof k->iobuf, 1);
        br_ssl_client_reset(&k->sc, name, 0);
        br_sslio_init(&k->io, &k->sc.eng, sock_read, &k->fd, sock_write, &k->fd);
    }
    return k;
}

/* clean: send TLS's close_notify (without waiting for the broker's) */
static void close_conn(conn_t *k, int clean)
{
    if (!k) return;
    if (k->tls && clean) { br_ssl_engine_close(&k->sc.eng); br_sslio_flush(&k->io); }
    if (k->fd >= 0) close(k->fd);
    free_anchors(k);
    free(k);
}

/* ------------------------------------------------------------ packets */
enum { CONNECT = 1, CONNACK, PUBLISH, PUBACK, PUBREC, PUBREL, PUBCOMP, SUBSCRIBE, SUBACK,
       UNSUBSCRIBE, UNSUBACK, PINGREQ, PINGRESP, DISCONNECT };

typedef struct { unsigned char b[PKT_MAX]; size_t n; int bad; } pk_t;
static void p8(pk_t *p, int v) { if (p->n < sizeof p->b) p->b[p->n++] = (unsigned char)v; else p->bad = 1; }
static void p16(pk_t *p, int v) { p8(p, v >> 8 & 0xff); p8(p, v & 0xff); }
static void praw(pk_t *p, const void *d, size_t n)
{
    if (p->n + n > sizeof p->b) { p->bad = 1; return; }
    memcpy(p->b + p->n, d, n);
    p->n += n;
}
static void pstr(pk_t *p, const char *s) { size_t n = strlen(s); p16(p, (int)n); praw(p, s, n); }

static long long g_last_tx;                   /* when a packet was last sent (keep-alive) */

static int send_pkt(conn_t *k, int head, const pk_t *body)
{
    unsigned char h[5];
    size_t hn = 0, rl = body ? body->n : 0;
    if (body && body->bad) return -1;
    h[hn++] = (unsigned char)head;
    do { unsigned char d = rl & 127; rl >>= 7; if (rl) d |= 128; h[hn++] = d; } while (rl && hn < 5);
    static unsigned char out[PKT_MAX + 8];
    memcpy(out, h, hn);
    if (body) memcpy(out + hn, body->b, body->n);
    if (c_write(k, out, hn + (body ? body->n : 0))) return -1;
    g_last_tx = mono_ms();
    return 0;
}

/* one packet: its first byte; the body in b (at most cap); -1 on an error */
static int read_pkt(conn_t *k, unsigned char *b, size_t cap, size_t *len)
{
    unsigned char h, d;
    if (c_read(k, &h, 1)) return -1;
    size_t rl = 0;
    int i = 0;
    do {
        if (i == 4 || c_read(k, &d, 1)) return -1;
        rl |= (size_t)(d & 127) << (7 * i++);
    } while (d & 128);
    if (rl > cap) { errno = EMSGSIZE; return -1; }
    if (rl && c_read(k, b, rl)) return -1;
    *len = rl;
    return h;
}

/* ------------------------------------------------------------ the session */
static cfg_t C;
static uint16_t g_id = 1;
static struct { int on; uint16_t id; char topic[128]; char payload[4096]; size_t plen; int retain, tries; long long t; } Q;

static uint16_t next_id(void) { if (++g_id == 0) g_id = 1; return g_id; }

static int publish_raw(conn_t *k, const char *topic, const void *data, size_t n, int qos, int retain, int dup, uint16_t id)
{
    static pk_t p;
    p.n = 0; p.bad = 0;
    pstr(&p, topic);
    if (qos) p16(&p, id);
    praw(&p, data, n);
    return send_pkt(k, PUBLISH << 4 | (dup ? 8 : 0) | qos << 1 | (retain ? 1 : 0), &p);
}

/* 1 sent, 0 skipped (a QoS 1 message is still waiting for PUBACK), -1 error */
static int publish(conn_t *k, const char *sub, const char *payload, int retain)
{
    char topic[128];
    snprintf(topic, sizeof topic, "%s/%s", C.topic, sub);
    size_t n = strlen(payload);
    if (!C.qos) {
        if (publish_raw(k, topic, payload, n, 0, retain, 0, 0)) return -1;
        S.sent++;
        return 1;
    }
    if (Q.on) return 0;
    if (n > sizeof Q.payload) n = sizeof Q.payload;
    Q.on = 1; Q.id = next_id(); Q.retain = retain; Q.tries = 1; Q.t = mono_ms();
    snprintf(Q.topic, sizeof Q.topic, "%s", topic);
    memcpy(Q.payload, payload, n); Q.plen = n;
    return publish_raw(k, Q.topic, Q.payload, Q.plen, 1, retain, 0, Q.id) ? -1 : 1;
}

static int connect_mqtt(conn_t *k, char *err, size_t en)
{
    static pk_t p;
    p.n = 0; p.bad = 0;
    pstr(&p, "MQTT");
    p8(&p, 4);                                         /* 3.1.1 */
    int flags = 0x02 | 0x04 | C.qos << 3 | 0x20;       /* clean session, will (retained) */
    if (C.user[0]) flags |= 0x80 | (C.pass[0] ? 0x40 : 0);
    p8(&p, flags);
    p16(&p, C.keepalive);
    pstr(&p, C.client);
    char will[128];
    snprintf(will, sizeof will, "%s/status", C.topic);
    pstr(&p, will);
    pstr(&p, "offline");
    if (C.user[0]) { pstr(&p, C.user); if (C.pass[0]) pstr(&p, C.pass); }
    if (send_pkt(k, CONNECT << 4, &p)) {
        const char *t = tls_error(k, C.tls_name[0] ? C.tls_name : C.broker);
        snprintf(err, en, "%s", t ? t : "the broker closed the connection");
        return -1;
    }
    struct pollfd pf = { k->fd, POLLIN, 0 };
    if (!c_pending(k) && poll(&pf, 1, 10000) != 1) { snprintf(err, en, "no CONNACK within 10 s"); return -1; }
    unsigned char b[8];
    size_t n;
    int h = read_pkt(k, b, sizeof b, &n);
    if (h < 0) {
        const char *t = tls_error(k, C.tls_name[0] ? C.tls_name : C.broker);
        snprintf(err, en, "%s", t ? t : "the broker closed the connection");
        return -1;
    }
    if (h >> 4 != CONNACK || n < 2) { snprintf(err, en, "no CONNACK (packet type %d)", h >> 4); return -1; }
    static const char *const why[] = { "", "protocol 3.1.1 not accepted", "client ID refused",
        "broker unavailable", "bad user name or password", "not authorised" };
    if (b[1]) { snprintf(err, en, "refused: %s", b[1] < 6 ? why[b[1]] : "unknown code"); return -1; }
    return 0;
}

/* -------------------------------------------- measurements and state as JSON */
static void js_num(char *o, size_t n, double v)
{
    if (v != v || v > 1e30 || v < -1e30) snprintf(o, n, "null");
    else snprintf(o, n, "%.6g", v);
}

static void meas_json(char *o, size_t on, int *have)
{
    meas_t m;
    meas_read(&m);
    *have = m.status == 1;
    size_t k = (size_t)snprintf(o, on, "{\"time\":%ld,\"meas\":[", (long)time(NULL));
    for (int i = 0; *have && i < m.slots.n && k < on; i++) {
        int ch = m.slots.ch[i], it = m.slots.item[i];
        char v[32];
        if (m.mask[ch] >> it & 1) js_num(v, sizeof v, m.v[ch][it]); else snprintf(v, sizeof v, "null");
        k += (size_t)snprintf(o + k, on - k, "%s{\"ch\":\"%s\",\"name\":\"%s\",\"unit\":\"%s\",\"value\":%s}",
                              i ? "," : "", meas_ch_name[ch], meas_item_name[it], meas_item_unit[it], v);
    }
    if (k < on) snprintf(o + k, on - k, "]}");
}

/* one SCPI answer as a JSON value: a number or a string; with yesno,
 * ON/1 and OFF/0 are true and false. -1: no answer */
static int scpi_json(int fd, const char *q, int yesno, char *o, size_t on)
{
    char *a = NULL;
    size_t n = 0;
    if (scpi_ask(fd, q, strlen(q), &a, &n, 3000) || !a) { free(a); return -1; }
    while (n && (a[n - 1] == '\n' || a[n - 1] == '\r' || a[n - 1] == ' ')) n--;
    a[n] = 0;
    if (!n) { free(a); return -1; }
    char *e;
    double v = strtod(a, &e);
    if (yesno && (!strcmp(a, "ON") || !strcmp(a, "1"))) snprintf(o, on, "true");
    else if (yesno && (!strcmp(a, "OFF") || !strcmp(a, "0"))) snprintf(o, on, "false");
    else if (n && !*e) js_num(o, on, v);
    else {
        size_t k = 0;
        o[k++] = '"';
        for (size_t i = 0; i < n && k + 3 < on; i++) if (a[i] != '"' && a[i] != '\\' && (unsigned char)a[i] >= 0x20) o[k++] = a[i];
        o[k++] = '"'; o[k] = 0;
    }
    free(a);
    return 0;
}

/* 0, or -1 when an answer is missing: then nothing is sent this time (a late
 * answer must not be taken for the next query's, so the connection goes too) */
static int state_json(char *o, size_t on)
{
    static const struct { const char *key, *q; int yesno; } Q_[] = {
        { "running", ":RUNning?", 1 }, { "timebase", ":TIMebase:SCALe?", 0 }, { "sweep", ":TRIGger:SWEep?", 0 },
        { "ch1_on", ":CHANnel1:DISPlay?", 1 }, { "ch1_scale", ":CHANnel1:SCALe?", 0 }, { "ch1_coupling", ":CHANnel1:COUPling?", 0 },
        { "ch2_on", ":CHANnel2:DISPlay?", 1 }, { "ch2_scale", ":CHANnel2:SCALe?", 0 }, { "ch2_coupling", ":CHANnel2:COUPling?", 0 },
    };
    int fd = scpi_open();
    if (fd < 0) return -1;
    size_t k = (size_t)snprintf(o, on, "{");
    for (size_t i = 0; i < sizeof Q_ / sizeof Q_[0] && k < on; i++) {
        char v[64];
        if (scpi_json(fd, Q_[i].q, Q_[i].yesno, v, sizeof v)) { close(fd); return -1; }
        k += (size_t)snprintf(o + k, on - k, "%s\"%s\":%s", i ? "," : "", Q_[i].key, v);
    }
    if (k < on) snprintf(o + k, on - k, "}");
    close(fd);
    return 0;
}

/* ------------------------------------------------------------ commands */
static char g_last_state[1024];               /* the state last sent (sent again when it changes) */

static int command(conn_t *k, const unsigned char *p, size_t n, long long *next_meas, long long *next_state)
{
    char c[40];
    size_t j = 0;
    for (size_t i = 0; i < n && j < sizeof c - 1; i++)
        if (!isspace(p[i])) c[j++] = (char)tolower(p[i]);
    c[j] = 0;
    S.cmds++;
    char res[96];
    int r = 0;
    if (!strcmp(c, "run") || !strcmp(c, "stop")) {
        const char *q = c[0] == 'r' ? ":RUNning ON" : ":RUNning OFF";
        char *a = NULL;
        size_t an = 0;
        r = scpi_call(q, strlen(q), &a, &an, 3000);
        free(a);
        snprintf(res, sizeof res, r ? "error %s: %s" : "ok %s", c, r ? scpi_strerror(r) : "");
    } else if (!strcmp(c, "single")) {
        r = panel_press("single");
        snprintf(res, sizeof res, r ? "error single: no front panel device" : "ok single");
    } else if (!strcmp(c, "meas") || !strcmp(c, "state")) {
        if (c[0] == 'm') *next_meas = 0; else { *next_state = 0; g_last_state[0] = 0; }
        snprintf(res, sizeof res, "ok %s", c);
    } else
        snprintf(res, sizeof res, "refused: \"%.40s\" (run, stop, single, meas, state)", c);
    if (*next_state && (!strcmp(c, "run") || !strcmp(c, "stop") || !strcmp(c, "single")))
        *next_state = mono_ms() + 1000;               /* the new state soon */
    return publish(k, "cmd/result", res, 0) < 0 ? -1 : 0;
}

/* ------------------------------------------------------------ the loop */
static int session(conn_t *k, char *err, size_t en)
{
    if (connect_mqtt(k, err, en)) return -1;
    set_state("connected", NULL);
    Q.on = 0;
    if (publish(k, "status", "online", 1) < 0) { snprintf(err, en, "send failed"); return -1; }
    char cmd_topic[128];
    snprintf(cmd_topic, sizeof cmd_topic, "%s/cmd", C.topic);
    if (C.commands) {
        static pk_t p;
        p.n = 0; p.bad = 0;
        p16(&p, next_id());
        pstr(&p, cmd_topic);
        p8(&p, C.qos);
        if (send_pkt(k, SUBSCRIBE << 4 | 2, &p)) { snprintf(err, en, "send failed"); return -1; }
    }
    long long now = mono_ms(), next_meas = now + 500, next_state = now + 1500, ping = 0;
    int state_every = C.every < 5 ? 5000 : C.every * 1000;
    static char buf[8192], sbuf[sizeof g_last_state];
    g_last_state[0] = 0;
    static unsigned char in[PKT_MAX];
    while (!g_stop) {
        now = mono_ms();
        if (Q.on && now - Q.t > ACK_WAIT) {                    /* QoS 1: no PUBACK yet */
            if (Q.tries >= 3) { snprintf(err, en, "no PUBACK after 3 sends"); return -1; }
            if (publish_raw(k, Q.topic, Q.payload, Q.plen, 1, Q.retain, 1, Q.id)) { snprintf(err, en, "send failed"); return -1; }
            Q.tries++; Q.t = now;
        }
        if (now >= next_meas) {
            int have;
            meas_json(buf, sizeof buf, &have);
            if (have && publish(k, "meas", buf, 0) < 0) { snprintf(err, en, "send failed"); return -1; }
            next_meas = (next_meas && now - next_meas < C.every * 1000LL ? next_meas : now) + C.every * 1000LL;
            state_write();
        }
        if (now >= next_state) {
            if (!state_json(sbuf, sizeof sbuf) && strcmp(sbuf, g_last_state)) {
                int r = publish(k, "state", sbuf, 1);
                if (r < 0) { snprintf(err, en, "send failed"); return -1; }
                if (r > 0) memcpy(g_last_state, sbuf, sizeof g_last_state);
            }
            next_state = now + state_every;
        }
        now = mono_ms();
        if (ping && now - ping > C.keepalive * 1000LL) { snprintf(err, en, "no PINGRESP within %d s", C.keepalive); return -1; }
        if (!ping && now - g_last_tx >= C.keepalive * 750LL) {
            if (send_pkt(k, PINGREQ << 4, NULL)) { snprintf(err, en, "send failed"); return -1; }
            ping = now;
        }
        long long due = next_meas < next_state ? next_meas : next_state;
        long long kd = g_last_tx + C.keepalive * 750LL;
        if (!ping && kd < due) due = kd;
        if (Q.on && Q.t + ACK_WAIT < due) due = Q.t + ACK_WAIT;
        int wait = due > now ? (int)(due - now) : 0;
        if (wait > 1000) wait = 1000;                          /* g_stop, and a changed clock */
        if (!c_pending(k)) {
            struct pollfd pf = { k->fd, POLLIN, 0 };
            int r = poll(&pf, 1, wait);
            if (r <= 0) continue;
        }
        size_t n;
        int h = read_pkt(k, in, sizeof in, &n);
        if (h < 0) {
            const char *t = tls_error(k, C.tls_name[0] ? C.tls_name : C.broker);
            snprintf(err, en, "%s", t ? t : errno == EMSGSIZE ? "a packet from the broker is too large" : "the broker closed the connection");
            return -1;
        }
        switch (h >> 4) {
        case PINGRESP: ping = 0; break;
        case PUBACK:
            if (n >= 2 && Q.on && (in[0] << 8 | in[1]) == Q.id) { Q.on = 0; S.sent++; }
            break;
        case SUBACK:
            if (n >= 3 && in[2] == 0x80) { snprintf(err, en, "the broker refused the subscription to %s", cmd_topic); return -1; }
            break;
        case PUBLISH: {
            int qos = h >> 1 & 3;
            if (n < 2) break;
            size_t tl = (size_t)(in[0] << 8 | in[1]), at = 2 + tl;
            if (at + (qos ? 2 : 0) > n) break;
            uint16_t id = qos ? (uint16_t)(in[at] << 8 | in[at + 1]) : 0;
            if (qos) at += 2;
            if (qos == 1) {
                static pk_t a;
                a.n = 0; a.bad = 0;
                p16(&a, id);
                if (send_pkt(k, PUBACK << 4, &a)) { snprintf(err, en, "send failed"); return -1; }
            }
            /* QoS 2 is never asked for (SUBSCRIBE with QOS 0 or 1) */
            if (C.commands && !(h & 1) && tl == strlen(cmd_topic) && !memcmp(in + 2, cmd_topic, tl) &&
                command(k, in + at, n - at, &next_meas, &next_state)) {
                snprintf(err, en, "send failed");
                return -1;
            }
            break;
        }
        default: break;
        }
    }
    /* stopped (dsomod-net, a setting changed): say so, then leave cleanly */
    char topic[128];
    snprintf(topic, sizeof topic, "%s/status", C.topic);
    publish_raw(k, topic, "offline", 7, C.qos, 1, 0, next_id());
    send_pkt(k, DISCONNECT << 4, NULL);
    return 0;
}

static void nap(int s)
{
    for (int i = 0; i < s * 10 && !g_stop; i++) {
        struct timespec t = { 0, 100000000L };
        nanosleep(&t, NULL);
    }
}

static int run(void)
{
    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    conf_t cf;
    cfg_load(&C, &cf);
    if (!C.client[0]) {                       /* once: a random ID, kept */
        unsigned char r[4] = {0};
        int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) { if (read(fd, r, sizeof r) < 0) {} close(fd); }
        snprintf(C.client, sizeof C.client, "dsomod-%02x%02x%02x%02x", r[0], r[1], r[2], r[3]);
        conf_set(&cf, "CLIENT_ID", C.client);
        cfg_save(&cf);
    }
    snprintf(S.broker, sizeof S.broker, "%s:%d%s", C.broker, C.port, C.tls ? " (TLS)" : "");
    if (!C.broker[0]) {
        set_state("no-broker", "no BROKER set (dsomod_mqtt.txt on a USB stick, or dsomod mqtt set BROKER ...)");
        while (!g_stop) pause();
        set_state("stopped", NULL);
        return 0;
    }
    int backoff = 2;
    while (!g_stop) {
        char err[200] = "";
        set_state("connecting", NULL);
        conn_t *k = open_conn(&C, err, sizeof err);
        if (k) {
            if (!session(k, err, sizeof err)) { close_conn(k, 1); break; }
            close_conn(k, 0);
            if (!strcmp(S.state, "connected")) backoff = 2;   /* it was up: try again soon */
        }
        set_state("error", "%s (again in %d s)", err, backoff);
        nap(backoff);
        backoff = backoff * 2 > 60 ? 60 : backoff * 2;
    }
    set_state("stopped", NULL);
    return 0;
}

/* ------------------------------------------------------------ commands */
/* the running client starts again (dsomod-net restarts it within 2 s) */
static void restart_client(void)
{
    char b[32];
    FILE *f = fopen(NET_PIDFILE, "r");
    int pid = f && fgets(b, sizeof b, f) ? atoi(b) : 0;
    if (f) fclose(f);
    if (pid > 1) {
        char p[64], cmd[256] = "";
        snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
        FILE *c = fopen(p, "r");
        size_t n = c ? fread(cmd, 1, sizeof cmd - 1, c) : 0;
        if (c) fclose(c);
        for (size_t i = 0; i < n; i++) if (!cmd[i]) cmd[i] = ' ';
        cmd[n] = 0;
        if (strstr(cmd, "dsomod mqtt run")) kill(pid, SIGTERM);
    }
    int fd = open(NET_TICK, O_RDWR | O_NONBLOCK);
    if (fd >= 0) { if (write(fd, "x\n", 2) < 0) {} close(fd); }
}

static int set_one(conf_t *cf, const char *k, const char *v)
{
    int i = key_index(k);
    if (i < 0) { fprintf(stderr, "mqtt: unknown setting %s\n", k); return -1; }
    const char *e = check(k, v);
    if (e) { fprintf(stderr, "mqtt: %s: %s\n", k, e); return -1; }
    conf_set(cf, k, v);
    return 0;
}

static int line_count;
/* KEY=VALUE lines (# comments; quotes around VALUE are dropped); CA_FILE=NAME
 * copies NAME (next to the file) to CA. Nothing changes unless all lines are good. */
static int import(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "mqtt: %s: %s\n", path, strerror(errno)); return -1; }
    conf_t cf;
    memset(&cf, 0, sizeof cf);
    conf_load(&cf, MQTT_CONF);
    char line[256], ca_src[256] = "";
    int bad = 0;
    line_count = 0;
    while (fgets(line, sizeof line, f)) {
        line_count++;
        char *l = line;
        l[strcspn(l, "\r\n")] = 0;
        while (isspace((unsigned char)*l)) l++;
        if (!*l || *l == '#') continue;
        char *eq = strchr(l, '=');
        if (!eq) { fprintf(stderr, "mqtt: line %d: no KEY=VALUE\n", line_count); bad = 1; continue; }
        *eq = 0;
        char *k = l, *v = eq + 1;
        for (char *e = eq - 1; e >= k && isspace((unsigned char)*e); e--) *e = 0;
        while (isspace((unsigned char)*v)) v++;
        size_t vn = strlen(v);
        while (vn && isspace((unsigned char)v[vn - 1])) v[--vn] = 0;
        if (vn >= 2 && (v[0] == '"' || v[0] == '\'') && v[vn - 1] == v[0]) { v[vn - 1] = 0; v++; }
        if (!strcmp(k, "CA_FILE")) {
            if (!*v || strchr(v, '/')) { fprintf(stderr, "mqtt: line %d: CA_FILE: a file name next to %s\n", line_count, path); bad = 1; continue; }
            const char *s = strrchr(path, '/');
            snprintf(ca_src, sizeof ca_src, "%.*s/%s", s ? (int)(s - path) : 1, s ? path : ".", v);
            continue;
        }
        if (set_one(&cf, k, v)) bad = 1;
    }
    fclose(f);
    if (ca_src[0]) {
        tls_obj_t o[8];
        int n = tls_file_objects(ca_src, o, 8), certs = 0;
        for (int i = 0; i < n; i++) { certs += !o[i].name[0] || strstr(o[i].name, "CERTIFICATE") != NULL; free(o[i].der); }
        if (certs <= 0) { fprintf(stderr, "mqtt: CA_FILE %s: no certificate in it\n", ca_src); bad = 1; }
    }
    if (bad) { toast_post("MQTT settings not imported: see dsomod mqtt import"); return -1; }
    if (ca_src[0]) {
        FILE *in = fopen(ca_src, "rb"), *out = fopen(MQTT_CA ".new", "wb");
        char b[4096];
        size_t n;
        int ok = in && out;
        while (ok && (n = fread(b, 1, sizeof b, in)) > 0) ok = fwrite(b, 1, n, out) == n;
        if (in) fclose(in);
        if (out && fclose(out)) ok = 0;
        if (!ok || rename(MQTT_CA ".new", MQTT_CA)) { unlink(MQTT_CA ".new"); fprintf(stderr, "mqtt: cannot copy %s\n", ca_src); return -1; }
        conf_set(&cf, "CA", MQTT_CA);
    }
    if (cfg_save(&cf)) { fprintf(stderr, "mqtt: cannot write %s\n", MQTT_CONF); return -1; }
    restart_client();
    toast_post("MQTT settings imported");
    printf("MQTT settings imported from %s\n", path);
    return 0;
}

/* one line for Utility > MQTT Info and the switch's toast */
static void info_line(char *o, size_t n)
{
    cfg_t c;
    conf_t cf;
    cfg_load(&c, &cf);
    conf_t st;
    memset(&st, 0, sizeof st);
    int have = conf_load(&st, MQTT_STATE) == 0;
    int pid = (int)conf_int(&st, "PID", 0);
    int alive = have && pid > 1 && kill(pid, 0) == 0;
    const char *s = conf_get(&st, "STATE", "");
    if (!feature_on("MQTT")) snprintf(o, n, "MQTT: the experimental feature MQTT is off");
    else if (!c.enabled) snprintf(o, n, "MQTT off");
    else if (!c.broker[0]) snprintf(o, n, "MQTT: no broker set (dsomod_mqtt.txt)");
    else if (!alive) snprintf(o, n, "MQTT on: waiting for the network");
    else if (!strcmp(s, "connected"))
        snprintf(o, n, "MQTT: %.30s, %ld sent", c.broker, conf_int(&st, "SENT", 0));
    else if (!strcmp(s, "connecting")) snprintf(o, n, "MQTT: connecting to %.36s", c.broker);
    else snprintf(o, n, "MQTT: %.52s", conf_get(&st, "ERROR", s));
}

int cmd_mqtt(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "run")) {
        if (!feature_on("MQTT")) { fprintf(stderr, "mqtt: the experimental feature MQTT is off (dsomod feature on MQTT)\n"); return 1; }
        return run();
    }
    if (!strcmp(c, "info")) {
        char l[96];
        info_line(l, sizeof l);
        puts(l);
        return 0;
    }
    if (!strcmp(c, "switch") && argc > 2 && (!strcmp(argv[2], "0") || !strcmp(argv[2], "1"))) {
        conf_t cf;
        memset(&cf, 0, sizeof cf);
        conf_load(&cf, MQTT_CONF);
        conf_set(&cf, "ENABLED", argv[2]);
        if (cfg_save(&cf)) { puts("MQTT: cannot write the settings"); return 1; }
        restart_client();
        char l[96];
        info_line(l, sizeof l);
        puts(l);
        return 0;
    }
    if (!strcmp(c, "set") && argc > 3) {
        conf_t cf;
        memset(&cf, 0, sizeof cf);
        conf_load(&cf, MQTT_CONF);
        if (set_one(&cf, argv[2], argv[3])) return 2;
        if (cfg_save(&cf)) { fprintf(stderr, "mqtt: cannot write %s\n", MQTT_CONF); return 1; }
        restart_client();
        return 0;
    }
    if (!strcmp(c, "import") && argc > 2) return import(argv[2]) ? 1 : 0;
    if (!strcmp(c, "status")) {
        char l[96];
        info_line(l, sizeof l);
        printf("%s\n\nstate (%s):\n", l, MQTT_STATE);
        FILE *f = fopen(MQTT_STATE, "r");
        char b[256];
        while (f && fgets(b, sizeof b, f)) printf("  %s", b);
        if (f) fclose(f); else puts("  (none: the client has not run since boot)");
        cfg_t cfg;
        conf_t cf;
        cfg_load(&cfg, &cf);
        printf("\nsettings (%s):\n", MQTT_CONF);
        for (int i = 0; i < NKEYS; i++) {
            const char *v = conf_get(&cf, KEYS[i].key, KEYS[i].def);
            if (!strcmp(KEYS[i].key, "PASS") && *v) v = "(set)";
            printf("  %-10s %-24s %s\n", KEYS[i].key, v, KEYS[i].what);
        }
        printf("topics under %s: status, meas, state%s\n", cfg.topic, cfg.commands ? ", cmd, cmd/result" : "");
        return 0;
    }
    fprintf(stderr, "dsomod mqtt run | info | status | switch 0|1 | set KEY VALUE | import FILE\n"
                    "(experimental feature MQTT; docs/MQTT.md)\n");
    return 2;
}
