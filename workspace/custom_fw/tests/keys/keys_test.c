/* keys_test.c - pkey.c's front panel queue against what libanolis's
 * kbd_module_read does with each read (its rule, written again here): no
 * press is lost, releases and knob steps are all counted, the order stays.
 * Runs on the PC: make test-keys. */
#define PKEY_TEST
#include "../../src/dsomod/pkey.c"
#include <stdio.h>
#include <stdlib.h>

static int checks, bad;
#define CHECK(c, ...) do { checks++; if (!(c)) { if (bad++ < 20) { printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); putchar('\n'); } } } while (0)

/* what phoenix sees of one read: the last key event and how many like it */
static int hantek(const struct input_event *e, int n, int *code, int *value)
{
    int cnt = 0;
    for (int i = n - 1; i >= 0; i--) {
        if (e[i].type != EV_KEY) continue;
        if (!cnt) { *code = e[i].code; *value = e[i].value; cnt = 1; }
        else if (e[i].code == *code && e[i].value == *value) cnt++;
    }
    return cnt;
}

static int add(struct input_event *q, int n, int code, int value, long ms)
{
    memset(q + n, 0, 2 * sizeof *q);
    for (int i = 0; i < 2; i++) { q[n + i].time.tv_sec = ms / 1000; q[n + i].time.tv_usec = ms % 1000 * 1000; }
    q[n].type = EV_KEY; q[n].code = (unsigned short)code; q[n].value = value;
    return n + 2;                                              /* the second is a SYN */
}

/* everything waiting in q goes to phoenix; down[]: presses, up[]: releases */
static int drain(struct input_event *q, int n, int down[64], int up[64], int *order, int *no)
{
    int reads = 0;
    while (n) {
        int k = pkey_run(q, n), code, value;
        CHECK(k > 0 && k <= n, "run of %d from %d", k, n);
        if (k <= 0 || k > n) break;
        int c = hantek(q, k, &code, &value);
        if (c) {
            if (value) down[code] += c; else up[code] += c;
            if (order && value == 1 && !is_knob((unsigned)code)) order[(*no)++] = code;
        }
        memmove(q, q + k, (size_t)(n - k) * sizeof *q);
        n -= k;
        reads++;
    }
    return reads;
}

int main(void)
{
    static struct input_event q[4096];
    int down[64] = { 0 }, up[64] = { 0 }, code = 0, value = -1, n = 0;

    /* the fault: a press and its release in one read */
    n = add(q, n, 18, 1, 0); n = add(q, n, 18, 0, 100);
    int c = hantek(q, n, &code, &value);
    CHECK(c == 1 && value == 0, "the stock rule should lose the press (count %d, value %d)", c, value);
    int r = drain(q, n, down, up, 0, 0);
    CHECK(r == 2 && down[18] == 1 && up[18] == 1, "press and release: %d reads, %d down, %d up", r, down[18], up[18]);

    /* 12 steps of a knob: one read, counted */
    memset(down, 0, sizeof down); memset(up, 0, sizeof up); n = 0;
    for (int i = 0; i < 12; i++) { n = add(q, n, 40, 1, i); n = add(q, n, 40, 0, i); }
    r = drain(q, n, down, up, 0, 0);
    CHECK(r == 1 && up[40] == 12, "knob: %d reads, %d steps", r, up[40]);

    /* steps that waited: phoenix's acceleration for each 40 ms of them, not for all at once */
    CHECK(pkey_fast(1) == 1 && pkey_fast(2) == 2 && pkey_fast(3) == 2 && pkey_fast(4) == 4 && pkey_fast(9) == 16 && pkey_fast(15) == 128 && pkey_fast(16) == 200, "phoenix's law");
    for (int gap = 3; gap <= 100; gap++) {
        n = 0;
        for (int i = 0; i < 12; i++) { n = add(q, n, 40, 1, 1000 + i * gap); n = add(q, n, 40, 0, 1000 + i * gap); }
        unsigned t = pkey_total(q, n), one = (unsigned)(39 / gap) + 1;              /* so many fall into 40 ms */
        CHECK(gap < 20 || t == 12, "slow: %u of 12 steps at %d ms", t, gap);
        CHECK(t <= 200 && t >= pkey_fast(one > 12 ? 12 : one), "%u at %d ms", t, gap);
    }
    n = 0;
    for (int i = 0; i < 12; i++) n = add(q, n, 40, 0, 1000 - i);                    /* the clock went back */
    CHECK(pkey_total(q, n) == 12, "clock set back: %u", pkey_total(q, n));

    /* which knobs' next step waits for a picture: positions and scales, not the level, not V0 */
    for (int v = 37; v <= 52; v++) {
        n = add(q, 0, v, 1, 0);
        CHECK(!pkey_moves(q, n), "the press of knob %d is no step", v);
        n = add(q, n, v, 0, 0);
        CHECK(pkey_moves(q, n) == (v < 43 || v > 46), "knob %d", v);
    }
    n = add(q, 0, 18, 1, 0); n = add(q, n, 18, 0, 0);
    CHECK(!pkey_moves(q, n), "a key is no knob");

    /* the read ends between a step's press and release */
    memset(up, 0, sizeof up); n = 0;
    for (int i = 0; i < 5; i++) { n = add(q, n, 40, 1, i); if (i < 4) n = add(q, n, 40, 0, i); }
    int k = pkey_run(q, n);
    CHECK(k == n - 2 && q[k - 2].type == EV_KEY && q[k - 2].value == 0, "the run ends on a release");
    drain(q, n, down, up, 0, 0);
    CHECK(up[40] == 4, "%d whole steps", up[40]);

    /* a step from the web page or a USB mouse: its press comes in a read of
     * its own, and an open list took that for a step too */
    n = add(q, 0, 45, 1, 0);
    CHECK(hantek(q, pkey_run(q, n), &code, &value) == 1 && value == 1, "without pkey_knobs() the press is a key");
    pkey_knobs(q, n);
    CHECK(!hantek(q, pkey_run(q, n), &code, &value), "a knob's press alone is nothing");
    n = add(q, 0, 45, 0, 20); pkey_knobs(q, n);
    CHECK(hantek(q, n, &code, &value) == 1 && value == 0 && code == 45, "its release is the step");
    n = add(q, 0, 18, 1, 0); pkey_knobs(q, n);
    CHECK(hantek(q, n, &code, &value) == 1 && value == 1, "a button's press stays");

    /* a held key's repeats: one read */
    n = 0; memset(down, 0, sizeof down);
    n = add(q, n, 5, 1, 0); for (int i = 0; i < 20; i++) n = add(q, n, 5, 2, 250 + 33 * i);
    n = add(q, n, 5, 0, 1000);
    r = drain(q, n, down, up, 0, 0);
    CHECK(r == 3 && down[5] == 21, "repeats: %d reads, %d", r, down[5]);

    /* only SYN and MSC: given at once */
    memset(q, 0, 3 * sizeof *q); q[1].type = EV_MSC;
    CHECK(pkey_run(q, 3) == 3, "no key in it");

    /* old presses are dropped, their releases and new presses stay */
    n = 0;
    n = add(q, n, 5, 1, 1000); n = add(q, n, 5, 0, 1100); n = add(q, n, 6, 1, 15000); n = add(q, n, 6, 0, 15100);
    n = pkey_stale(q, n, 16000);
    memset(down, 0, sizeof down); memset(up, 0, sizeof up);
    drain(q, n, down, up, 0, 0);
    CHECK(!down[5] && up[5] == 1 && down[6] == 1 && up[6] == 1, "stale: %d %d %d %d", down[5], up[5], down[6], up[6]);
    n = add(q, 0, 5, 1, 1000);                                 /* the clock was set: not an age */
    CHECK(pkey_stale(q, n, 1000000000L) == n && pkey_stale(q, n, 500) == n, "a jump of the clock drops nothing");

    /* random hands: buttons and knobs, cut into reads anywhere */
    srand(1);
    for (int t = 0; t < 20000; t++) {
        int want[64] = { 0 }, steps[64] = { 0 }, ord[400], no = 0, got[400], ng = 0;
        memset(down, 0, sizeof down); memset(up, 0, sizeof up);
        static struct input_event all[2000];
        int m = 0, ev = 1 + rand() % 40;
        for (int i = 0; i < ev; i++) {
            int kn = rand() % 3 == 0, cd = kn ? KNOB_FIRST + rand() % 4 : 1 + rand() % 34, rep = kn ? 1 + rand() % 6 : 1;
            while (rep--) {
                m = add(all, m, cd, 1, i); m = add(all, m, cd, 0, i);
                if (kn) steps[cd]++; else { want[cd]++; ord[no++] = cd; }
            }
        }
        int at = 0, have = 0;
        while (at < m || have) {                               /* the kernel gives some, phoenix takes one */
            int take = rand() % 50;
            if (take > m - at) take = m - at;
            if (at < m && !have && !take) take = 1;
            memcpy(q + have, all + at, (size_t)take * sizeof *q); pkey_knobs(q + have, take); at += take; have += take;
            int g = pkey_run(q, have), cd, v, cnt = hantek(q, g, &cd, &v);
            if (cnt && v == 0) up[cd] += cnt;
            CHECK(!cnt || !v || !is_knob((unsigned)cd), "run %d: a knob's press", t);
            if (cnt && v && !is_knob((unsigned)cd)) { down[cd] += cnt; if (ng < 400) got[ng++] = cd; }
            memmove(q, q + g, (size_t)(have - g) * sizeof *q); have -= g;
        }
        for (int i = 0; i < 64; i++) {
            if (is_knob((unsigned)i)) CHECK(up[i] == steps[i], "run %d: knob %d: %d of %d steps", t, i, up[i], steps[i]);
            else CHECK(down[i] == want[i] && up[i] == want[i], "run %d: key %d: %d of %d", t, i, down[i], want[i]);
        }
        CHECK(ng == no && !memcmp(got, ord, (size_t)no * sizeof *ord), "run %d: the order of the presses", t);
    }

    /* phoenix's checksum: CRC-16, 0x1021, from 0 */
    CHECK(pkey_crc((const uint8_t *)"123456789", 9) == 0x31c3, "crc");
    CHECK(pkey_crc((const uint8_t *)"\001", 1) == 0x1021, "crc of 1");
    printf("keys: %d checks, %d failed\n", checks, bad);
    return bad != 0;
}
