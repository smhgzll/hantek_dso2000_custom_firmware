/* rtc.c - a DS3231 or DS1307 clock module on the scope's I2C bus.
 *
 * The scope has no clock of its own that runs without power. Such a module
 * has a battery; its SDA and SCL go to the bus of the keypad controller
 * (0x37) and the calibration EEPROM (0x50), /dev/i2c-0. Both chips answer at
 * 0x68 and keep the time in registers 0-6 in the same form.
 *
 * Only address 0x68 is ever used here: every transfer is one I2C_RDWR call
 * that names its address, so nothing can go to the EEPROM. Nothing is written
 * unless registers 0-6 read like a clock first.
 *
 * Telling the chips apart: a DS3231's registers end at 0x12 and reading goes
 * on at 0x00; a DS1307 has RAM there, up to 0x3f. (A DS3232 has RAM too and
 * is taken for a DS1307: its time works, its "stopped" mark is not seen.)
 *
 * The module holds UTC; clock.c turns it into local time.
 */
#include "clock.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>

#define RTC_BUS   "/dev/i2c-0"
#define RTC_ADDR  0x68

static int from_bcd(uint8_t b, int lo, int hi)      /* -1: not BCD, or out of range */
{
    int v = (b >> 4) * 10 + (b & 15);
    return (b & 15) > 9 || (b >> 4) > 9 || v < lo || v > hi ? -1 : v;
}

static uint8_t to_bcd(int v) { return (uint8_t)(v / 10 << 4 | v % 10); }

/* registers: seconds (bit 7: DS1307 halted), minutes, hours (bit 6: 12-hour
 * form, bit 5 then PM), weekday 1-7, date, month (bit 7: DS3231 century), year */
int rtc_decode(const uint8_t r[7], time_t *utc, int *halted)
{
    int s = from_bcd(r[0] & 0x7f, 0, 59), m = from_bcd(r[1], 0, 59), h;
    if (r[2] & 0x80) return -1;
    if (r[2] & 0x40) {
        h = from_bcd(r[2] & 0x1f, 1, 12);
        if (h >= 0) h = h % 12 + (r[2] & 0x20 ? 12 : 0);
    } else h = from_bcd(r[2], 0, 23);
    int d = from_bcd(r[4], 1, 31), mo = from_bcd(r[5] & 0x7f, 1, 12), y = from_bcd(r[6], 0, 99);
    if (s < 0 || m < 0 || h < 0 || d < 0 || mo < 0 || y < 0 || r[3] < 1 || r[3] > 7 || (r[5] & 0x60)) return -1;
    struct tm tm = { .tm_sec = s, .tm_min = m, .tm_hour = h, .tm_mday = d, .tm_mon = mo - 1, .tm_year = 100 + y };
    time_t t = timegm(&tm);
    if (tm.tm_mday != d) return -1;                 /* 31 April */
    *utc = t;
    *halted = r[0] >> 7;
    return 0;
}

void rtc_encode(time_t utc, uint8_t r[7])
{
    struct tm tm;
    gmtime_r(&utc, &tm);
    r[0] = to_bcd(tm.tm_sec);                       /* bit 7 clear: a DS1307 runs */
    r[1] = to_bcd(tm.tm_min);
    r[2] = to_bcd(tm.tm_hour);                      /* 24-hour form */
    r[3] = (uint8_t)(tm.tm_wday + 1);
    r[4] = to_bcd(tm.tm_mday);
    r[5] = to_bcd(tm.tm_mon + 1);
    r[6] = to_bcd(tm.tm_year % 100);
}

static int xfer(int fd, struct i2c_msg *m, int n)
{
    struct i2c_rdwr_ioctl_data d = { .msgs = m, .nmsgs = (unsigned)n };
    return ioctl(fd, I2C_RDWR, &d) == n ? 0 : -1;
}

static int regs_get(int fd, uint8_t reg, uint8_t *b, int n)
{
    struct i2c_msg m[2] = {
        { .addr = RTC_ADDR, .flags = 0, .len = 1, .buf = &reg },
        { .addr = RTC_ADDR, .flags = I2C_M_RD, .len = (unsigned short)n, .buf = b },
    };
    return xfer(fd, m, 2);
}

static int regs_put(int fd, uint8_t reg, const uint8_t *b, int n)
{
    uint8_t w[9];
    if (n > 8) return -1;
    w[0] = reg;
    memcpy(w + 1, b, (size_t)n);
    struct i2c_msg m = { .addr = RTC_ADDR, .flags = 0, .len = (unsigned short)(n + 1), .buf = w };
    return xfer(fd, &m, 1);
}

static int probe(int fd, rtc_t *r)
{
    uint8_t t[7], x[12];
    int halted = 0;
    memset(r, 0, sizeof *r);
    if (regs_get(fd, 0x00, t, 7) || rtc_decode(t, &r->utc, &halted)) return 0;
    r->chip = RTC_DS1307;
    r->stopped = halted;
    /* 0x0e-0x12, then on a DS3231 0x00-0x06 again */
    time_t t2 = 0;
    int h2;
    if (!regs_get(fd, 0x0e, x, 12) && !rtc_decode(x + 5, &t2, &h2) && t2 >= r->utc && t2 - r->utc <= 2 && !(x[1] & 0x70)) {
        r->chip = RTC_DS3231;
        r->stopped = x[1] >> 7;                     /* OSF: it stood still once since it was set */
    }
    return 1;
}

int rtc_read(rtc_t *r)
{
    memset(r, 0, sizeof *r);
    int fd = open(RTC_BUS, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    int ok = probe(fd, r);
    close(fd);
    return ok;
}

int rtc_write(time_t utc, int *chip)
{
    rtc_t r;
    uint8_t t[7], c[2];
    if (chip) *chip = RTC_NONE;
    int fd = open(RTC_BUS, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    if (!probe(fd, &r)) { close(fd); return -1; }
    if (chip) *chip = r.chip;
    rtc_encode(utc, t);
    int bad = regs_put(fd, 0x00, t, 7);
    if (!bad && r.chip == RTC_DS3231 && !(bad = regs_get(fd, 0x0e, c, 2))) {
        /* run on the battery too (EOSC 0); the time is good again (OSF 0) */
        if (c[0] & 0x80) { c[0] &= 0x7f; bad |= regs_put(fd, 0x0e, c, 1); }
        if (c[1] & 0x80) { c[1] &= 0x7f; bad |= regs_put(fd, 0x0f, c + 1, 1); }
    }
    if (!bad) bad = !probe(fd, &r) || r.stopped || r.utc < utc || r.utc - utc > 2;
    close(fd);
    return bad ? -2 : 0;
}

const char *rtc_name(int chip)
{
    return chip == RTC_DS3231 ? "DS3231" : chip == RTC_DS1307 ? "DS1307" : "none";
}
