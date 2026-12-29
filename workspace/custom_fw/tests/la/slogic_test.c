/* slogic_test.c - la_slogic.h on a PC: the rates, the start command, the
 * samples kept below 1 MHz, and the check for samples that never came,
 * against a made-up analyzer and a made-up scope.
 *
 * It checks that dsomod does what its notes on the protocol say. It cannot
 * show that the notes are right: no real SLogic8 U2 was there to try.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "la_read.h"
#include "la_slogic.h"

static long checks, wrong;
#define CHECK(c, ...) do { checks++; if (!(c)) { wrong++; printf("WRONG %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static void rates(void)
{
    static const struct { uint32_t want, get, wire; unsigned div; } t[] = {
        { 20000, 20000, 1000000, 50 }, { 25000, 25000, 1000000, 40 }, { 50000, 50000, 1000000, 20 },
        { 100000, 100000, 1000000, 10 }, { 200000, 200000, 1000000, 5 }, { 250000, 250000, 1000000, 4 },
        { 500000, 500000, 1000000, 2 }, { 1000000, 1000000, 1000000, 1 }, { 2000000, 2000000, 2000000, 1 },
        { 3000000, 2000000, 2000000, 1 }, { 4000000, 4000000, 4000000, 1 }, { 6000000, 5000000, 5000000, 1 },
        { 8000000, 8000000, 8000000, 1 }, { 12000000, 10000000, 10000000, 1 }, { 16000000, 16000000, 16000000, 1 },
        { 24000000, 20000000, 20000000, 1 }, { 150000, 125000, 1000000, 8 }, { 300000, 250000, 1000000, 4 },
        { 100000000, 40000000, 40000000, 1 },
    };
    uint32_t w;
    unsigned d;
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        uint32_t r = slogic_rate(t[i].want, &w, &d);
        CHECK(r == t[i].get && w == t[i].wire && d == t[i].div, "%u: %u, wire %u, 1 of %u", t[i].want, r, w, d);
        CHECK(slogic_rate_fits(t[i].want) == (t[i].want == t[i].get), "fits %u", t[i].want);
    }
    CHECK(slogic_rate(0, &w, &d) == 0 && !slogic_rate_fits(0), "rate 0");
    for (uint32_t r = 1; r < 1000000; r += 997) {
        uint32_t g = slogic_rate(r, &w, &d);
        CHECK(g && g <= r && g * d == w && w == 1000000, "%u: %u x %u", r, g, d);
    }
    uint8_t c[4];
    slogic_start_cmd(16000000, c);
    CHECK(c[0] == 16 && c[1] == 0 && c[2] == 8 && c[3] == 0, "start 16 MHz: %02x %02x %02x %02x", c[0], c[1], c[2], c[3]);
}

/* one of div is kept, however the stream is cut into transfers */
static void keep(void)
{
    static uint8_t in[100000], tmp[100000], out[100000];
    for (size_t i = 0; i < sizeof in; i++) in[i] = (uint8_t)(rand() >> 5);
    static const unsigned divs[] = { 1, 2, 4, 5, 10, 20, 40, 50 };
    for (int k = 0; k < 8; k++)
        for (int round = 0; round < 20; round++) {
            unsigned div = divs[k], skip = 0;
            size_t at = 0, n = 0;
            while (at < sizeof in) {
                size_t len = (size_t)(rand() % 700);
                if (len > sizeof in - at) len = sizeof in - at;
                n += slogic_keep(div, &skip, in + at, len, tmp);
                at += len;
            }
            CHECK(n == (sizeof in + div - 1) / div, "1 of %u: %zu", div, n);
            /* again, collecting */
            skip = 0; at = 0; n = 0;
            while (at < sizeof in) {
                size_t len = (size_t)(1 + rand() % 700);
                if (len > sizeof in - at) len = sizeof in - at;
                n += slogic_keep(div, &skip, in + at, len, out + n);
                at += len;
            }
            size_t bad = 0;
            for (size_t i = 0; i < n; i++) bad += out[i] != in[i * div];
            CHECK(!bad, "1 of %u: %zu samples wrong", div, bad);
        }
}

/* A capture of secs at rate, as la.c takes it. The scope looks every
 * 1..late_ms; the analyzer makes samples at rate * (1 + ppm / 1e6), start_ms
 * after the command; nurb transfers can wait, what comes after that is lost.
 * At stall_at the program stands still for stall_ms; it can read "speed"
 * times the rate, so below 1 it is always late. */
typedef struct {
    double lost;                        /* samples that never came, in all */
    double whole, hole;                 /* what the check calls whole, and how many are missing in it */
    double seen;                        /* where it called a gap (0: never) */
    double full;                        /* lost when the capture was full */
    int out;                            /* it was the reserve that ran out */
} run_t;

static int reserve_ms;                  /* la.conf's RESERVE_MS */
static double hole_at, hole_ms;         /* the analyzer itself loses so much then */
static double hold_at, hold_ms;         /* it keeps so much back then, for 0.1 s, and sends it later */
static double mid_at, mid_ms;           /* the program stands still for so long, just after it took a transfer */
static int mid_k;                       /* ... the how manieth of that round */

static run_t run(double rate, double secs, double ppm, double start_ms, double late_ms,
                 double stall_at, double stall_ms, double speed, double bus)
{
    const la_plan_t plan = la_plan((uint32_t)rate, reserve_ms);
    double usz = (double)plan.size, n = secs * rate;
    const int nurb = plan.n;
    int open = 0;
    slogic_gap_t g = { 0 };
    double t = 0, came = 0, settle = 0, over = 0, before2 = 0, within = 0;  /* within: lost before the last transfer taken */
    int all = 0;                        /* the last round took all transfers */
    run_t r = { 0 };
    while (came < n || settle > 0) {
        double dt = (1 + (late_ms - 1) * rand() / RAND_MAX) / 1000;
        if (stall_ms > 0 && t + dt >= stall_at) { dt += stall_ms / 1000; stall_ms = 0; }
        t += dt;
        double now = t, treap = t, was = came, before = r.lost, behind = t * rate - came;
        int k;
        for (k = 0; k < nurb; k++) {
            double made = (t - start_ms / 1000) * rate * (1 + ppm / 1e6);
            if (made < 0) made = 0;
            r.lost = made * (1 - bus) + over + (hole_ms > 0 && t >= hole_at ? hole_ms / 1000 * rate : 0);
            if (hold_ms > 0 && t >= hold_at && t < hold_at + 0.1) made -= hold_ms / 1000 * rate;   /* what the cable is too slow for, and what found no transfer */
            double wait = made - r.lost - came;
            if (wait > nurb * usz) {
                over += wait - nurb * usz;
                r.lost += wait - nurb * usz;
                wait = nurb * usz;
            }
            if (wait < usz) break;              /* no transfer is full */
            if (came < n && came + usz >= n) r.full = r.lost;
            if (t * rate - came > behind) behind = t * rate - came;
            came += usz;
            within = r.lost;
            treap = t;
            if (mid_ms > 0 && t >= mid_at && k >= mid_k) { t += mid_ms / 1000; mid_ms = 0; }
            t += usz / rate / speed;            /* the work on it; it is handed in again before the next */
        }
        double miss = 0;
        const int full = k == nurb && slogic_full(&g, behind, rate, usz, nurb), sure = !open;
        if (k) {
            int v = slogic_gap(&g, treap, rate, came, k == nurb ? slogic_waiting(treap - now, rate, usz, nurb) : 0, usz, &miss);
            if (v == SLG_WHOLE) { r.whole = came; r.hole = within; }
            open = v == SLG_OPEN;
            if (v != SLG_OPEN && treap >= SLOGIC_WATCH_S) settle = 0;
            else if (came >= n && settle <= 0) settle = (treap > SLOGIC_WATCH_S ? treap : SLOGIC_WATCH_S) + 0.5;
        }
        if (settle > 0 && now > settle) {
            settle = 0;
            if (open) miss = slogic_missing(&g, 2);
        }
        if (miss > 0) { r.seen = came; break; }
        if (full && came < n) { 
            /* (as in la.c: with two full rounds in a row, what came before this one) */
            r.seen = came; r.out = 1;
            if (sure) { r.whole = all ? was : came; r.hole = all ? before2 : before; }
            break;
        }
        all = k == nurb; before2 = before;
    }
    return r;
}

static long mids;                       /* pauses in the midst of a round that took place */

static void gaps(int rounds)
{
    static const double rates[] = { 1e6, 2e6, 4e6, 8e6, 16e6, 20e6 };
    for (int i = 0; i < 6; i++)
        for (int k = 0; k < rounds; k++) {
            double f = rates[i], late = 1 + rand() % 12, ppm = rand() % 1000 - 500, start = rand() % 3 ? 1 : rand() % 130;
            reserve_ms = k % 3 ? 0 : 50 + rand() % 950;
            const la_plan_t p = la_plan((uint32_t)f, reserve_ms);
            double usz = (double)p.size, one = usz / f * 1000, hold = la_plan_ms(p, p.n, (uint32_t)f);     /* ms a transfer holds, and all of them */
            double small = 3 * usz + 0.01 * f;  /* a hole that may go unseen */
            double tiny = 3 * usz + 0.002 * f;  /* the same, when the scope is not always late */
            if (late > hold / 2) late = hold / 2;
            run_t r = run(f, 0.01 + (rand() % 8000) / 1000.0, ppm, start, late, 0, 0, 1000, 1);
            CHECK(!r.lost && !r.seen, "%.0f MHz, no loss: a gap at %.0f (lost %.0f, start %.0f, late %.0f ms, %.0f ppm)",
                  f / 1e6, r.seen, r.lost, start, late, ppm);
            /* a pause longer than the transfers can bridge by 5 transfers' time and 2 % of the time before it */
            double at = 0.3 + (rand() % 30) / 10.0, pause = hold + 5 * one + at * 1000 * 0.02 + rand() % 200;
            r = run(f, at + 2, ppm, start, late, at, pause, 1000, 1);
            CHECK(r.lost > 0 && r.seen > 0, "%.0f MHz: %.0f lost at %.1f s, not seen", f / 1e6, r.lost, at);
            CHECK(r.hole <= small, "%.0f MHz: %.0f missing in the %.0f kept", f / 1e6, r.hole, r.whole);
            CHECK(r.hole <= tiny, "%.0f MHz: %.0f missing in the %.0f kept after a pause", f / 1e6, r.hole, r.whole);
            /* a pause that just runs over, by a transfer or more: a hole shorter than what the clock shows */
            at = 1 + rand() % 40; pause = hold + late + (1.2 + (rand() % 40) / 10.0) * one;
            r = run(f, at + 2, ppm, start, late, at, pause, 1000, 1);
            CHECK(r.lost > 0 && r.seen > 0, "%.0f MHz: %.0f lost at %.1f s by a pause just too long, not seen", f / 1e6, r.lost, at);
            CHECK(r.hole <= usz, "%.0f MHz: %.0f missing in the %.0f kept, just too long", f / 1e6, r.hole, r.whole);
            /* and one that the reserve just bridges */
            pause = hold - 2 * late - 3 * one;
            if (pause > 0) {
                r = run(f, at + 2, ppm, start, late, at, pause, 1000, 1);
                CHECK(!r.lost && !r.seen, "%.0f MHz: a pause of %.0f of %.0f ms at %.1f s: a gap at %.0f", f / 1e6, pause, hold, at, r.seen);
            }
            /* the same two in the midst of a round: the clock was read before the pause then */
            mid_at = at; mid_k = rand() % 3; mid_ms = hold + late + (1.2 + (rand() % 40) / 10.0) * one;
            r = run(f, at + 2, ppm, start, late > 4 * one ? late : 4 * one, 0, 0, 1000, 1);
            CHECK(mid_ms > 0 || (r.lost > 0 && r.seen > 0), "%.0f MHz: %.0f lost at %.1f s by a pause in a round, not seen", f / 1e6, r.lost, at);
            CHECK(mid_ms > 0 || r.hole <= usz, "%.0f MHz: %.0f missing in the %.0f kept, a pause in a round", f / 1e6, r.hole, r.whole);
            mids += !(mid_ms > 0);
            mid_ms = hold - 2 * (late > 4 * one ? late : 4 * one) - 3 * one;
            if (mid_ms > 0) {
                r = run(f, at + 2, ppm, start, late > 4 * one ? late : 4 * one, 0, 0, 1000, 1);
                CHECK(!r.lost && !r.seen, "%.0f MHz: a pause in a round that the reserve bridges (%.0f ms) at %.1f s: a gap at %.0f", f / 1e6, hold, at, r.seen);
            }
            mid_ms = 0;
            /* a hole that no pause made, late in a long capture */
            hole_at = 5 + rand() % 60; hole_ms = 4.5 * one + 3 + rand() % 30;
            r = run(f, hole_at + 1, ppm, start, late, 0, 0, 1000, 1);
            CHECK(r.seen > 0, "%.0f MHz: a hole of %.0f ms after %.0f s, not seen", f / 1e6, hole_ms, hole_at);
            CHECK(r.hole <= tiny, "%.0f MHz: %.0f missing in the %.0f kept before a hole", f / 1e6, r.hole, r.whole);
            hole_ms = 0;
            /* it only sends late for a moment */
            hold_at = 2 + rand() % 10; hold_ms = 20 + rand() % 60;
            r = run(f, hold_at + 2, ppm, start, late, 0, 0, 1000, 1);
            CHECK(r.lost || !r.seen || hold < hold_ms + 3 * one, "%.0f MHz: %.0f ms late for 0.1 s at %.0f s: a gap at %.0f", f / 1e6, hold_ms, hold_at, r.seen);
            hold_ms = 0;
            /* an analyzer whose clock is 0.8 % off */
            r = run(f, 16, rand() % 2 ? 8000 : -8000, start, late, 0, 0, 1000, 1);
            CHECK(!r.lost && !r.seen, "%.0f MHz, clock 0.8 %% off: a gap at %.0f", f / 1e6, r.seen);
            /* the same just before the end of the capture */
            r = run(f, at + 0.001, ppm, start, late, at - 0.02, pause, 1000, 1);
            CHECK(!r.lost || r.seen > 0, "%.0f MHz: %.0f lost at the end (%.1f s), not seen", f / 1e6, r.lost, at);
            /* when all transfers are full at the first look, a start later than SLOGIC_LATE_S can not be
             * told from a loss: a slow scope is tried with a quick start only */
            if (start > 9) start = 9;
            /* fast enough, but only just: a full queue now and then is no loss */
            r = run(f, 0.5 + rand() % 8, ppm, start, late, 0, 0, 1.2, 1);
            CHECK(r.lost || !r.seen, "%.0f MHz, slow but whole: a gap at %.0f", f / 1e6, r.seen);
            /* always too slow: the queue is never empty */
            double speed = 0.2 + 0.7 * rand() / RAND_MAX;
            r = run(f, 2 + 3 / (1 - speed), ppm, start, late, 0, 0, speed, 1);
            CHECK(r.seen > 0, "%.0f MHz read at %.2f: %.0f lost, not seen", f / 1e6, speed, r.lost);
            CHECK(r.hole <= small, "%.0f MHz read at %.2f: %.0f missing in the %.0f kept", f / 1e6, speed, r.hole, r.whole);
            /* the same with a short capture: watched long enough all the same */
            speed = 0.2 + 0.4 * rand() / RAND_MAX;
            r = run(f, 0.002 + (rand() % 100) / 1000.0, ppm, 1, late, 0, 0, speed, 1);
            CHECK(r.full <= small || r.seen > 0, "%.0f MHz read at %.2f, short: %.0f lost, not seen", f / 1e6, speed, r.full);
            /* a pause right at the start, longer than the transfers can bridge */
            r = run(f, 0.5, ppm, 1, late, 0.0005, hold + 10 + 4 * one + rand() % 120, 1000, 1);
            CHECK(r.seen > 0 && r.hole <= small, "%.0f MHz: %.0f lost at the start, not seen", f / 1e6, r.lost);
            /* a very busy scope: it looks a few times a second only */
            r = run(f, 0.002 + (rand() % 100) / 1000.0, ppm, 1, 300 + rand() % 500, 0, 0, 1000, 1);
            CHECK(r.full <= small + usz + 0.015 * f || r.seen > 0, "%.0f MHz, few looks: %.0f lost, not seen", f / 1e6, r.full);
            /* the cable itself is too slow, from the first sample on */
            speed = 0.05 + 0.75 * rand() / RAND_MAX;
            r = run(f, 0.002 + (rand() % 1000) / 1000.0, ppm, 1, late, 0, 0, 1000, speed);
            CHECK(r.seen > 0, "%.0f MHz, cable at %.2f: %.0f lost, not seen", f / 1e6, speed, r.full);
            CHECK(r.hole <= small, "%.0f MHz, cable at %.2f: %.0f missing in the %.0f kept", f / 1e6, speed, r.hole, r.whole);
        }
}

int main(int argc, char **argv)
{
    srand(1);
    rates();
    keep();
    gaps(argc > 1 ? atoi(argv[1]) : 300);
    CHECK(mids > 100, "only %ld pauses in a round", mids);
    CHECK(!slogic_hint(SLOGIC_PID) && !slogic_hint(SLOGIC_PID_OLD), "the analyzers need no hint");
    CHECK(strstr(slogic_hint(SLOGIC_PID_UPDATE), "update") && strstr(slogic_hint(SLOGIC_PID_16U3), "not supported") &&
          strstr(slogic_hint(0x1234), "blue"), "hints");
    printf("SLogic protocol: %ld checks, %ld wrong\n", checks, wrong);
    return wrong != 0;
}
