/* dsomod clock: the scope's clock, its time zone and an RTC module.
 *
 * The scope's clock holds local time as if it were UTC: there is no zone file,
 * and phoenix and the files on the stick use the clock as it is. So whatever
 * sets it goes through clock_put(), which takes UTC, adds the time zone, and
 * also writes an RTC module (rtc.c) when one answers.
 *
 * Where the time comes from:
 *   at start   the RTC module, if there is one with a good time ("boot", from
 *              S97dsomod.sh); else the date daemon's last known time
 *   network    dsomod ntp, soon after a connection and then every 6 hours
 *   by hand    the web page (this computer's time), a "date" file on the stick
 *
 * /etc/dsomod/clock.conf:
 *   TIMEZONE   "+03:00" or a POSIX TZ string; unset: network.conf's, else UTC
 *   ZONE_MENU  the same for Utility > Zone East and Zone West: an offset, or "rule"
 *   RTC        auto (default) or 0: no module is looked for
 *   HINTED     1: the message about the missing time zone was shown once
 * /tmp/dsomod-clock: SOURCE (ntp, rtc, browser, file; none yet: no key), RTC,
 *   RTC_STATE, for the status and the web page; ZONE_FREE (clock_tz_set).
 *
 *   dsomod clock                 time, zone, source and module
 *   dsomod clock tz [ZONE]       show or set the time zone
 *   dsomod clock boot            set the clock from the module (at start)
 *   dsomod clock save [file]     write the clock to the module
 *   dsomod clock set MS [ZONE]   UTC in ms since 1970, and the zone
 */
#include "clock.h"
#include "dsomod.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/time.h>

#define NET_CONF   CONF_DIR "/network.conf"
#define LAST_DATE  "/etc/last_date"
#define HEADER     "# the scope's clock (dsomod clock): TIMEZONE=+03:00 or a POSIX TZ string, RTC=auto|0\n"

/* ------------------------------------------------------------------ zone */
/* "+03:00", "-5", "+0530" -> POSIX "<+0300>-3:00"; anything else is taken as
 * a POSIX TZ string. Returns 0, or -1 for a string that is not usable. */
int clock_tz_posix(const char *in, char *out, size_t n)
{
    if (!in || !*in) { snprintf(out, n, "UTC0"); return 0; }
    if (strlen(in) > 60) return -1;
    for (const char *p = in; *p; p++) if (!isprint((unsigned char)*p) || *p == ' ' || *p == '#') return -1;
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
    /* letters alone ("CET", "Turkey") would silently be UTC in the C library */
    size_t k = strcspn(in, "0123456789");
    if (in[0] != '<' && !in[k]) return -1;
    snprintf(out, n, "%s", in);
    return 0;
}

int clock_tz_get(char *out, size_t n)
{
    static const char *const files[] = { CLOCK_CONF, NET_CONF };
    for (int i = 0; i < 2; i++) {
        conf_t c;
        memset(&c, 0, sizeof c);
        conf_load(&c, files[i]);
        const char *v = conf_get(&c, "TIMEZONE", "");
        if (*v) { snprintf(out, n, "%s", v); return 1; }
    }
    out[0] = 0;
    return 0;
}

static void zone_use(const char *posix)
{
    setenv("TZ", posix, 1);
    tzset();
}

long clock_gmtoff(const char *posix, time_t utc)
{
    struct tm lt;
    zone_use(posix);
    localtime_r(&utc, &lt);
    return lt.tm_gmtoff;
}

void clock_zone_text(long off, char *out, size_t n)
{
    int m = (int)(labs(off) / 60 % 6000);
    snprintf(out, n, "UTC%c%02d:%02d", off < 0 ? '-' : '+', m / 60, m % 60);
}

/* the clock's local time -> UTC */
time_t clock_utc(const char *posix, time_t local)
{
    return local - clock_gmtoff(posix, local - clock_gmtoff(posix, local));
}

/* ------------------------------------------------------------------ state */
static void state_set(const char *k, const char *v)
{
    conf_t c;
    memset(&c, 0, sizeof c);
    conf_load(&c, CLOCK_STATE);
    conf_set(&c, k, v);
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", CLOCK_STATE, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < c.n; i++) fprintf(f, "%s=%s\n", c.kv[i].key, c.kv[i].val);
    if (fclose(f) || rename(tmp, CLOCK_STATE)) unlink(tmp);
}

static int rtc_wanted(void)
{
    conf_t c;
    memset(&c, 0, sizeof c);
    conf_load(&c, CLOCK_CONF);
    const char *v = conf_get(&c, "RTC", "auto");
    return strcmp(v, "0") && strcmp(v, "off");
}

/* the clock's time -> the module, at the start of a second. 1 written,
 * 0 no module, -1 failed */
static int rtc_put(const char *posix)
{
    if (!rtc_wanted()) return 0;
    rtc_t r;
    if (rtc_read(&r) != 1) return 0;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    usleep((useconds_t)(1000000 - tv.tv_usec));
    gettimeofday(&tv, NULL);
    int chip, e = rtc_write(clock_utc(posix, tv.tv_sec), &chip);
    state_set("RTC", rtc_name(chip ? chip : r.chip));
    state_set("RTC_STATE", e ? "could not be set" : "set");
    klog("clock: RTC module %s %s", rtc_name(r.chip), e ? "could not be set" : "set");
    return e ? -1 : 1;
}

int clock_put(long long utc_us, const char *posix, const char *src)
{
    long long us = utc_us + (long long)clock_gmtoff(posix, (time_t)(utc_us / 1000000)) * 1000000;
    struct timeval tv = { .tv_sec = (time_t)(us / 1000000), .tv_usec = (suseconds_t)(us % 1000000) };
    if (settimeofday(&tv, NULL)) return -1;
    utime(LAST_DATE, NULL);                  /* the date daemon goes on from here */
    state_set("SOURCE", src);
    if (strcmp(src, "rtc")) rtc_put(posix);
    return 0;
}

int clock_zone_hint(void)
{
    conf_t c;
    memset(&c, 0, sizeof c);
    conf_load(&c, CLOCK_CONF);
    if (conf_int(&c, "HINTED", 0)) return 0;
    conf_set(&c, "HINTED", "1");
    mkdir(CONF_DIR, 0755);
    conf_save(&c, CLOCK_CONF, HEADER);
    return 1;
}

/* ------------------------------------------------------------------ commands */
static void fmt_time(time_t t, char *out, size_t n)
{
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(out, n, "%Y-%m-%d %H:%M:%S", &tm);
}

static int tz_save(const char *zone, const char *posix)
{
    conf_t c;
    char m[16], z[16];
    memset(&c, 0, sizeof c);
    conf_load(&c, CLOCK_CONF);
    zone_use(posix);
    if (daylight) snprintf(m, sizeof m, "rule");
    else { clock_zone_text(-timezone, z, sizeof z); snprintf(m, sizeof m, "%s", z + 3); }
    conf_set(&c, "TIMEZONE", zone);
    conf_set(&c, "ZONE_MENU", m);
    mkdir(CONF_DIR, 0755);
    return conf_save(&c, CLOCK_CONF, HEADER);
}

/* A new zone moves the clock by the difference, so that the moment it shows
 * stays the same. Only a time that never had a zone (the stick's date file, or
 * what the date daemon kept) is taken for local time already and stays, also
 * while the menu steps through several zones (ZONE_FREE, until a restart or
 * until the clock is set). */
int clock_tz_set(const char *zone, char *msg, size_t len)
{
    char old[80], op[80], np[80], t[32], z[16];
    conf_t st;
    int had = clock_tz_get(old, sizeof old);
    if (clock_tz_posix(old, op, sizeof op)) { had = 0; snprintf(op, sizeof op, "UTC0"); }
    if (!strcmp(zone, "-")) {                            /* the menu's "in the other list" */
        clock_zone_text(clock_gmtoff(op, clock_utc(op, time(NULL))), z, sizeof z);
        snprintf(msg, len, had ? "Time zone %s (other ones: web page, Info)" : "No time zone is set (%s)", z);
        return 0;
    }
    if (!*zone || clock_tz_posix(zone, np, sizeof np)) {
        snprintf(msg, len, "%.40s: not a time zone (+03:00, or CET-1CEST,M3.5.0,M10.5.0/3)", zone);
        return 1;
    }
    memset(&st, 0, sizeof st);
    conf_load(&st, CLOCK_STATE);
    const char *src = conf_get(&st, "SOURCE", "");
    if (tz_save(zone, np)) { snprintf(msg, len, "cannot write " CLOCK_CONF); return 3; }
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int known = !strcmp(src, "ntp") || !strcmp(src, "rtc") || !strcmp(src, "browser") || (had && !conf_int(&st, "ZONE_FREE", 0));
    if (tv.tv_sec >= CLOCK_MIN && known) {
        time_t utc = clock_utc(op, tv.tv_sec);
        long d = clock_gmtoff(np, utc) - (long)(tv.tv_sec - utc);
        gettimeofday(&tv, NULL);
        tv.tv_sec += d;
        if (d && settimeofday(&tv, NULL)) { snprintf(msg, len, "cannot set the clock (%s)", strerror(errno)); return 3; }
        utime(LAST_DATE, NULL);
    } else if (tv.tv_sec >= CLOCK_MIN) {
        state_set("ZONE_FREE", "1");
        rtc_put(np);                                     /* the module holds UTC */
    }
    gettimeofday(&tv, NULL);
    fmt_time(tv.tv_sec, t, sizeof t);
    clock_zone_text(clock_gmtoff(np, clock_utc(np, tv.tv_sec)), z, sizeof z);
    if (tv.tv_sec >= CLOCK_MIN) snprintf(msg, len, "Time zone %s, the clock shows %.5s", z, t + 11);
    else snprintf(msg, len, "Time zone %s", z);
    klog("clock: time zone %s (%s)", zone, z);
    return 0;
}

/* by hand: UTC in ms since 1970, and the zone if there is one */
int clock_hand(long long ms, const char *given, char *msg, size_t len)
{
    char zone[80], posix[80], t[32];
    if (ms / 1000 < CLOCK_MIN || ms / 1000 > 4102444800LL) { snprintf(msg, len, "the time is not plausible"); return 1; }
    if (given && *given) snprintf(zone, sizeof zone, "%s", given);
    else { given = NULL; clock_tz_get(zone, sizeof zone); }
    if (clock_tz_posix(zone, posix, sizeof posix)) { snprintf(msg, len, "not a time zone"); return 1; }
    if (given && tz_save(zone, posix)) { snprintf(msg, len, "cannot write " CLOCK_CONF); return 3; }
    if (clock_put(ms * 1000, posix, "browser")) { snprintf(msg, len, "cannot set the clock (%s)", strerror(errno)); return 3; }
    fmt_time(time(NULL), t, sizeof t);
    snprintf(msg, len, "The clock is set: %s", t);
    klog("clock: set to %s by hand", t);
    return 0;
}

static int boot(void)
{
    char zone[80], posix[80], t[32];
    /* a zone from dsomod_wifi.txt of before clock.conf: the menu shows it too */
    conf_t c;
    memset(&c, 0, sizeof c);
    conf_load(&c, CLOCK_CONF);
    int set = clock_tz_get(zone, sizeof zone);
    if (clock_tz_posix(zone, posix, sizeof posix)) { set = 0; snprintf(posix, sizeof posix, "UTC0"); }
    if (set && !*conf_get(&c, "TIMEZONE", "")) tz_save(zone, posix);
    if (!rtc_wanted()) { state_set("RTC", "off"); return 0; }
    rtc_t r;
    int f = rtc_read(&r);
    if (f != 1) { state_set("RTC", "none"); return 0; }
    state_set("RTC", rtc_name(r.chip));
    if (r.stopped || r.utc < CLOCK_MIN) {
        state_set("RTC_STATE", r.stopped ? "stopped, not set yet" : "not set yet");
        klog("clock: RTC module %s found, its time is not set", rtc_name(r.chip));
        return 0;
    }
    /* the module counts whole seconds: on average half of one has passed */
    if (clock_put((long long)r.utc * 1000000 + 500000, posix, "rtc")) return 3;
    state_set("RTC_STATE", "good");
    fmt_time(time(NULL), t, sizeof t);
    klog("clock: %s from the RTC module (%s)", t, rtc_name(r.chip));
    printf("%s from the RTC module (%s)\n", t, rtc_name(r.chip));
    return 0;
}

static void show(void)
{
    char zone[80], posix[80], t[32], z[16];
    conf_t st;
    memset(&st, 0, sizeof st);
    conf_load(&st, CLOCK_STATE);
    int set = clock_tz_get(zone, sizeof zone), bad = clock_tz_posix(zone, posix, sizeof posix);
    if (bad) snprintf(posix, sizeof posix, "UTC0");
    time_t now = time(NULL);
    fmt_time(now, t, sizeof t);
    clock_zone_text(clock_gmtoff(posix, clock_utc(posix, now)), z, sizeof z);
    const char *src = conf_get(&st, "SOURCE", "");
    printf("time    %s%s\n", t, now < CLOCK_MIN ? " (not set)" : "");
    printf("zone    %s%s%s\n", z, set && !bad ? ", " : "", bad ? " (TIMEZONE is not usable)" : set ? zone : " (not set)");
    printf("source  %s\n", *src ? src : now < CLOCK_MIN ? "none" : "kept from the last run");
    rtc_t r;
    int f = rtc_wanted() ? rtc_read(&r) : -2;
    if (f == 1) {
        fmt_time(r.utc, t, sizeof t);
        printf("module  %s, %s UTC%s\n", rtc_name(r.chip), t, r.stopped ? ", it stood still: not used" : "");
    } else printf("module  %s\n", f == -2 ? "off (RTC=0)" : f ? "no I2C bus" : "none");
}

int cmd_clock(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "", *a = argc > 2 ? argv[2] : "";
    char zone[80], posix[80], msg[120];
    int rc;
    if (!*c) { show(); return 0; }
    if (!strcmp(c, "boot")) return boot();
    if (!strcmp(c, "tz")) {
        if (argc > 2) {
            rc = clock_tz_set(a, msg, sizeof msg);
            puts(msg);
            if (rc || !strcmp(a, "-")) menu_sync();      /* the menu shows the zone that counts again */
            return rc;
        }
        puts(clock_tz_get(zone, sizeof zone) ? zone : "not set (UTC)");
        return 0;
    }
    if (!strcmp(c, "save")) {
        clock_tz_get(zone, sizeof zone);
        if (clock_tz_posix(zone, posix, sizeof posix)) snprintf(posix, sizeof posix, "UTC0");
        if (!strcmp(a, "file")) state_set("SOURCE", "file");
        if (time(NULL) < CLOCK_MIN) { puts("the clock is not set"); return 2; }
        int r = rtc_put(posix);
        puts(r > 0 ? "the RTC module is set" : r ? "the RTC module could not be set" : "no RTC module");
        return r > 0 ? 0 : 2;
    }
    if (!strcmp(c, "set") && *a) {
        char *e;
        long long ms = strtoll(a, &e, 10);
        if (*e) { puts("the time is not a number of ms"); return 1; }
        rc = clock_hand(ms, argc > 3 ? argv[3] : NULL, msg, sizeof msg);
        puts(msg);
        return rc;
    }
    fprintf(stderr, "usage: dsomod clock [tz [ZONE] | boot | save | set MS [ZONE]]\n"
                    "  ZONE: an offset (+03:00) or a POSIX TZ string (CET-1CEST,M3.5.0,M10.5.0/3)\n");
    return 1;
}
