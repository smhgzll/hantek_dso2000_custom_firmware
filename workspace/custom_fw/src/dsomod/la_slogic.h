/* la_slogic.h - the Sipeed SLogic8 U2 (Combo 8) logic analyzer's protocol,
 * the parts that need no USB: the rates, the start command, the samples kept
 * at rates below 1 MHz, and the check for samples that never came. la.c
 * talks to the device with them; tests/la/slogic_test.c checks them on a PC.
 *
 * EXPERIMENTAL. One user has a real one running (0.20.0, up to 2 MHz). What
 * is here are facts about the device as Sipeed documents them
 * (slogic-protocol.md in its SLogic repository); the code is our own.
 *
 * The device (USB 359f:3000, with older firmware 359f:0300):
 *   1. It needs no firmware from the host. Its button switches between
 *      several devices in one; as the logic analyzer its light is blue.
 *   2. Start: vendor request 0xB1 with 4 bytes: the rate in MHz (16 bits,
 *      low byte first), the number of channels, a test pattern (0: none).
 *   3. The samples come on bulk endpoint 0x81, without any header. With 8
 *      channels a byte is a sample, bit 0 = D0, as from an FX2.
 *   4. There is no stop that can be relied on: the endpoint is read empty.
 *   5. A host that reads too slowly loses samples, and nothing in the
 *      stream says so. slogic_gap_* compares the samples with the clock.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef LA_SLOGIC_H
#define LA_SLOGIC_H

#include <stddef.h>
#include <stdint.h>

#define SLOGIC_VID          0x359f
#define SLOGIC_PID          0x3000
#define SLOGIC_PID_OLD      0x0300          /* the same protocol, older firmware */
#define SLOGIC_PID_UPDATE   0x30f0          /* waits for a firmware update */
#define SLOGIC_PID_16U3     0x3031          /* other models: another protocol */
#define SLOGIC_PID_32U3     0x3032
#define SLOGIC_EP_DATA      0x81
#define SLOGIC_CMD_START    0xb1
#define SLOGIC_MIN_HZ       1000000u

/* what the device can do with 8 channels, MHz */
static const uint8_t slogic_mhz[] = { 1, 2, 4, 5, 8, 10, 16, 20, 32, 40 };

/* The highest rate that is not above want. *wire: the rate the device is set
 * to, *div: one sample of that many is kept (below 1 MHz). 0: not possible */
static inline uint32_t slogic_rate(uint32_t want, uint32_t *wire, unsigned *div)
{
    *wire = SLOGIC_MIN_HZ;
    *div = 1;
    if (!want) return 0;
    if (want < SLOGIC_MIN_HZ) {
        unsigned d = (SLOGIC_MIN_HZ + want - 1) / want;
        while (SLOGIC_MIN_HZ % d) d++;               /* a whole number of Hz */
        *div = d;
        return SLOGIC_MIN_HZ / d;
    }
    for (size_t i = 0; i < sizeof slogic_mhz; i++)
        if (slogic_mhz[i] * 1000000u <= want) *wire = slogic_mhz[i] * 1000000u;
    return *wire;
}

static inline int slogic_rate_fits(uint32_t rate)
{
    uint32_t w;
    unsigned d;
    return rate && slogic_rate(rate, &w, &d) == rate;
}

static inline void slogic_start_cmd(uint32_t wire, uint8_t cmd[4])
{
    unsigned mhz = wire / 1000000u;
    cmd[0] = (uint8_t)mhz;
    cmd[1] = (uint8_t)(mhz >> 8);
    cmd[2] = 8;                                      /* channels */
    cmd[3] = 0;                                      /* the inputs, no test pattern */
}

/* keep the first sample of every div; *skip (0 at the start) carries on from
 * one transfer to the next. out may be in */
static inline size_t slogic_keep(unsigned div, unsigned *skip, const uint8_t *in, size_t len, uint8_t *out)
{
    size_t i = *skip, k = 0;
    for (; i < len; i += div) out[k++] = in[i];
    *skip = (unsigned)(i - len);
    return k;
}

/* Were samples lost? The analyzer does not say so, but samples are a clock:
 * "behind" is what should have come since the start less what came. It is the
 * start's own delay plus what is still on its way; lost samples stay lost, so
 * they keep it up for good. The time must be that of the last transfer taken
 * (then behind can not be less than the start's delay, however long the
 * program works on a round). The least value ever seen is taken for the
 * start's delay: SLOGIC_START_S at most, or SLOGIC_LATE_S when all transfers
 * were full at the first look already, because then some samples may have
 * found no room. Up to "waiting" samples may lie in finished transfers that
 * the program has not read yet (a scope that is always late never empties
 * that queue): they are not lost, so they are taken off before the
 * comparison.
 * The two clocks differ, so the least value may creep up by 1 % of the time;
 * every look at which nothing waits brings it back to what it really is. (Up
 * to 0.20.0 the 1 % were counted from the start: after 16 s a hole of 0.19 s
 * went unseen.)
 * The least of the last four values counts, and more than three transfers for
 * SLOGIC_SURE_S is a gap (what a slow moment of the cable holds up in the
 * analyzer's own memory comes later; what is lost does not). A scope that is
 * too slow from the first sample on shows it only as time goes by: watch for
 * SLOGIC_WATCH_S at least, and trust nothing before SLOGIC_TRUST_S after the
 * first look. */
#define SLOGIC_START_S 0.15
#define SLOGIC_LATE_S  0.01
#define SLOGIC_WATCH_S 0.25
#define SLOGIC_TRUST_S 0.1
#define SLOGIC_CREEP   0.01
#define SLOGIC_SURE_S  0.15
typedef struct { double first, at, since, least, much, last[4]; unsigned n; } slogic_gap_t;
enum { SLG_WHOLE, SLG_FINE, SLG_OPEN, SLG_GAP };

/* after a round that took all transfers, some of them may be full again: what
 * came during the round at most (they were handed in again only then) */
static inline double slogic_waiting(double round_s, double rate, double transfer, int transfers)
{
    double w = round_s * rate + transfer;
    return w < transfer * transfers ? w : transfer * transfers;
}

/* samples missing by the last "looks" (1 to 4) looks; 0: no more behind than
 * is normal. Two are enough for SLG_OPEN when there is no time for more: a
 * very busy scope looks a few times a second only */
static inline double slogic_missing(const slogic_gap_t *g, unsigned looks)
{
    double low = 0;
    if (looks > g->n) looks = g->n;
    for (unsigned i = 0; i < looks; i++) {
        double v = g->last[(g->n - 1 - i) % 4];
        if (!i || v < low) low = v;
    }
    return looks && low - g->least > g->much ? low - g->least : 0;
}

/* SLG_WHOLE: nothing at all points to a loss, what was read is whole;
 * SLG_FINE: no more behind than is normal; SLG_OPEN: it could be a gap, the
 * next looks will tell; SLG_GAP: at least *miss samples are missing */
static inline int slogic_gap(slogic_gap_t *g, double secs, double rate, double came, double waiting,
                             double transfer, double *miss)
{
    double due = secs * rate, behind = due - came;
    g->much = 3 * transfer;
    if (!g->n) g->first = secs, g->least = (waiting > 0 ? SLOGIC_LATE_S : SLOGIC_START_S) * rate;
    else g->least += SLOGIC_CREEP * rate * (secs - g->at);
    g->at = secs;
    if (behind < g->least) g->least = behind;
    g->last[g->n++ % 4] = behind - waiting;
    if (behind - g->least <= g->much) {
        g->since = secs;
        return behind - g->least < 1.5 * transfer && secs - g->first >= SLOGIC_TRUST_S ? SLG_WHOLE : SLG_FINE;
    }
    if (g->n < 4 || secs - g->since < SLOGIC_SURE_S) return SLG_OPEN;
    *miss = slogic_missing(g, 4);
    return *miss > 0 ? SLG_GAP : SLG_OPEN;
}

/* Were all transfers full when the program came back to them? Then the next
 * samples found no room: a hole follows, however short it is. behind: what
 * should have come less what was taken, the most of a round. It is looked at
 * when the round begins and again at every transfer, before that one counts
 * as taken: the program can stand still in the midst of a round as well */
static inline int slogic_full(const slogic_gap_t *g, double behind, double rate, double transfer, int transfers)
{
    double least = g->n ? g->least : SLOGIC_LATE_S * rate;
    return behind - least >= transfer * (transfers - 1);
}

/* a Sipeed device that is not the logic analyzer: what to do about it (the
 * lanes' line in the wave area has room for 68 characters) */
static inline const char *slogic_hint(uint16_t pid)
{
    switch (pid) {
    case SLOGIC_PID: case SLOGIC_PID_OLD: return NULL;
    case SLOGIC_PID_UPDATE: return "The SLogic waits for an update: take it out and put it in again";
    case SLOGIC_PID_16U3: case SLOGIC_PID_32U3: return "This SLogic model is not supported, only the SLogic8 U2 (Combo 8)";
    }
    return "If this is an SLogic8 U2, press its button until its light is blue";
}

#endif
