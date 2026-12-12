/* make test-clock: rtc.c against made-up DS3231 and DS1307 register files
 * behind a fake I2C_RDWR, and clock.c's time zones. Host only: the fake chips
 * do what the data sheets say about the registers used, nothing else. */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>

static int fake_ioctl(int fd, unsigned long req, void *arg);
static int fake_open(const char *path, int flags) { (void)path; (void)flags; return dup(0); }
#define ioctl fake_ioctl
#define open  fake_open
#include "../../src/dsomod/rtc.c"
#undef ioctl
#undef open
#include "../../src/dsomod/conf.c"

/* clock.c with a clock and files of its own */
#include "../../src/dsomod/clock.h"
#include <sys/stat.h>
#include <sys/time.h>
#include <utime.h>
#undef CONF_DIR
#undef CLOCK_CONF
#undef CLOCK_STATE
#define CONF_DIR    "build/clocktest"
#define CLOCK_CONF  CONF_DIR "/clock.conf"
#define CLOCK_STATE CONF_DIR "/state"
static struct timeval the_time;
static int fake_get(struct timeval *tv, void *z) { (void)z; *tv = the_time; return 0; }
static int fake_set(const struct timeval *tv, void *z) { (void)z; the_time = *tv; return 0; }
static time_t fake_time(time_t *t) { (void)t; return the_time.tv_sec; }
static int fake_usleep(useconds_t us)
{
    the_time.tv_usec += (suseconds_t)us;
    the_time.tv_sec += the_time.tv_usec / 1000000;
    the_time.tv_usec %= 1000000;
    return 0;
}
#define gettimeofday fake_get
#define settimeofday fake_set
#define time         fake_time
#define usleep       fake_usleep
#define utime(p, t)  ((void)0)
#include "../../src/dsomod/clock.c"
#undef time

void klog(const char *f, ...) { (void)f; }
int menu_sync(void) { return 0; }

static struct { int present, size; uint8_t r[256]; int ptr, writes, other, fail_after; } chip;

static int fake_ioctl(int fd, unsigned long req, void *arg)
{
    struct i2c_rdwr_ioctl_data *d = arg;
    (void)fd;
    if (req != I2C_RDWR) { chip.other++; return -1; }
    for (unsigned i = 0; i < d->nmsgs; i++) {
        struct i2c_msg *m = &d->msgs[i];
        if (m->addr != 0x68) { chip.other++; return -1; }
        if (!chip.present) return -1;
        if (m->flags & I2C_M_RD) {
            for (int k = 0; k < m->len; k++) { m->buf[k] = chip.r[chip.ptr]; chip.ptr = (chip.ptr + 1) % chip.size; }
        } else {
            chip.ptr = m->buf[0] % chip.size;
            for (int k = 1; k < m->len; k++) {
                chip.r[chip.ptr] = m->buf[k]; chip.ptr = (chip.ptr + 1) % chip.size;
                chip.writes++;
            }
        }
    }
    return (int)d->nmsgs;
}

static int bad, n;
#define CHECK(c, ...) do { n++; if (!(c)) { bad++; printf("FAILED line %d: %s  ", __LINE__, #c); printf(__VA_ARGS__); puts(""); } } while (0)

static void put(int kind, const uint8_t *t)
{
    memset(&chip, 0, sizeof chip);
    chip.present = 1;
    chip.size = kind == RTC_DS3231 ? 0x13 : 0x40;
    for (int i = 7; i < chip.size; i++) chip.r[i] = kind == RTC_DS3231 ? 0 : (uint8_t)(0x91 * i);
    if (kind == RTC_DS3231) { chip.r[0x0e] = 0x1c; chip.r[0x0f] = 0x08; }
    memcpy(chip.r, t, 7);
}

static void zone(const char *in, const char *posix)
{
    char p[80];
    int e = clock_tz_posix(in, p, sizeof p);
    CHECK(posix ? !e && !strcmp(p, posix) : e != 0, "'%s' -> %d '%s'", in, e, e ? "" : p);
}

static void off(const char *in, const char *utc, long want)
{
    struct tm tm = {0};
    char p[80];
    strptime(utc, "%Y-%m-%d %H:%M:%S", &tm);
    time_t t = timegm(&tm);
    CHECK(!clock_tz_posix(in, p, sizeof p), "%s", in);
    long o = clock_gmtoff(p, t);
    CHECK(o == want, "%s at %s: %ld, not %ld", in, utc, o, want);
    CHECK(clock_utc(p, t + o) == t, "%s at %s: back to UTC", in, utc);
}

int main(void)
{
    rtc_t r;
    uint8_t t[7];
    time_t u;
    int h, c;
    /* every day from 2024 to 2099, at changing times: encode, decode */
    srand(1);
    for (long long d = CLOCK_MIN; d < 4102444800LL; d += 86400) {
        time_t x = (time_t)(d + rand() % 86400);
        rtc_encode(x, t);
        int e = rtc_decode(t, &u, &h);
        if (e || u != x || h) { CHECK(0, "%lld came back as %lld", (long long)x, (long long)u); break; }
        n++;
    }
    /* 12-hour form: 12 AM is 0, 12 PM is 12, 11 PM is 23 */
    const uint8_t ap[3][2] = { { 0x52, 0 }, { 0x72, 12 }, { 0x71, 23 } };
    for (int i = 0; i < 3; i++) {
        uint8_t q[7] = { 0x30, 0x59, ap[i][0], 7, 0x12, 0x12, 0x26 };
        CHECK(!rtc_decode(q, &u, &h) && u % 86400 / 3600 == ap[i][1], "12-hour form %02x", ap[i][0]);
    }
    /* not a clock */
    const uint8_t no[][7] = { { 0 }, { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, { 0x1a, 0, 0, 1, 1, 1, 0x26 }, { 0, 0x60, 0, 1, 1, 1, 0x26 },
        { 0, 0, 0x24, 1, 1, 1, 0x26 }, { 0, 0, 0, 0, 1, 1, 0x26 }, { 0, 0, 0, 9, 1, 1, 0x26 }, { 0, 0, 0, 1, 0x31, 0x04, 0x26 }, { 0, 0, 0, 1, 1, 0x13, 0x26 } };
    for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++) CHECK(rtc_decode(no[i], &u, &h), "case %u is taken for a clock", i);

    /* nothing there, or something else: nothing is written */
    memset(&chip, 0, sizeof chip);
    CHECK(rtc_read(&r) == 0 && rtc_write(1797000000, &c) == -1 && c == RTC_NONE, "no chip");
    put(RTC_DS1307, no[1]);
    CHECK(rtc_read(&r) == 0 && rtc_write(1797000000, &c) == -1 && chip.writes == 0, "something else at 0x68: %d bytes written", chip.writes);

    for (int k = RTC_DS3231; k <= RTC_DS1307; k++) {
        const uint8_t good[7] = { 0x11, 0x20, 0x15, 7, 0x12, 0x12, 0x26 }, fresh[7] = { 0, 0, 0, 1, 1, 1, 0 };
        put(k, good);
        CHECK(rtc_read(&r) == 1 && r.chip == k && !r.stopped && r.utc == 1797088811, "%s: %d %d %lld", rtc_name(k), r.chip, r.stopped, (long long)r.utc);
        /* a new module: the time is not good until it is set */
        put(k, fresh);
        if (k == RTC_DS3231) { chip.r[0x0e] = 0x9c; chip.r[0x0f] = 0x88; chip.r[5] |= 0x80; } else chip.r[0] = 0x80;
        uint8_t ram[64];
        memcpy(ram, chip.r, 64);
        CHECK(rtc_read(&r) == 1 && r.chip == k && r.stopped, "%s fresh: %d %d", rtc_name(k), r.chip, r.stopped);
        CHECK(rtc_write(1797088811, &c) == 0 && c == k, "%s: set", rtc_name(k));
        CHECK(rtc_read(&r) == 1 && !r.stopped && r.utc == 1797088811, "%s: read back", rtc_name(k));
        if (k == RTC_DS3231) CHECK(chip.r[0x0e] == 0x1c && chip.r[0x0f] == 0x08, "DS3231 control %02x status %02x", chip.r[0x0e], chip.r[0x0f]);
        else CHECK(!memcmp(ram + 7, chip.r + 7, 57), "DS1307: control and RAM as they were");
    }
    CHECK(chip.other == 0, "%d transfers to another address", chip.other);

    zone("", "UTC0"); zone("+03:00", "<+0300>-3:00"); zone("-5", "<-0500>+5:00"); zone("+0530", "<+0530>-5:30");
    zone("CET-1CEST,M3.5.0,M10.5.0/3", "CET-1CEST,M3.5.0,M10.5.0/3"); zone("UTC0", "UTC0"); zone("<+03>-3", "<+03>-3");
    zone("Europe/Berlin", NULL); zone("Turkey", NULL); zone(":x", NULL); zone("+15:00", NULL); zone("+3:75", NULL); zone("3", NULL); zone("A B1", NULL);
    off("+03:00", "2026-12-12 12:00:00", 10800); off("-03:30", "2026-12-12 12:00:00", -12600); off("+05:45", "2026-06-12 23:30:00", 20700);
    const char *de = "<+01>-1<+02>,M3.5.0/2,M10.5.0/3";
    off(de, "2026-03-29 00:59:59", 3600); off(de, "2026-03-29 01:00:00", 7200);
    off(de, "2026-10-25 01:00:00", 3600); off("EST5EDT,M3.2.0,M11.1.0", "2026-07-01 00:00:00", -14400);
    /* the clock and the zone together */
    const long long noon = 1797076800LL;               /* 2026-12-12 12:00 UTC */
    char m[120], z[80];
    mkdir("build", 0755); mkdir(CONF_DIR, 0755);
#define FRESH(t) do { unlink(CLOCK_CONF); unlink(CLOCK_STATE); unlink(CONF_DIR "/network.conf"); \
        the_time.tv_sec = (t); the_time.tv_usec = 0; memset(&chip, 0, sizeof chip); } while (0)
#define SHOWS(t) CHECK(the_time.tv_sec == (t), "the clock is off by %lld s", (long long)the_time.tv_sec - (long long)(t))
    /* from the network without a zone: UTC; then +3: three hours on; then -5 */
    FRESH(1000);
    CHECK(!clock_put(noon * 1000000, "UTC0", "ntp"), "put"); SHOWS(noon);
    CHECK(clock_zone_hint() && !clock_zone_hint(), "the hint comes once");
    CHECK(!clock_tz_set("+03:00", m, sizeof m) && strstr(m, "UTC+03:00") && strstr(m, "15:00"), "%s", m); SHOWS(noon + 10800);
    CHECK(!clock_tz_set("-05:00", m, sizeof m), "%s", m); SHOWS(noon - 18000);
    CHECK(!clock_tz_set("-", m, sizeof m) && strstr(m, "-05:00"), "%s", m); SHOWS(noon - 18000);
    CHECK(clock_tz_set("Mars", m, sizeof m) == 1 && clock_tz_set("rule", m, sizeof m) == 1, "%s", m); SHOWS(noon - 18000);
    /* Berlin in winter, then the same zone asked in summer */
    CHECK(!clock_tz_set(de, m, sizeof m) && strstr(m, "UTC+01:00"), "%s", m); SHOWS(noon + 3600);
    CHECK(clock_tz_get(z, sizeof z) && !strcmp(z, de), "%s", z);
    conf_t cf; memset(&cf, 0, sizeof cf); conf_load(&cf, CLOCK_CONF);
    CHECK(!strcmp(conf_get(&cf, "ZONE_MENU", ""), "rule") && !strcmp(conf_get(&cf, "HINTED", ""), "1"), "the menu's key, the hint kept");
    clock_tz_posix(de, z, sizeof z);
    CHECK(!clock_put((noon + 200LL * 86400) * 1000000, z, "ntp"), "put"); SHOWS(noon + 200LL * 86400 + 7200);
    /* a time that never had a zone stays while the menu steps through some ... */
    FRESH(noon);
    clock_tz_set("+01:00", m, sizeof m); clock_tz_set("+02:00", m, sizeof m); clock_tz_set("+03:00", m, sizeof m); SHOWS(noon);
    /* ... and moves with the zone after a restart, or once the network gave it */
    unlink(CLOCK_STATE);
    clock_tz_set("+04:00", m, sizeof m); SHOWS(noon + 3600);
    /* dsomod_wifi.txt's zone of before clock.conf: kept, and known to the menu */
    FRESH(noon);
    FILE *f = fopen(CONF_DIR "/network.conf", "w"); fputs("NTP=1\nTIMEZONE=+0530\n", f); fclose(f);
    boot(); memset(&cf, 0, sizeof cf); conf_load(&cf, CLOCK_CONF);
    CHECK(!strcmp(conf_get(&cf, "TIMEZONE", ""), "+0530") && !strcmp(conf_get(&cf, "ZONE_MENU", ""), "+05:30"), "the old setting is taken over");
    /* a module: a new one is not believed, NTP sets it in UTC, the next start reads it */
    for (int k = RTC_DS3231; k <= RTC_DS1307; k++) {
        const uint8_t fresh[7] = { k == RTC_DS1307 ? 0x80 : 0, 0, 0, 1, 1, 1, 0 };
        FRESH(2000); clock_tz_set("+03:00", m, sizeof m);
        put(k, fresh); if (k == RTC_DS3231) chip.r[0x0f] = 0x88;
        boot(); SHOWS(2000);
        CHECK(!clock_put(noon * 1000000 + 300000, "<+0300>-3:00", "ntp"), "put"); SHOWS(noon + 10800 + 1);
        CHECK(rtc_read(&r) == 1 && !r.stopped && r.utc == noon + 1, "%s holds UTC: %lld", rtc_name(k), (long long)r.utc - noon);
        unlink(CLOCK_STATE); the_time.tv_sec = 2000;
        boot(); SHOWS(noon + 1 + 10800);
        memset(&cf, 0, sizeof cf); conf_load(&cf, CLOCK_STATE);
        CHECK(!strcmp(conf_get(&cf, "SOURCE", ""), "rtc") && !strcmp(conf_get(&cf, "RTC", ""), rtc_name(k)), "source %s", conf_get(&cf, "SOURCE", ""));
        /* RTC=0: left alone */
        f = fopen(CLOCK_CONF, "a"); fputs("RTC=0\n", f); fclose(f);
        int w = chip.writes; the_time.tv_sec = 2000;
        boot(); clock_put(noon * 1000000, "UTC0", "ntp"); CHECK(chip.writes == w, "RTC=0 and still written");
    }
    CHECK(clock_hand(5000, NULL, m, sizeof m) == 1 && clock_hand(noon * 1000, "Mars", m, sizeof m) == 1, "nonsense by hand");
    CHECK(chip.other == 0, "%d transfers to another address", chip.other);
    FRESH(0);
    printf("clock: %d checks, %d failed\n", n, bad);
    return bad != 0;
}
