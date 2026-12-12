/* clock.h - the scope's clock: time zone, RTC module (clock.c, rtc.c) */
#ifndef DSOMOD_CLOCK_H
#define DSOMOD_CLOCK_H
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define CLOCK_CONF   "/etc/dsomod/clock.conf"
#define CLOCK_STATE  "/tmp/dsomod-clock"
#define CLOCK_MIN    1704067200LL              /* 2024-01-01: before this it is not set */

/* ---- time zone (clock.c) ---- */
/* "+03:00", "-5", "+0530" or a POSIX TZ string -> POSIX; "" -> "UTC0".
 * 0, or -1 for a string that is not usable */
int  clock_tz_posix(const char *in, char *out, size_t n);
/* the zone as set: clock.conf, then network.conf; 1 set, 0 not (out: "") */
int  clock_tz_get(char *out, size_t n);
/* seconds local time is ahead of UTC at this moment */
long clock_gmtoff(const char *posix, time_t utc);
time_t clock_utc(const char *posix, time_t local);            /* the clock's local time -> UTC */
void clock_zone_text(long gmtoff, char *out, size_t n);        /* "UTC+03:00" */
/* set the clock to this UTC time (shown as local time), and the RTC module if
 * there is one; src: "ntp", "rtc", "browser", "file". 0 ok, -1 errno */
int  clock_put(long long utc_us, const char *posix, const char *src);

/* the same for `dsomod clock` and the web page; msg: one line. 0 ok */
int  clock_tz_set(const char *zone, char *msg, size_t len);
int  clock_hand(long long utc_ms, const char *zone, char *msg, size_t len);   /* zone NULL: as set */
/* 1 the first time it is called, ever: tell the user to choose a zone */
int  clock_zone_hint(void);

/* ---- RTC module (rtc.c) ---- */
enum { RTC_NONE, RTC_DS3231, RTC_DS1307 };

typedef struct {
    int    chip;                               /* RTC_* */
    int    stopped;                            /* the chip says its time is not good */
    time_t utc;                                /* 0: the registers hold no date */
} rtc_t;

/* registers <-> time (no I/O, tests/clock) */
int  rtc_decode(const uint8_t reg[7], time_t *utc, int *halted);   /* 0 ok, -1 not a clock */
void rtc_encode(time_t utc, uint8_t reg[7]);

/* 1 found, 0 nothing (or something else) there, -1 no bus */
int  rtc_read(rtc_t *r);
/* write the time (UTC), read back; 0 ok, -1 no module, -2 write or check failed */
int  rtc_write(time_t utc, int *chip);
const char *rtc_name(int chip);
#endif
