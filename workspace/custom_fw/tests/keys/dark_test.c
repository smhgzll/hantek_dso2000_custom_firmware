/* dark_test.c - the display that is switched off (dark.h), on the PC: which
 * keys switch it on, which are passed on, the Display key held. In a folder of
 * its own in place of /tmp, with a file for the kernel's switch. make test-keys */
#include <stdio.h>
#include <string.h>
#include "dark.h"

static int checks, bad;
#define CHECK(c, ...) do { checks++; if (!(c)) { bad++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)

static int blank(void) { char b = 0; int fd = open(DARK_BLANK, O_RDONLY); if (fd >= 0) { if (read(fd, &b, 1) != 1) b = 0; close(fd); } return b; }
static void later(void) { struct timespec t = { 0, (DARK_SAME + 60) * 1000000L }; nanosleep(&t, NULL); }
static long long g_ms = 100000;
/* an event of the front panel; knob: a step */
static int panel(dark_t *d, int code, int value) { return dark_event(d, EV_KEY, code, value, 1, code >= 37 && code <= 52, g_ms); }
static void sync_(dark_t *d) { CHECK(!dark_event(d, EV_SYN, SYN_REPORT, 0, 1, 0, g_ms), "a sync is kept"); }
static void mark(dark_t *d) { CHECK(dark_event(d, EV_SYN, SYN_CONFIG, DARK_MARK, 1, 0, g_ms), "the mark is passed on"); }

int main(void)
{
    dark_t d = { 0 }, u = { 0 };
    int fd = open(DARK_BLANK, O_CREAT | O_WRONLY, 0644);
    close(fd);
    unlink(DARK_FLAG); unlink(DARK_WOKE);

    /* on: everything passes */
    CHECK(!dark_on(), "off at the start");
    CHECK(!panel(&d, 5, 1) && !panel(&d, 5, 0) && !panel(&d, 45, 0), "a key was kept back with the display on");

    /* off: the press that switches it on is for nobody, nor are its repeats and its release */
    CHECK(!dark_set(1) && dark_on() && blank() == '4', "off");
    CHECK(!panel(&d, 5, 0), "a release (of the key that switched it off) is passed on");
    CHECK(dark_on(), "a release switched it on");
    CHECK(panel(&d, 14, 1) && !dark_on() && blank() == '0', "a key switches it on");
    CHECK(panel(&d, 14, 2) && panel(&d, 14, 0), "the rest of that press");
    later();
    CHECK(!panel(&d, 14, 1) && !panel(&d, 14, 0), "the next press is a press again");

    /* a knob: its step has no press; the steps of one turn go with the first */
    dark_set(1);
    CHECK(panel(&d, 45, 0) && !dark_on(), "a knob switches it on");
    CHECK(panel(&d, 45, 0), "the second step of the turn");
    later();
    CHECK(!panel(&d, 45, 0), "a later step");

    /* the web page's keys leave it off, and are passed on */
    dark_set(1);
    mark(&d); CHECK(!panel(&d, 14, 1), "a marked press"); sync_(&d);
    mark(&d); CHECK(!panel(&d, 14, 0), "a marked release"); sync_(&d);
    mark(&d); CHECK(!panel(&d, 45, 1), "a marked step"); sync_(&d);
    CHECK(dark_on(), "a marked key switched it on");
    CHECK(panel(&d, 14, 1) && !dark_on(), "the mark holds for one event only");
    panel(&d, 14, 0);
    later();

    /* the same press seen by two readers */
    dark_set(1);
    CHECK(panel(&d, 14, 1) && panel(&u, 14, 1), "the second reader");
    CHECK(panel(&d, 14, 0) && panel(&u, 14, 0), "its release");
    later();

    /* Display held: off after two seconds, at the release or at a repeat; a short press is phoenix's alone */
    CHECK(!panel(&d, DARK_KEY, 1), "Display is passed on"); g_ms += 400;
    CHECK(!panel(&d, DARK_KEY, 0) && !dark_on(), "a short press");
    panel(&d, DARK_KEY, 1); g_ms += 2100;
    CHECK(!panel(&d, DARK_KEY, 0) && dark_on(), "held, then let go");
    CHECK(panel(&d, DARK_KEY, 1) && !dark_on(), "Display switches it on too"); g_ms += 2100;
    CHECK(panel(&d, DARK_KEY, 0) && !dark_on(), "that press, held, does not switch it off again");
    later();
    panel(&d, DARK_KEY, 1); g_ms += 500; panel(&d, DARK_KEY, 2); CHECK(!dark_on(), "too short"); g_ms += 1600;
    CHECK(!panel(&d, DARK_KEY, 2) && dark_on(), "still held");
    CHECK(!panel(&d, DARK_KEY, 0) && dark_on(), "its release leaves it off");
    dark_set(0);
    /* a PC keyboard's key with the same code is not Display */
    dark_event(&u, EV_KEY, DARK_KEY, 1, 0, 0, g_ms); g_ms += 5000; dark_event(&u, EV_KEY, DARK_KEY, 0, 0, 0, g_ms);
    CHECK(!dark_on(), "another keyboard's key 11");

    /* no such switch in the kernel: no flag either */
    unlink(DARK_BLANK);
    CHECK(dark_set(1) && !dark_on(), "a flag without a switch");
    unlink(DARK_WOKE);
    printf("%d checks, %d failed\n", checks, bad);
    return bad != 0;
}
