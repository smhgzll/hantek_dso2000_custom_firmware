/* dsomod ntp: set the clock from an NTP server (SNTP, RFC 4330).
 *
 * The scope has no time zone file and no RTC: its clock holds local time as
 * if it were UTC (the date daemon sets it from a file's timestamp on the
 * stick, and FAT timestamps are local time). So the time from the server is
 * turned into local time with TIMEZONE, a POSIX TZ string such as
 * "CET-1CEST,M3.5.0,M10.5.0/3", or an offset such as "+03:00", and the clock
 * is set to that. Without TIMEZONE the clock is set to UTC.
 *
 * Settings, from /etc/dsomod/network.conf (written by dsomod-net import):
 *   NTP_SERVER  host name or address, optionally :PORT (default pool.ntp.org)
 *   TIMEZONE    as above (default UTC)
 * Host names are looked up with a small DNS query of our own to the servers
 * in /etc/resolv.conf: a static glibc cannot use the scope's NSS libraries.
 *
 * Checks on the answer: server mode, version 3 or 4, stratum 1-15, not
 * "unsynchronised", our random transmit time echoed as the origin time, a
 * non-zero transmit time, and a round trip under 2 s.
 *
 *   dsomod ntp [--set] [--server S] [--tz TZ] [--toast] [--quiet]
 * Exit: 0 ok, 1 usage or settings, 2 no answer / bad answer, 3 cannot set.
 * With --set, the result also goes to /tmp/dsomod-net/ntp (one line) and
 * /etc/last_date is touched, so the date daemon keeps the new time.
 */
#include "dsomod.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <utime.h>

#define NET_CONF     CONF_DIR "/network.conf"
#define NTP_STATUS   "/tmp/dsomod-net/ntp"
#define LAST_DATE    "/etc/last_date"
#define NTP_EPOCH    2208988800ULL          /* 1900-01-01 .. 1970-01-01 */
#define MAX_ADDR     4

static long long mono_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void rand_bytes(unsigned char *b, size_t n)
{
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    size_t got = 0;
    if (fd >= 0) { ssize_t r = read(fd, b, n); if (r > 0) got = (size_t)r; close(fd); }
    for (size_t i = got; i < n; i++) b[i] = (unsigned char)(mono_us() >> (i % 8));
}

/* one UDP request/answer; returns the answer length, or -1 */
static int udp_ask(uint32_t ip, int port, const void *q, size_t qn, void *a, size_t an,
                   int timeout_ms, long long *rtt_us)
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons(port) };
    sa.sin_addr.s_addr = ip;
    int n = -1;
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
        long long t0 = mono_us();
        if (send(fd, q, qn, 0) == (ssize_t)qn) {
            struct pollfd p = { .fd = fd, .events = POLLIN };
            while (poll(&p, 1, timeout_ms) > 0) {
                n = recv(fd, a, an, 0);
                if (n >= 0) break;
                if (errno != EINTR) break;
            }
        }
        if (rtt_us) *rtt_us = mono_us() - t0;
    }
    close(fd);
    return n;
}

/* ------------------------------------------------------------------ DNS */
static int nameservers(uint32_t *ns, int max)
{
    FILE *f = fopen("/etc/resolv.conf", "r");
    if (!f) f = fopen("/tmp/resolv.conf", "r");
    if (!f) return 0;
    char line[160]; int n = 0;
    while (n < max && fgets(line, sizeof line, f)) {
        char ip[64];
        struct in_addr a;
        if (sscanf(line, " nameserver %63s", ip) == 1 && inet_aton(ip, &a)) ns[n++] = a.s_addr;
    }
    fclose(f);
    return n;
}

/* skip a (possibly compressed) name; returns the offset after it, or -1 */
static int dns_skip_name(const unsigned char *m, int len, int o)
{
    while (o < len) {
        int l = m[o];
        if (l == 0) return o + 1;
        if ((l & 0xc0) == 0xc0) return o + 2 <= len ? o + 2 : -1;
        o += l + 1;
    }
    return -1;
}

/* A records of host; returns how many (0: none) */
static int dns_lookup(const char *host, uint32_t *out, int max, char *err, size_t errlen)
{
    uint32_t ns[3];
    int nns = nameservers(ns, 3);
    if (!nns) { snprintf(err, errlen, "no DNS server (no network address yet?)"); return 0; }
    unsigned char q[300], a[1500];
    size_t hl = strlen(host);
    if (hl == 0 || hl > 250) { snprintf(err, errlen, "bad host name"); return 0; }
    unsigned char id[2]; rand_bytes(id, 2);
    memset(q, 0, 12);
    q[0] = id[0]; q[1] = id[1]; q[2] = 0x01;           /* RD */
    q[5] = 1;                                           /* one question */
    size_t o = 12;
    const char *p = host;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t l = dot ? (size_t)(dot - p) : strlen(p);
        if (l == 0 || l > 63) { snprintf(err, errlen, "bad host name"); return 0; }
        q[o++] = (unsigned char)l; memcpy(q + o, p, l); o += l;
        p += l; if (*p == '.') p++;
    }
    q[o++] = 0;
    q[o++] = 0; q[o++] = 1;                             /* type A */
    q[o++] = 0; q[o++] = 1;                             /* class IN */
    snprintf(err, errlen, "no answer from the DNS server");
    for (int s = 0; s < nns; s++) {
        for (int tries = 0; tries < 2; tries++) {
            int n = udp_ask(ns[s], 53, q, o, a, sizeof a, 1500, NULL);
            if (n < 12 || a[0] != id[0] || a[1] != id[1] || !(a[2] & 0x80)) continue;
            int rcode = a[3] & 0x0f;
            if (rcode) { snprintf(err, errlen, rcode == 3 ? "host name not found" : "DNS error %d", rcode); return 0; }
            int qd = a[4] << 8 | a[5], an = a[6] << 8 | a[7], off = 12, cnt = 0;
            for (int i = 0; i < qd && off > 0; i++) { off = dns_skip_name(a, n, off); if (off > 0) off += 4; }
            for (int i = 0; i < an && off > 0 && off < n && cnt < max; i++) {
                off = dns_skip_name(a, n, off);
                if (off < 0 || off + 10 > n) break;
                int type = a[off] << 8 | a[off + 1], cls = a[off + 2] << 8 | a[off + 3];
                int rdl = a[off + 8] << 8 | a[off + 9];
                off += 10;
                if (off + rdl > n) break;
                if (type == 1 && cls == 1 && rdl == 4) memcpy(&out[cnt++], a + off, 4);
                off += rdl;
            }
            if (cnt) return cnt;
            snprintf(err, errlen, "the host name has no IPv4 address");
            return 0;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ SNTP */
typedef struct { long long utc_us; long long rtt_us; int stratum; } ntp_ans_t;

static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int sntp_ask(uint32_t ip, int port, ntp_ans_t *r, char *err, size_t errlen)
{
    unsigned char q[48] = { 0 }, a[128];
    q[0] = 0x23;                                        /* LI 0, version 4, client */
    rand_bytes(q + 40, 8);                              /* transmit time: a nonce */
    long long rtt;
    int n = udp_ask(ip, port, q, sizeof q, a, sizeof a, 2000, &rtt);
    if (n < 0) { snprintf(err, errlen, "no answer"); return -1; }
    if (n < 48) { snprintf(err, errlen, "short answer"); return -1; }
    int li = a[0] >> 6, vn = (a[0] >> 3) & 7, mode = a[0] & 7, stratum = a[1];
    if (mode != 4 || vn < 3 || vn > 4) { snprintf(err, errlen, "not an NTP server answer"); return -1; }
    if (stratum == 0) { snprintf(err, errlen, "server refused (kiss code %.4s)", (char *)a + 12); return -1; }
    if (stratum > 15 || li == 3) { snprintf(err, errlen, "server not synchronised"); return -1; }
    if (memcmp(a + 24, q + 40, 8)) { snprintf(err, errlen, "answer does not match the request"); return -1; }
    uint32_t sec = be32(a + 40), frac = be32(a + 44);
    if (!sec && !frac) { snprintf(err, errlen, "no time in the answer"); return -1; }
    if (rtt > 2000000) { snprintf(err, errlen, "answer too slow"); return -1; }
    /* era 0 ends in 2036: later times wrap, and are taken as era 1 */
    unsigned long long s = sec;
    if (s < NTP_EPOCH) s += 1ULL << 32;
    r->utc_us = (long long)(s - NTP_EPOCH) * 1000000 + (long long)(((unsigned long long)frac * 1000000) >> 32) + rtt / 2;
    if (r->utc_us < 1704067200LL * 1000000) { snprintf(err, errlen, "implausible time (before 2024)"); return -1; }
    r->rtt_us = rtt;
    r->stratum = stratum;
    return 0;
}

/* ------------------------------------------------------------------ time zone */
/* "+03:00", "-5", "+0530" -> POSIX "<+0300>-3:00"; anything else is taken as
 * a POSIX TZ string. Returns 0, or -1 for a string that is not usable. */
static int tz_posix(const char *in, char *out, size_t n)
{
    if (!in || !*in) { snprintf(out, n, "UTC0"); return 0; }
    if (strlen(in) > 60) return -1;
    for (const char *p = in; *p; p++) if (!isprint((unsigned char)*p) || *p == ' ') return -1;
    if (in[0] == ':') return -1;                        /* a zoneinfo file: there is none */
    if (strchr(in, '/') && !strchr(in, ',')) return -1; /* "Europe/Istanbul": the same */
    int h = 0, m = 0;
    char sign = in[0];
    if ((sign == '+' || sign == '-') && isdigit((unsigned char)in[1])) {
        const char *p = in + 1;
        if (sscanf(p, "%2d:%2d", &h, &m) == 2 || (strlen(p) == 4 && sscanf(p, "%2d%2d", &h, &m) == 2)
            || (sscanf(p, "%2d", &h) == 1 && strlen(p) <= 2)) {
            if (h > 14 || m > 59) return -1;
            /* POSIX counts the other way: UTC+3 is "<+0300>-3" */
            snprintf(out, n, "<%c%02d%02d>%c%d:%02d", sign, h, m, sign == '+' ? '-' : '+', h, m);
            return 0;
        }
        return -1;
    }
    if (!isalpha((unsigned char)in[0]) && in[0] != '<') return -1;
    snprintf(out, n, "%s", in);
    return 0;
}

static void fmt_time(time_t t, char *out, size_t n)
{
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(out, n, "%Y-%m-%d %H:%M:%S", &tm);
}

static void status_write(const char *line)
{
    mkdir("/tmp/dsomod-net", 0755);
    FILE *f = fopen(NTP_STATUS ".new", "w");
    if (!f) return;
    fprintf(f, "%s\n", line);
    fclose(f);
    rename(NTP_STATUS ".new", NTP_STATUS);
}

int cmd_ntp(int argc, char **argv)
{
    int set = 0, toast = 0, quiet = 0;
    const char *server = NULL, *tz = NULL;
    conf_t nc;
    memset(&nc, 0, sizeof nc);
    conf_load(&nc, NET_CONF);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--set")) set = 1;
        else if (!strcmp(argv[i], "--toast")) toast = 1;
        else if (!strcmp(argv[i], "--quiet")) quiet = 1;
        else if (!strcmp(argv[i], "--server") && i + 1 < argc) server = argv[++i];
        else if (!strcmp(argv[i], "--tz") && i + 1 < argc) tz = argv[++i];
        else {
            fprintf(stderr, "usage: dsomod ntp [--set] [--server HOST] [--tz TZ] [--toast] [--quiet]\n"
                            "  TZ: a POSIX TZ string (CET-1CEST,M3.5.0,M10.5.0/3) or an offset (+03:00)\n"
                            "  defaults: NTP_SERVER and TIMEZONE in " NET_CONF "\n");
            return 1;
        }
    }
    if (!server) server = conf_get(&nc, "NTP_SERVER", "");
    if (!*server) server = "pool.ntp.org";
    if (!tz) tz = conf_get(&nc, "TIMEZONE", "");

    char ptz[80], msg[200], err[96] = "", ts[32] = "", zone[16] = "";
    int rc = 0;
    if (tz_posix(tz, ptz, sizeof ptz)) {
        snprintf(msg, sizeof msg, "failed: TIMEZONE '%s' is not usable", tz);
        rc = 1;
        goto out;
    }

    char host[256];
    int port = 123;
    snprintf(host, sizeof host, "%s", server);
    char *colon = strchr(host, ':');
    if (colon) {
        port = atoi(colon + 1);
        *colon = 0;
        if (port < 1 || port > 65535) { snprintf(msg, sizeof msg, "failed: bad port in '%s'", server); rc = 1; goto out; }
    }
    uint32_t addr[MAX_ADDR];
    int na = 0;
    struct in_addr ia;
    if (inet_aton(host, &ia)) addr[na++] = ia.s_addr;
    else na = dns_lookup(host, addr, MAX_ADDR, err, sizeof err);
    if (!na) { snprintf(msg, sizeof msg, "failed: %s: %s", server, err); rc = 2; goto out; }

    ntp_ans_t r; int got = -1; char ipstr[20] = "";
    for (int i = 0; i < na && got; i++) {
        got = sntp_ask(addr[i], port, &r, err, sizeof err);
        inet_ntop(AF_INET, &addr[i], ipstr, sizeof ipstr);
    }
    if (got) { snprintf(msg, sizeof msg, "failed: %s (%s): %s", server, ipstr, err); rc = 2; goto out; }

    /* UTC -> local wall-clock time, kept in the clock as if it were UTC */
    setenv("TZ", ptz, 1);
    tzset();
    time_t utc = (time_t)(r.utc_us / 1000000);
    struct tm lt;
    localtime_r(&utc, &lt);
    long gmtoff = lt.tm_gmtoff;
    long long local_us = r.utc_us + (long long)gmtoff * 1000000;
    struct timeval now;
    gettimeofday(&now, NULL);
    long long off_us = local_us - ((long long)now.tv_sec * 1000000 + now.tv_usec);

    fmt_time((time_t)(local_us / 1000000), ts, sizeof ts);
    snprintf(zone, sizeof zone, "UTC%c%02ld:%02ld", gmtoff < 0 ? '-' : '+', labs(gmtoff) / 3600, labs(gmtoff) % 3600 / 60);
    if (set) {
        struct timeval tv = { .tv_sec = (time_t)(local_us / 1000000), .tv_usec = (suseconds_t)(local_us % 1000000) };
        if (settimeofday(&tv, NULL)) {
            snprintf(msg, sizeof msg, "failed: cannot set the clock (%s)", strerror(errno));
            rc = 3;
            goto out;
        }
        utime(LAST_DATE, NULL);
        snprintf(msg, sizeof msg, "ok %s %s, from %s, changed by %+.1f s", ts, zone, server, off_us / 1e6);
        klog("ntp: clock set to %s %s from %s (%s, stratum %d), changed by %+.1f s",
             ts, zone, server, ipstr, r.stratum, off_us / 1e6);
    } else {
        snprintf(msg, sizeof msg, "ok %s %s, from %s; the clock is off by %+.1f s", ts, zone, server, -off_us / 1e6);
    }
    if (!quiet)
        printf("server %s (%s), stratum %d, round trip %lld ms\n", server, ipstr, r.stratum, r.rtt_us / 1000);
out:
    if (!quiet || rc) printf("%s\n", msg);
    if (set) status_write(msg);
    if (toast) {
        char t[100];
        if (rc == 0) snprintf(t, sizeof t, "Time set: %.16s %s", ts, zone);
        else snprintf(t, sizeof t, "Time sync %.80s", msg);
        toast_post(t);
    }
    return rc;
}
