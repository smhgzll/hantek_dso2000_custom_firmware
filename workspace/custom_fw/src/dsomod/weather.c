/* weather.c - the weather for the screen savers (docs/SCREENSAVER.md, "The
 * weather"): from Open-Meteo.com, free for non-commercial use, no key and no
 * account (CC BY 4.0, named on the screen).
 *
 * Off as long as no city was chosen: then nothing is asked. What the service
 * gets is the city's place, rounded to a tenth of a degree (about 10 km), once
 * every half an hour while a screen saver shows it, and the scope's internet
 * address, as with every connection. The connection is TLS; the service's
 * certificate must come from Let's Encrypt (its two roots are in wx_ca.h). */
#include "saver.h"
#ifndef WX_TEST
#include "wx_ca.h"
#include <bearssl.h>
#endif
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>

#define WX_HOST   "api.open-meteo.com"
#define WX_GEO    "geocoding-api.open-meteo.com"
#ifndef WX_CONF
#define WX_CONF   CONF_DIR "/saver.conf"
#define WX_FILE   "/tmp/dsomod-weather.json"
#endif
#define WX_MAX    24000                    /* bytes of an answer */
#define WX_WAIT   12                       /* s: a connection, a read, a write */

wx_kind_t wx_kind(int c)
{
    static const struct { uint8_t a, b; wx_kind_t k; } T[] = {
        { 0, 0, { 0, 0, 0, 0, 0, "Clear" } }, { 1, 1, { 1, 0, 0, 0, 0, "Mostly clear" } }, { 2, 2, { 2, 0, 0, 0, 0, "Partly cloudy" } },
        { 3, 3, { 3, 0, 0, 0, 0, "Overcast" } }, { 45, 48, { 3, 0, 0, 2, 0, "Fog" } }, { 51, 57, { 3, 1, 0, 0, 0, "Drizzle" } },
        { 61, 61, { 3, 1, 0, 0, 0, "Light rain" } }, { 63, 63, { 3, 2, 0, 0, 0, "Rain" } }, { 65, 65, { 3, 3, 0, 0, 0, "Heavy rain" } },
        { 66, 67, { 3, 2, 0, 0, 0, "Freezing rain" } }, { 71, 71, { 3, 0, 1, 0, 0, "Light snow" } }, { 73, 73, { 3, 0, 2, 0, 0, "Snow" } },
        { 75, 75, { 3, 0, 3, 0, 0, "Heavy snow" } }, { 77, 77, { 3, 0, 1, 0, 0, "Snow grains" } }, { 80, 81, { 3, 2, 0, 0, 0, "Rain showers" } },
        { 82, 82, { 3, 3, 0, 0, 0, "Heavy showers" } }, { 85, 86, { 3, 0, 2, 0, 0, "Snow showers" } }, { 95, 95, { 3, 2, 0, 0, 1, "Thunderstorm" } },
        { 96, 99, { 3, 3, 0, 0, 1, "Thunder, hail" } },
    };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) if (c >= T[i].a && c <= T[i].b) return T[i].k;
    return (wx_kind_t){ 2, 0, 0, 0, 0, "" };
}

/* ================================================================= JSON
 * Only as much as these answers need: a key is looked for inside one object. */
static const char *skip(const char *p)      /* over a value; NULL: broken */
{
    int depth = 0;
    for (;; p++) {
        if (!*p) return NULL;
        if (*p == '"') {
            for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
            if (!*p) return NULL;
            if (!depth) return p + 1;
        } else if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') { if (--depth <= 0) return depth < 0 ? p : p + 1; }
        else if (*p == ',' && !depth) return p;
    }
}

/* the value of a key of the object that starts at o ('{'); NULL: none */
static const char *member(const char *o, const char *key)
{
    size_t n = strlen(key);
    if (!o || *o != '{') return NULL;
    const char *p = o + 1;
    while (p) {
        while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r' || *p == '\t') p++;
        if (*p != '"') return NULL;
        const char *k = p + 1;
        if (!(p = skip(p))) return NULL;
        int hit = (size_t)(p - 1 - k) == n && !strncmp(k, key, n);
        while (*p == ' ' || *p == ':') p++;
        if (hit) return p;
        p = skip(p);
    }
    return NULL;
}
static const char *item(const char *a, int i)       /* of the array that starts at a */
{
    if (!a || *a != '[') return NULL;
    const char *p = a + 1;
    for (;; i--) {
        while (*p == ' ' || *p == ',') p++;
        if (*p == ']' || !*p) return NULL;
        if (!i) return p;
        if (!(p = skip(p))) return NULL;
    }
}
static int number10(const char *p, int *v)          /* times ten, rounded; 0: it is one */
{
    int neg = 0, n = 0, any = 0;
    if (!p) return -1;
    if (*p == '-') { neg = 1; p++; }
    for (; isdigit((unsigned char)*p) && n < 10000000; p++, any = 1) n = n * 10 + *p - '0';
    if (!any) return -1;
    n *= 10;
    if (*p == '.' && isdigit((unsigned char)p[1])) { n += p[1] - '0'; if (isdigit((unsigned char)p[2]) && p[2] >= '5') n++; }
    *v = neg ? -n : n;
    return 0;
}
static int whole(const char *p, int *v)
{
    int t;
    if (number10(p, &t)) return -1;
    *v = (t + (t >= 0 ? 5 : -5)) / 10;
    return 0;
}
static int minutes(const char *p)                   /* "2026-12-24T08:04" */
{
    int h, m;
    if (!p || *p != '"' || sscanf(p + 1, "%*4d-%*2d-%*2dT%2d:%2d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) return -1;
    return h * 60 + m;
}
static int weekday(const char *p)
{
    int y, m, d;
    static const int T[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (!p || *p != '"' || sscanf(p + 1, "%4d-%2d-%2d", &y, &m, &d) != 3 || y < 1970 || m < 1 || m > 12 || d < 1 || d > 31) return -1;
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + T[m - 1] + d) % 7;
}
/* a string without its quotes, for a line of text: \u.... as UTF-8, no control characters */
static void words(const char *p, char *b, size_t n)
{
    size_t k = 0;
    b[0] = 0;
    if (!p || *p != '"') return;
    for (p++; *p && *p != '"' && k + 4 < n; p++) {
        unsigned c = (unsigned char)*p;
        if (c == '\\') {
            c = (unsigned char)*++p;
            if (!c) break;
            if (c == 'u') {
                char h[5] = "";
                unsigned v = 0;
                for (int i = 0; i < 4; i++) { if (!isxdigit((unsigned char)p[1 + i])) { v = '?'; break; } h[i] = p[1 + i]; }
                if (v != '?') { v = (unsigned)strtoul(h, NULL, 16); p += 4; }
                if (v < 32 || (v >= 0xd800 && v < 0xe000)) v = '?';
                if (v < 0x80) b[k++] = (char)v;
                else if (v < 0x800) { b[k++] = (char)(0xc0 | v >> 6); b[k++] = (char)(0x80 | (v & 63)); }
                else { b[k++] = (char)(0xe0 | v >> 12); b[k++] = (char)(0x80 | (v >> 6 & 63)); b[k++] = (char)(0x80 | (v & 63)); }
                continue;
            }
            if (c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f') c = ' ';
        }
        if (c >= 32 && c != 127) b[k++] = (char)c;
    }
    b[k] = 0;
}

int wx_parse(const char *j, weather_t *w)
{
    weather_t t;
    memset(&t, 0, sizeof t);
    snprintf(t.city, sizeof t.city, "%s", w->city);
    t.at = w->at;
    t.rise = t.set = -1;
    while (*j && *j != '{') j++;
    const char *c = member(j, "current"), *d = member(j, "daily");
    if (!c || number10(member(c, "temperature_2m"), &t.temp) || whole(member(c, "weather_code"), &t.code)) return -1;
    if (number10(member(c, "apparent_temperature"), &t.feels)) t.feels = t.temp;
    if (whole(member(c, "relative_humidity_2m"), &t.hum)) t.hum = 0;
    if (whole(member(c, "wind_speed_10m"), &t.wind)) t.wind = 0;
    if (abs(t.temp) > 1000 || t.hum < 0 || t.hum > 100 || t.wind < 0 || t.wind > 999 || t.code < 0 || t.code > 99) return -1;
    if (d) {
        t.rise = minutes(item(member(d, "sunrise"), 0));
        t.set = minutes(item(member(d, "sunset"), 0));
        for (int i = 0; i < WX_DAYS; i++) {
            int wd = weekday(item(member(d, "time"), i)), code, hi, lo;
            if (wd < 0 || whole(item(member(d, "weather_code"), i), &code) || number10(item(member(d, "temperature_2m_max"), i), &hi) ||
                number10(item(member(d, "temperature_2m_min"), i), &lo) || abs(hi) > 1000 || abs(lo) > 1000 || code < 0 || code > 99) break;
            t.day[i].wd = wd; t.day[i].code = code; t.day[i].hi = hi; t.day[i].lo = lo;
            t.n = i + 1;
        }
    }
    *w = t;
    return 0;
}

/* ================================================================ HTTPS */
#ifdef WX_TEST
char *https_get(const char *host, const char *path, char *err, size_t en);     /* tests/saver/weather_test.c */
#else
typedef struct {
    int fd;
    br_ssl_client_context sc;
    br_x509_minimal_context xc;
    br_sslio_context io;
    unsigned char buf[BR_SSL_BUFSIZE_MONO];
} link_t;

static int s_read(void *x, unsigned char *b, size_t n)
{
    for (;;) { ssize_t r = read(*(int *)x, b, n); if (r > 0) return (int)r; if (r == 0 || errno != EINTR) return -1; }
}
static int s_write(void *x, const unsigned char *b, size_t n)
{
    for (;;) { ssize_t r = send(*(int *)x, b, n, MSG_NOSIGNAL); if (r > 0) return (int)r; if (r == 0 || errno != EINTR) return -1; }
}

static int dial(uint32_t ip)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0), so = 0;
    if (fd < 0) return -1;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(443) };
    a.sin_addr.s_addr = ip;
    struct pollfd p = { fd, POLLOUT, 0 };
    socklen_t l = sizeof so;
    if ((connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) || poll(&p, 1, WX_WAIT * 1000) != 1 ||
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &so, &l) || so) { close(fd); return -1; }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    struct timeval tv = { WX_WAIT, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

/* the body of https://host/path; malloc'd, NULL: why not in err */
static char *https_get(const char *host, const char *path, char *err, size_t en)
{
    uint32_t ip[4];
    char e[120] = "", q[600];
    int n = dns_lookup(host, ip, 4, e, sizeof e), fd = -1;
    if (n <= 0) { snprintf(err, en, "no internet connection (%.60s)", e); return NULL; }
    for (int i = 0; i < n && fd < 0; i++) fd = dial(ip[i]);
    if (fd < 0) { snprintf(err, en, "the weather service does not answer"); return NULL; }
    link_t *k = calloc(1, sizeof *k);
    char *b = malloc(WX_MAX + 1);
    size_t got = 0;
    int r = -1;
    if (k && b) {
        k->fd = fd;
        br_ssl_client_init_full(&k->sc, &k->xc, WX_TA, WX_TA_N);
        br_ssl_engine_set_buffer(&k->sc.eng, k->buf, sizeof k->buf, 0);
        br_ssl_client_reset(&k->sc, host, 0);
        br_sslio_init(&k->io, &k->sc.eng, s_read, &k->fd, s_write, &k->fd);
        int qn = snprintf(q, sizeof q, "GET %s HTTP/1.0\r\nHost: %s\r\nAccept: application/json\r\nConnection: close\r\n\r\n", path, host);
        if (qn < (int)sizeof q && !br_sslio_write_all(&k->io, q, (size_t)qn) && !br_sslio_flush(&k->io))
            while (got < WX_MAX && (r = br_sslio_read(&k->io, b + got, WX_MAX - got)) > 0) got += (size_t)r;
        int te = br_ssl_engine_last_error(&k->sc.eng);
        if (!got) {
            if (te == BR_ERR_X509_NOT_TRUSTED) snprintf(err, en, "the weather service's certificate is not known");
            else if (te == BR_ERR_X509_EXPIRED) snprintf(err, en, "set the clock first (Utility, System, Time Sync)");
            else snprintf(err, en, "the weather service does not answer (TLS %d)", te);
        }
    } else snprintf(err, en, "not enough memory");
    close(fd);
    free(k);
    if (!got) { free(b); return NULL; }
    b[got] = 0;
    int code = 0;
    char *body = strstr(b, "\r\n\r\n");
    if (sscanf(b, "HTTP/%*s %d", &code) != 1 || !body || (code != 200 && code != 400)) {
        snprintf(err, en, "the weather service says %d", code);
        free(b);
        return NULL;
    }
    memmove(b, body + 4, strlen(body + 4) + 1);
    return b;
}

#endif

/* ============================================================== the city */
int wx_city(char *name, size_t n, int *lat, int *lon)
{
    conf_t c = { 0 };
    conf_load(&c, WX_CONF);
    const char *s = conf_get(&c, "CITY", "");
    long a = conf_int(&c, "LAT10", 9999), o = conf_int(&c, "LON10", 9999);
    if (!s[0] || a < -900 || a > 900 || o < -1800 || o > 1800) return 0;
    if (name) snprintf(name, n, "%s", s);
    if (lat) *lat = (int)a;
    if (lon) *lon = (int)o;
    return 1;
}

static int city_save(const char *name, int lat, int lon)
{
    conf_t c = { 0 };
    conf_load(&c, WX_CONF);
    conf_set(&c, "CITY", name);
    conf_set_int(&c, "LAT10", lat);
    conf_set_int(&c, "LON10", lon);
    unlink(WX_FILE);
    return conf_save(&c, WX_CONF, SAVER_CONF_HEAD);
}

int wx_city_set(const char *name, char *msg, size_t n)
{
    char path[400] = "/v1/search?count=1&language=en&format=json&name=", err[120], city[48];
    size_t k = strlen(path), l = strlen(name);
    while (l && name[l - 1] == ' ') l--;
    while (l && *name == ' ') { name++; l--; }
    if (!l) { city_save("", 9999, 9999); snprintf(msg, n, "Weather: no city any more, nothing is asked"); return 0; }
    if (l < 2 || l > 60) { snprintf(msg, n, "Weather: a city's name, please"); return 1; }
    for (size_t i = 0; i < l; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32) { snprintf(msg, n, "Weather: a city's name, please"); return 1; }
        k += (size_t)snprintf(path + k, sizeof path - k, isalnum(c) ? "%c" : "%%%02X", c);
    }
    char *b = https_get(WX_GEO, path, err, sizeof err);
    if (!b) { snprintf(msg, n, "Weather: %s", err); return 1; }
    const char *o = strchr(b, '{'), *r = item(member(o, "results"), 0);
    int lat, lon;
    char land[48];
    words(member(r, "name"), city, sizeof city);
    words(member(r, "country"), land, sizeof land);
    if (!r || !city[0] || number10(member(r, "latitude"), &lat) || number10(member(r, "longitude"), &lon) || abs(lat) > 900 || abs(lon) > 1800) {
        free(b);
        snprintf(msg, n, "Weather: no city with the name %.40s was found", name);
        return 1;
    }
    free(b);
    if (city_save(city, lat, lon)) { snprintf(msg, n, "Weather: cannot store the city"); return 1; }
    snprintf(msg, n, "Weather: %s%s%s", city, land[0] ? ", " : "", land);
    return 0;
}

int wx_fetch(char *msg, size_t n)
{
    char path[400], err[120], city[48];
    int lat, lon;
    if (!wx_city(city, sizeof city, &lat, &lon)) { snprintf(msg, n, "Weather: no city is set"); return 1; }
    snprintf(path, sizeof path, "/v1/forecast?latitude=%s%d.%d&longitude=%s%d.%d"
             "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset&timezone=auto&forecast_days=%d",
             lat < 0 ? "-" : "", abs(lat) / 10, abs(lat) % 10, lon < 0 ? "-" : "", abs(lon) / 10, abs(lon) % 10, WX_DAYS);
    char *b = https_get(WX_HOST, path, err, sizeof err);
    if (!b) { snprintf(msg, n, "Weather: %s", err); return 1; }
    weather_t w = { .at = time(NULL) };
    snprintf(w.city, sizeof w.city, "%s", city);
    if (wx_parse(b, &w)) { free(b); snprintf(msg, n, "Weather: the answer cannot be read"); return 1; }
    FILE *f = fopen(WX_FILE ".new", "w");
    int bad = !f || fprintf(f, "%lld\n%s\n%s\n", (long long)w.at, w.city, b) < 0;
    if (f) bad |= fclose(f);
    free(b);
    if (bad || rename(WX_FILE ".new", WX_FILE)) { unlink(WX_FILE ".new"); snprintf(msg, n, "Weather: no room in /tmp"); return 1; }
    snprintf(msg, n, "Weather: %s, %s%d.%d C, %s", w.city, w.temp < 0 ? "-" : "", abs(w.temp) / 10, abs(w.temp) % 10, wx_kind(w.code).text);
    return 0;
}

int wx_load(weather_t *w)
{
    memset(w, 0, sizeof *w);
    FILE *f = fopen(WX_FILE, "r");
    if (!f) return -1;
    char *b = malloc(WX_MAX + 200);
    size_t n = b ? fread(b, 1, WX_MAX + 199, f) : 0;
    fclose(f);
    int rc = -1;
    if (n) {
        b[n] = 0;
        char *l1 = strchr(b, '\n'), *l2 = l1 ? strchr(l1 + 1, '\n') : NULL;
        if (l2) {
            *l2 = 0;
            w->at = (time_t)atoll(b);
            snprintf(w->city, sizeof w->city, "%s", l1 + 1);
            rc = wx_parse(l2 + 1, w);
        }
    }
    free(b);
    return rc;
}
