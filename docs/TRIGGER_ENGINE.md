# Independent, alternate and software trigger; holdoff: analysis and plan

This page answers a request for an independent trigger for each channel, an alternate trigger, a
software trigger engine, a check of the trigger holdoff and averaging for each channel. It says
what the scope does now, what was built on it, what cannot be built, and what is still to be
measured. [TRIGGER.md](TRIGGER.md) lists the trigger types and registers; this page builds on it.

What the marks mean: **(code)** read from phoenix 20250418's code, **(measured)** on the owner's
DSO2D15, **(simulated)** on made-up records on a PC, **(inferred)** not checked.

## Status

| Part | State |
|---|---|
| Analysis of the data path, trigger, holdoff and sweep | done (code), below |
| Software trigger engine: crossings with hysteresis, slope, glitch and noise rejection, between the samples | built, tested on a PC (`strig.h`, `make test-trig`) |
| Independent alignment of the channel that is not the source (Trigger → Edge → Align) | built, tested on a PC and on the owner's DSO2D15 (measured, [below](#on-the-real-scope)) |
| Average aligned for each channel | built; measured on the DSO2D15 |
| Delays between the channels while it is on | the moved trace's edges put back where they are as captured; measured the same as Hardware; none with Average |
| Holdoff | **phoenix's count wraps round past 147.6 ms** (measured); dsomod writes the right one, measured up to 5 s ([below](#holdoff)) |
| A band as wide as the noise on the source's edge (Trigger → Sensitivity → Auto) | built, tested on a PC and on the DSO2D15 ([below](#sensitivity-auto)) |
| Software holdoff, a Software mode for all channels | the engine has the parts (`st_hold`); not offered: the hardware holdoff works now |
| Alternate trigger | not built; to be tried on the scope first ([below](#alternate-trigger)) |

## How a capture becomes a trace

All of it runs in phoenix (code):

1. **The FPGA** samples both channels into its memory, one record for each channel at the same
   sample clock, and compares the trigger source with the level and its band (write registers
   0x13 to 0x16; the other trigger settings: [TRIGGER.md](TRIGGER.md#phoenixs-trigger-types)).
   It stops the record a set time after the trigger. There is one trigger comparator for the
   chosen source; the two frequency counters count each channel at its own level.
2. **phoenix's acquisition thread** (`acq_thread_main` → `acq_build_display_frame` →
   `acq_state_machine_step`) arms the FPGA, waits for it and reads the records into a frame.
   With fewer than 800 samples on the screen it replaces each channel's record by points between
   the samples (`anolis_wave_data_interpolate`, parameters at 0x98dcac for the channels and
   0x98dcc8 for the 8 samples around the trigger, R 0x00). It does that for the channels in their
   order, CH1 first, those that are on.
3. The thread then calls 0xb82b0 (dsomod's `pmeas.c` counts and checks the frame there) and
   `meas_compute_channel` for each channel on its window. A channel's trace is a libanolis wave:
   +4 the samples, +8 the record's length, +0x20 the first sample of the window (double), +0x28
   its length (double).
4. **The GUI thread** gives each channel's trace to the plot as a segment
   (`anolis_mult_frame_wave_data_add`, `anolis_wave_plot_set_wave_data`: the samples, the one at
   the left edge, how many across) and draws them (dsomod's renderer: `pwave.c`, `pui.c`).

Sweep, acquisition, trigger and refresh are separate there: the sweep (Auto, Normal; register
0x2c bit 0) decides whether the FPGA may capture without a trigger; the acquisition is phoenix's
state machine; the trigger is the FPGA's comparator; the refresh is the GUI thread drawing
whatever frame is newest.

dsomod's hooks on this path: `palign.c` (the drawing between the samples, Average, the independent
trigger), `pmeas.c` (0xb82b0 and the measurements), `ptrig.c` (the level's band, a timer), `pauto.c`
(Auto), `pwave.c` (drawing).

Places in phoenix's memory used here (code): trigger type 0x98cbd0, source 0x98cbd8 (u16), the
edge level of each source 0x98cbdc + 4 × source, the edge slope 0x98cbec (u16: 0 rising, 1 falling,
2 either), the sweep 0x98cbd4, the horizontal position 0x98c820 (int64, ps; the time from the
trigger to the screen's centre), the acquisition type 0x98d154 (0 normal, 1 average, 2 peak
detect, 3 high resolution), zoom 0x98c9d0, a channel's on flag 0x98c9d8 + 32 × channel, the copy of
what was written to each FPGA register 0x9bffac + 2 × register.

## The hardware trigger

One source at a time (code). The FPGA places the trigger at a whole sample; dsomod finds the
crossing between the samples and moves the trace by the fraction
([TRIGGER.md](TRIGGER.md#between-the-samples-dsomod), measured: 0.01 ns rms at 50 MHz). phoenix
keeps an edge level for each source, also for the one that is not chosen, and writes both channels'
levels and bands into the FPGA: what a second trigger in software needs is there.

## Holdoff

**In the code**: `trig_set_holdoff` (0x460ac) keeps the holdoff as a 64-bit number of
picoseconds. 0xbdbfc turns it into counts of the FPGA's holdoff clock less one and writes them to
W 0x0a, 32 bits (phoenix's copy has them at W 0x0a and 0x0b). The clock is the constant that
0xc32ac returns, 125 MHz. 0xbdbfc multiplies the picoseconds by the clock **as 64-bit integers**
and only then divides by 10^12: past 2^64 / 125 000 000 ps = **147.6 ms** the product wraps round.
The menu offers 16 ns to 10 s. The same function writes it again whenever phoenix sets the trigger
up again (0x4799c). The value is one for all trigger types.

**Measured** (2026-12-18, DSO2D15; CH1 10 MHz, edge trigger on CH1, 50 ns/div; the register read
back from phoenix's copy at 0x9bffac + 2 × register; captures a second from
`/tmp/dsomod-align.stats`, which counts the trigger's points of each capture):

| Holdoff | phoenix writes | that is | Normal, captures a second | dsomod writes | Normal, captures a second |
|---|---|---|---|---|---|
| 20 ns | 1 | 16 ns | 15.5 to 16.5 | 1 | 17.5 |
| 1 ms | 124 999 | 1 ms | 8.5 to 8.7 | 124 999 | 8.9 |
| 50 ms | 6 249 999 | 50 ms | 8.6 | | |
| 100 ms | 12 499 999 | 100 ms | 7.2 | 12 499 999 | 7.4 |
| 140 ms | 17 499 999 | 140 ms | 6.9 | | |
| 150 ms | 303 254 | **2.4 ms** | 8.7 | | |
| 200 ms | 6 553 254 | **52 ms** | 8.6 | | |
| 1 s | 14 319 534 | **115 ms** | 6.5 | 124 999 999 | **1.0** |
| 5 s | 16 257 444 | **130 ms** | 6.6 | 624 999 999 | **0.22** |

The values phoenix wrote are exactly those of the wrapped product (`make test-trig` works them out
the same way). So the reports that holdoff does nothing are right for any holdoff past 147.6 ms:
there it is a short one that changes with the setting, not the one set. Below that it works; from
100 ms on it sets the rate. At 1 ms and 50 ms the rate is lower than at 20 ns but not set by the
holdoff; phoenix's own cycle, a capture that ends later waiting for its next look (inferred).

**Fix** (dsomod, `ptrig.c`, `thold.h`): 0xbdbfc jumps to dsomod's count, which divides first. It is
the same as phoenix's below 147.6 ms and right up to 34.36 s (2^32 counts); tested on a PC against a
long division from 8 ns to 34 s. It acts only when the function's 21 code words and the 125 MHz
clock are phoenix 20250418's; otherwise, or with `HOLDOFF_FIX=0` in `/etc/dsomod/dsomod.conf`,
phoenix's own count stays. The hook report says `holdoff`. At its start it writes the holdoff that
is set once more.

**Auto**: with 1 s (dsomod's count) Auto still made 11.2 frames a second: Auto captures without a
trigger when none comes for a while, and the holdoff keeps the trigger out. A long holdoff needs
Normal (measured; that is what Auto is for).

A holdoff in software cannot make the FPGA wait: it can only leave frames off the screen, and the
trigger is still the first edge after each arm. That is a limit on the refresh, not a holdoff of
the acquisition, and it will be called so. `st_hold` in `strig.h` is that limit; it is not in a menu.

## Jitter, wrong triggers and traces that jump by half a period

Causes found so far (measured unless marked):

- the FPGA's whole-sample trigger: fixed by `palign.c` (0.43 ns → 0.01 ns rms);
- the scope's own sample clock moves by about ±0.26 ns at 1.48 MHz
  ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#what-the-hardware-does)); nothing in software can take it out;
- a band narrower than the noise: noise on a falling edge crosses the level upwards, and the trace
  jumps by half a period. phoenix's band at 100 mV/div counted a 1 kHz sine as 1027 Hz; dsomod's
  Sensitivity and the wider band for large signals
  ([TRIGGER.md](TRIGGER.md#sensitivity));
- a band wider than a fast wave's swing: no trigger, Auto captures anyway, at any phase (180 MHz);
- a level through a second hump of the wave: two places a period, every other capture half a period
  off (100 and 50 MHz on 2026-12-18); dsomod's Auto puts the level clear of it
  ([TRIGGER.md](TRIGGER.md#auto-with-two-signals-dsomod));
- slope Either on a symmetric wave: half a period by design.

The software trigger shows the band's part in numbers (simulated, slow waves of 30 codes, 81
periods): with a band of 2 codes, noise of 1.5 codes rms made 153 crossings too many; with the band
made from the noise, none. A falling straight line through the samples around a "rising" crossing
also marks it as noise on the other slope.

**Measured on the real scope** (2026-12-18, DSO2D15, Align Hardware: phoenix's own). `ALIGN_STATS`
counts, for each frame, which way the trigger's source goes through the level where the trigger is
on the screen (`slope=up,down,neither`; the mean of n / 100 points, 4 to 64, before and after it).
With Rising, "down" is a capture half a period off. CH2: the scope's generator, a 3 Vpp sine at
500 mV/div, with about ±15 codes (±0.3 V) of the 10 MHz on CH1 coupled into it (a Si5351 square with
ringing; seen on CH2 with the generator off); trigger CH2, Rising, 0 V; counts for 5 s each:

| Sine, time base | Sensitivity (band) | up | down | neither |
|---|---|---|---|---|
| 7 MHz, 50 ns/div | Normal (15 codes) | 96 to 102 | 0 | 0 to 1 |
| 1 MHz, 200 ns/div | Normal | 79 to 82 | 0 | 4 to 5 |
| 100 kHz, 2 µs/div | Normal | 47 to 56 | 1 to 3 | 3 to 8 |
| 1 kHz, 200 µs/div, Auto | Normal (15) | 14 to 24 | 10 to 21 | 44 to 46 |
| 1 kHz, Auto | High (8) | 15 to 17 | 13 to 23 | 41 to 49 |
| 1 kHz, Auto | Noise Rej. (30) | 29 to 36 | 0 to 3 | 45 to 50 |
| 1 kHz, Normal sweep | Normal | 8 to 20 | 26 to 32 | 45 to 47 |
| 1 kHz, Normal sweep | Noise Rej. | 30 | 0 | 56 to 70 |

So the half-period jumps are there, on a slow sine with a band narrower than what is on it: in the
Normal sweep too (not Auto's frames without a trigger), and four screenshots of four showed the
1 kHz sine falling at the trigger with Normal and rising with Noise Rej. A band twice phoenix's took
them out. "neither" is the trigger moving within the noise (jitter: the sine needs about ±30 µs to
cross ±0.3 V at 1 kHz), not a half period. Fast edges (7 MHz is 7000 times as steep) are not
touched.

### Sensitivity Auto

A band twice phoenix's for every signal costs small signals their trigger, so Trigger → Sensitivity →
**Auto** widens the source's band only as far as its edge needs ([TRIGGER.md](TRIGGER.md#auto)):
from the frames (`tl_back` in `tlevel.h`: how far the wave comes back across the level on its way
past it) and from the trigger's own results (`tl_noisy`: captures on the other slope, a counter above
the frames' frequency), since the frames cannot show what the FPGA sees between their samples.

**Simulated** (`make test-trig`): an FPGA model compares every sample with the band; the frames get
one of 800 samples, or the least and most of each 800 as phoenix's slow time bases have them.

| Signal | Asked for (from the frames) | Band | Triggers on the other slope |
|---|---|---|---|
| Sine of 75 codes with steps of 15 on it, rising or falling, 40 periods | 30 to 33 codes | 47 to 51 | 0 of 40; with 15 codes about 4570 of 9200 |
| The same, slower steps of 12 | 24 | 38 | 0 of 40 |
| Noise of 4 codes rms | 16 | 26 | 1 of 41; with 7 codes 1024 of 2101 |
| Steps in step with the frames (they show 3 codes) | 3 | 15 → 22 → 33 from the captures (6 of 15 off in the first second) | 0 in the last 3 s |
| Sine of 75 codes, steps in step | | 15 → 22 → 33 from the counter (2172 for 10 periods) | the counter 10 |
| Sine of 22 codes with steps of 15 | 23 | 17 (0.8 of its height) | 7368 of 14730 |
| The same, steps in step | | 15 → 22 → 29 from the counter (8009 for 10 periods) | the counter 172 |

A signal whose noise is nearly as large as itself is beyond any band that still lets it trigger;
there the counter and the trace stay wrong (the last two rows).

**On the real scope** (2026-12-18, DSO2D15; CH2 the scope's generator at 500 mV/div with ±0.3 V of
CH1's 10 MHz square on it, trigger CH2, Rising, 0 V, Align Hardware):

| Signal | Normal | Auto |
|---|---|---|
| 1 kHz, 3 Vpp, 200 µs/div, Auto sweep | 10 to 16 of 21 to 27 captures in 5 s down | 15 → 22 → 33 codes in about 15 s, then none down for 20 to 35 s; later 49 codes, FREQ 1.000 kHz |
| 1 kHz, 1 Vpp | FREQ 135 to 207 kHz | 27 to 28 codes, FREQ 1.000 to 1.011 kHz, also in the Normal sweep |
| 100 kHz, 2 µs/div, Normal sweep | | 33 codes, none down, FREQ 100 kHz |
| 7 MHz, 50 ns/div | | phoenix's band, all up, FREQ 7.000 MHz |
| CH1's 10 MHz square as the source at 1 µs/div | | asked for 0: phoenix's band |
| the same at 20 µs/div and 50 ns/div | | folded or fast: not looked at |

The channel that is **not** the source: its counter compares with a band of its own, which only
the counter uses. A slow sine there counted 66 to 138 kHz at a fast time base and 495 to 522 kHz at
200 µs/div (`:MEASure:CHANnel2:FREQ?`; the box and `ITEM? FREQuency`, which do not trust such a
counter, said 998 Hz). Since 2026-12-18 Auto widens that band too (`tl_count`): on the DSO2D15 33 to
37 codes in about 10 s, then 1000 to 1005 Hz each second; 7 MHz and 100 kHz on CH2 kept counting
right. Simulated, the same sines as above as the other channel (10 periods a second):

| Signal | from the frames | counter, with 15 codes | band | counter after |
|---|---|---|---|---|
| 75 codes, steps of 15 in step with the frames | 4 | 2176 | 15 → 22 → 33 | 10 |
| 75 codes, slower steps of 15 | 32 | 156 | 15 → 50 | 10 |
| 22 codes, steps of 15 in step | 5 | 8580 (band 14) | 14 → 21 → 29 (its most) | 178 |
| 75 codes, clean | 2 | 10 | 15 | 10 |

With 10 MHz on CH1 at 200 µs/div, the note "Not the real wave" was on 3 of 4 screenshots: it is
right, but it comes and goes.

## Independent trigger (software, for each channel)

**Trigger → Edge → Align**: Hardware (the default: phoenix's way) or Independent.
`dsomod trig align hardware|independent` does the same; `ALIGN=` in `/etc/dsomod/trigger.conf`
keeps it, read once a second. Choosing it shows "Independent: the time between channels is not
real".

For two signals that are not in step (for example CH1 10 MHz and CH2 7 MHz) the hardware holds the
source still. The other channel is placed in software, from the same capture:

- where the trigger is: the source's crossing next to the trigger's 8 samples (R 0x00), which are in
  the source's record; when they are not (Auto without a trigger, a position past the screen) the
  screen's centre less the horizontal position; a place off the screen: the screen's centre (see
  [where the trigger is](#where-the-trigger-is-in-the-record));
- in each frame that channel's samples are searched for its own crossing (`strig.h`): the level and
  band phoenix has in the FPGA for that channel (W 0x13 / 0x15), the slope set, the middle of the
  signal when that level misses it, a band of at least 6 times its noise, nearest to the trigger,
  within 4096 samples;
- with points between the samples (fewer than 800 samples on the screen) the channel is drawn from
  that crossing, to 1/400 of a sample (`palign.c`);
- otherwise its segments start that many samples later on the screen for that drawing only
  (`pwave.c`); their samples are not touched. Only the samples that hold the capture are searched
  and drawn: those on the screen and as many to each side as before its left edge (on a DSO2D15 at
  200 µs/div 75 + 3850 + 75 = 4000 of 4064; the rest of the buffer is 0, drawn as a flat line at 0 V
  when the channel was moved to the right, before 2026-12-18);
- with Average each of its records is moved to its own crossing before it is added
  (`al_move` in `palign.h`), so that two signals that are not in step do not average to a flat
  line.

The records in the memory are not changed: Segments, saved records, the web page and SCPI have them
as captured. The source channel is drawn as before.

Which record is whose: phoenix draws the trigger's 8 samples first and then the channels that are
on, CH1 first; dsomod counts them from there and from the frame's end, and past the last channel
the count goes round (a capture drawn again while Normal waits or the scope is stopped has no end
that dsomod sees). Not by the time between them: on a DSO2D15 phoenix's thread waited more than
15 ms between the two channels about once in 600 frames. A record that holds the trigger's 8 samples
next to the trigger is the source's and is never moved, whatever the count says (on a DSO2D15 they
were in the source's record in each of 120 captures and in none of the other channel's). Not the
other way round: in a frame that Auto makes without a trigger they are the last trigger's, in
neither record; and with Average or High Res the records are not one capture's samples.

### Where the trigger is in the record

Measured on the DSO2D15 at 50 ns/div (500 MSa/s, points between the samples): the record's buffer
has 4064 samples, of which only the first 864 hold the capture (the rest was 0); the screen shows
224 to 640 of them at every horizontal position, and the trigger is at 432 less the position. phoenix
reads 864 samples (0x360) when the screen shows fewer than 800, else those on the screen and 64, and
draws from their middle (`acq_state_machine_step` 0x5b574, `acq_rewindow_stopped_frame` 0x587cc);
dsomod works their number out from phoenix's own drawing block: twice where the drawing starts plus
the samples it uses (`valid=` in `ALIGN_STATS`, 864 here). When the position is not a multiple of
8 ns the trigger is 1 to 3 samples further (the position's part of 8 ns: 2 ns 1 sample, 6 ns 3,
100 ns 2, 200 ns 0, −150 ns −3, steady in every capture); phoenix's marker and its drawing of the
source show it there. Past about ±420 ns (the trigger off the screen) phoenix moves the FPGA's start
instead: the window stays, and the trigger's samples are not in the record at all. The other
channel's crossing is placed at the source's in the same capture, so it follows all of these; off the
screen, at the screen's centre.

**Measurements.** Those of one channel use its window as before. The delays between the channels
(FRR, FFF, FRF, FFR and the four to the last edge) are worked out from the traces. Where a trace was
drawn from another place, its edges are put back by exactly that move (`mx_move` in `mexact.h`): of
a steady wave the first edge within a period of the screen's start and the last within a period of
its end. phoenix's rule (first edge to first edge; for one frequency the nearest) then picks the edge
it would pick on the trace as captured, so they give the real time between the channels and the same
reading as Hardware. With Average there is no single move, and they have no value: the screen's box
shows none, and the web page and `#MEAS` none either (before 2026-12-18 `#MEAS` gave 0 for any item
phoenix had not worked out for that frame; it now passes on only those whose bit phoenix set).

Measured (CH1 10 MHz, CH2 7 MHz, 30 readings each, 50 ns/div): FRR −58.8 to +56.5 ns with Hardware,
−58.9 to +56.4 with Independent; FFF −22.9 to +91.7 and −23.0 to +91.9. Adding the move to the delay
instead (the first build) gave the right time but another edge: −30 to +85. Simulated (`make
test-meas`, 3000 readings of moved traces): all as on the trace as captured, apart from 26 that are a
whole period from it, where an edge is at the screen's border and the scan's hysteresis counts it on
one trace and not on the other; Hardware's own reading jumps there from frame to frame too.

One signal on both channels (measured, 10 MHz from a Si5351 on both probes, the edges 10.4 ns
apart on the scope, most of it from where the probes were connected ([below](#on-the-real-scope));
30 readings, two runs each): FRR −10.36 and −10.39 ns with Hardware, −10.35 and −10.36 with Independent (sd 0.04 to
0.07 ns); FFF −10.38 and −10.41 / −10.39. With Average 16 and Hardware FRR −10.32; with Average and
Independent no value, as above.

**It is not used** with peak detect (its points are pairs), with zoom (on the screen), with another
trigger type than Edge, a source other than CH1 or CH2, or while phoenix runs a task of its own
(Auto Set, calibration).

**Checks it makes of itself**, every 5 s in `/tmp/dsomod-align.stats`: `align=`, `moved=` (frames
moved), `off=` (a move that would have run past the record's end: drawn as captured), `none=` (no
crossing), `view=` (moved on the screen, not found), `avg_moved=`, `veto=` (records the count took
for the other channel's that held the trigger's 8 samples, so were the source's and stayed where
they were: should stay 0), `trig=` (the source's 8 samples found in its record, not found: the
second counts in Auto without a trigger and past the screen), `avg_trig=` (the same in Average's
records, then the place and the records' length), `rec=` (the other channel's last: the screen's
first and last sample in the record, its length, where it was placed), `valid=` (the samples of the
last record that hold the capture), `slope=` (frames whose trigger source went up, down or neither
through the level at the trigger: [above](#jitter-wrong-triggers-and-traces-that-jump-by-half-a-period);
counted in both modes), and `geo=` / `vgeo=`: mean,
rms and largest distance, in 1/400 sample, from where the screen's geometry puts the trigger to where
its samples are (`geo=`), or the source's crossing on the screen (`vgeo=`). `geo=` measured 0, ±400,
±800 or ±1200 with rms 0: the position's part of 8 ns above. `drawn=ch1:n,mean,sd,least,most;ch2:...`:
where each channel's drawn points cross their middle on the slope set, nearest the trigger's place on
the screen, from it, in 1/100 point (with points between the samples; both modes): what the screen
shows, frame by frame, without a screenshot.

**Limits.**

- The time relation between the two channels on the screen is not real while it is on.
- The record has to reach the other channel's crossing next to the trigger: with points between the
  samples the drawing must stay within the samples that hold the capture (`off=`): at 50 ns/div up to
  216 samples (432 ns) to either side.
- A signal that is not periodic only stands still at its own crossing, as with a trigger.
- The crossing is as steady as the signal's noise allows: on a fast edge it moves by the noise of one
  sample divided by the steepness; on a slow edge by less, because a straight line through up to 64
  samples places it.
- Nothing on the screen shows the mode after the message, apart from the Align item in Trigger → Edge.
- With one frequency the delays use the nearest edge, as before; when the two channels' rule changes
  between "one frequency" and "two" with the number of edges on the screen, a reading may differ by a
  period from Hardware's, as Hardware's differs from frame to frame there.

**PC test** (`make test-trig`, simulated; CH1 the source, CH2 at any phase; noise 0.7 codes rms
unless said; how far CH2's crossing moves from capture to capture):

| CH1 | CH2 | samples a period | CH2 moves, samples rms | in codes rms |
|---|---|---|---|---|
| 100 Hz sine | 70 Hz sine | 1000 / 1429 | 3.1 (18.5 at most) | 0.48 |
| 1 kHz sine | 1.3 kHz sine | 1000 / 769 | 1.2 | 0.35 |
| 1 kHz square | 1.3 kHz triangle | 1000 / 769 | 2.6 | 0.48 |
| 10 MHz sine | 7 MHz sine | 25 / 35.7 | 0.12 | 0.72 |
| 10 MHz square | 7 MHz square | 25 / 35.7 | 0.017 | 0.91 |
| 10 MHz sine | 7 MHz sine | 50 / 71.4 | 0.20 | 0.62 |
| 1 MHz sine | 1 MHz sine | 100 / 100 | 0.26 | 0.57 |
| 1 MHz sine | 2 MHz pulse | 100 / 50 | 0.016 | 0.77 |
| 1 MHz triangle | 3 MHz sine | 100 / 33.3 | 0.12 | 0.78 |
| 1 MHz sine | 1.01 MHz sine, noise 2 | 100 / 99 | 0.30 | 0.66 |

"In codes" is the movement times the steepness of the edge: what the noise alone makes is about
the noise itself (0.76 codes here). A slow 70 Hz sine of 35 codes is 0.15 codes a sample steep, so
0.48 codes is 3 samples; at 100 kSa/s that is 30 µs, 0.2 % of its period.

### On the real scope

2026-12-18, the owner's DSO2D15, CH1 10 MHz and CH2 7 MHz from a Si5351 (square waves with ringing),
trigger CH1 rising at 0 V, Auto, 500 MSa/s. Where the rising edge crosses a row of the screen, from
screenshots (1 px is 1 ns at 50 ns/div), spread over the shots:

| Setting | shots | CH2, Independent | CH2, Hardware | CH1 (source), Independent / Hardware |
|---|---|---|---|---|
| 50 ns/div, position 0 | 12 / 12 | sd 0.09 px | sd 32.6 px | sd 0.27 / 0.14 px |
| the same, final build | 8 / 8 | sd 0.12 px | sd 29.5 px | sd 0.21 / 0.57 px |
| positions 6 ns, −50, 100, 200, −150 ns | 4 each | sd 0.05 to 0.13 px, 1.85 to 2.0 px from the marker at every position | | 2.4 to 3.3 px before the marker |
| 200 ns/div (points every so many samples) | 6 | sd 0.02 to 0.04 px | | |
| 1 µs/div | 6 | sd 0.05 to 0.06 px | | |
| Average 16, positions 0 and −150 ns | 4 each | sd 0.00 and 0.10 px, 1.95 px from the marker | | sd 0.42 px |
| Normal, holdoff 1 s | 4 | 400.84 to 401.11 px | | |
| Single (stopped, drawn again) | 3 | the same picture | | |

The source's own spread is phoenix's drawing of its ringing at the sample phase of each capture: the
same in both modes at other rows (sd 2.3 and 2.2 px at a row on the overshoot). `moved=` counted
every frame, `off=0`, `none=0`, `veto=0`; `trig=` found the trigger's samples in every capture with the
trigger on the screen, also while Normal waited and when stopped. At 1 µs/div the source's crossing
on the screen spread by 4.5 points rms (`vgeo=`): 10 MHz has 6.7 points a period there; at 10 µs/div
(25 MSa/s) 10 MHz is beyond what the samples can show.

**One signal on both channels** (10 MHz, the same Si5351 output on both probes; 8 shots each, CH2's
edge at its own row): with Hardware CH2 crossed at 390.22 px, sd 0.13, and CH1 at 396.67, sd 0.13;
with Independent CH2 at 400.90 px, sd 0.06, and CH1 at 396.61, sd 0.10. So Independent does not show
the same picture as Hardware here: CH2 is drawn from its own crossing at the trigger, so the real
10.4 ns between the two is not on the screen, as meant; the delays keep it (above). `veto=0`, `off=0`,
`none=0`, the trigger's samples found in all 76 captures.

**Other waves** (CH1: the Si5351's 10 MHz square; CH2: the scope's generator, 3 Vpp unless said,
500 mV/div, with about ±0.3 V of CH1's 10 MHz coupled into it; 6 or 8 shots each mode): CH2's edge
at its middle, sd

| CH2 | time base | Independent | Hardware |
|---|---|---|---|
| 7 MHz sine | 50 ns/div | 0.10 px (0.1 ns) | 24 px |
| 7 MHz sine, 1 Vpp | 50 ns/div | 0.50 px | 26 px |
| 2 MHz pulse, 20 % | 50 ns/div | 0.34 px | 54 px |
| 1 MHz triangle | 200 ns/div (1 px = 4 ns) | 0.83 px | 46 px |

Above and below the middle the sd was 0.5 to 1.8 px: the coupled steps sit on another part of the
sine in each capture. `moved=` (or `view=` at 200 ns/div) every capture, `off=0`, `none=0`. In
screenshots of a trace that is not in step (Hardware), the top and the bottom of the picture were
now and then from two frames (the framebuffer read while it was drawn), not a fault of the trace.

**Coupling to GND and back** (with the probes swapped, same signal). After CH2's coupling went to
GND and back to DC, the level phoenix keeps for CH2 (W 0x15) was above its signal. The middle of
the signal was then worked out over the whole buffer, its 0s included: the only "edge" left was
where the 0s start, 430 samples away, and half of CH2's trace was drawn from the 0s (its FREQ
`*****`, VMAX 11 V). Found and fixed the same day: only the samples that hold the capture are looked
at, and phoenix's own drawing (Align Hardware) is left as it was. After the fix GND and back five
times gave the right trace; the frames around the switch counted `none=` (GND: nothing to cross) or
`off=` (an edge too far) and were drawn as captured, then `moved=` every capture and `off=0` again,
also at positions −150 and +200 ns, 200 ns/div and with Average 16.

**10 ns/div** (the same 10 MHz on one pin, 8 shots each, 1 px is 0.2 ns): CH2's rising edge sd
0.46 px with Hardware and 0.00 px with Independent (all 8 at 399.75 px, 6.75 px before Hardware's:
drawn from its own crossing, without the real 1.2 ns); CH1 sd 0.05 / 0.04 px. `moved=` every capture,
`off=0`, `valid=864`. FRR +1.17 ns with Hardware, +1.22 with Independent (sd 0.17 / 0.10); FFF +1.23 /
+1.25.

**What is drawn, frame by frame** (`drawn=`, 100 to 104 frames in 5 s each; CH1 the 10 MHz square, CH2
a 7 MHz sine from the scope's generator with CH1's 10 MHz coupled into it; 50 ns/div, 1 point = 1 ns):

| Align | CH1 (source): sd, least to most | CH2: sd, least to most |
|---|---|---|
| Hardware | 0.03 points, −0.20 to −0.04 | 41 points, −69 to +68 (not in step) |
| Independent | 0.02 to 0.03 points, −0.22 to −0.04 | 0.46 to 0.74 points, −2.0 to +4.3 |

The source is drawn the same in both modes. In screenshots CH1's edge had seemed to move by 1 to 2 px
in 2 of 8 shots with Independent and never with Hardware: with Independent CH2's edge is drawn at the
same place, over CH1's, and hides its pixels on those rows. CH2's spread is the coupled 10 MHz on its
edge (±0.3 V on a sine that rises 66 mV a nanosecond there).

**A slow signal on the other channel** (CH1 the 10 MHz square, the source; CH2 the generator's sine,
3 Vpp at 500 mV/div):

| CH2 | time base | CH2's edge in the screenshots | |
|---|---|---|---|
| 1 kHz | 200 µs/div | at the centre, sd 0.29 px in 8 shots (1 px = 4 µs) | segments moved (`view=` 82 in 5 s) |
| 10 kHz | 20 µs/div | sd 0.60 px in 6 shots | `view=` 59 in 5 s |
| 1 kHz | 50 ns/div | no edge of its own in 600 ns: aligned on CH1's coupled steps | |

At 200 µs/div CH1's 10 MHz is folded (the note "Not the real wave" says so), so the source looks
different in each frame; the trigger still holds it, and CH2 stands still. Before the fix above, CH2
moved to the right ended in a flat line at 0 V where the capture's samples end; now it ends there.
With the trigger on CH2's 1 kHz instead (Hardware's own), the coupled ±0.3 V made it fire on either
slope with Normal's band (`slope=1,7,72`); with Sensitivity Auto (49 codes) none of 78 captures on the
other slope, its edge sd 1.4 px.

**Probes swapped** (the same 10 MHz on both): FRR +13.05 ns with Hardware and +13.02 with
Independent, FFF +12.97 / +12.98 (30 readings, sd 0.06), against −10.4 ns before the swap. So about
11.7 ns of it goes with the probes and their connections and 1.3 ns (CH2 later) with the channels at
these settings (CH1 2 V/div, CH2 5 V/div). Both probes (x10) then on the same pin: FRR +1.14 ns with
Hardware and +1.17 with Independent, FFF +1.25 (sd 0.07 to 0.09): the 11.7 ns were the two points
they had been on. Both channels at 2 V/div: FRR −0.29 ns, FFF +0.66; both at 5 V/div: −1.17 and
−0.09 (sd 0.4 to 0.6). So each channel is about 1 ns later at 5 V/div than at 2 V/div, and the two
channels at the same setting are within about 1 ns of each other.

Before the changes of this test the other channel was placed at the screen's geometry (up to 3
samples from the real trigger, 6 px at −150 ns) and not at all past ±2 µs (`off=`).

## Alternate trigger

A DSO5000P alternates the source from capture to capture and draws each channel from its own
captures. On this scope it is possible in principle (code): phoenix writes the source with 0xbdc7c
(W 0x1f), and both channels' levels stay in the FPGA. Needed: change the source between two captures
from the acquisition thread and draw each channel only from its own captures, holding the other's
last trace. Not known: whether the FPGA takes a new source between captures without other writes,
and what phoenix's menus, Auto Set and measurements do with a source that changes under them. It
halves each channel's refresh. It is tried on the real scope after the independent trigger works;
until then it is not offered.

## Software trigger engine

`strig.h` (no allocation, no copy, integers only where it runs on the scope: its ARM926 has no
floating point; also built on a PC):

- rising, falling or either edge;
- hysteresis: the signal has to go past the level by the band before the crossing, as the FPGA's
  comparator does;
- noise rejection: the band is at least 6 times the noise of the record (4 times was not enough: in
  the middle of the band 2 times the noise arms it and 2 times fires it), but not more than a third
  of the signal's height for that; a slow edge is placed by a straight line through up to 64 samples
  around it, and a crossing whose line goes the other way is not one;
- the noise: from the median of the second differences, within 0.1 code of the right value from 0.5
  to 4 codes rms (simulated);
- glitch rejection: the signal stays on each side of the level for a set number of samples (with 4:
  300 of 300 one- and two-sample glitches left out, every edge kept);
- the place between the samples by a straight line, or by the 8-sample sinc of `palign.h`;
- adaptive level: when the level misses the signal, its middle;
- the crossing nearest to a given place, so that a periodic signal is held at the same phase.

With noise of 3 codes rms on a wave of 30 codes (10 times the noise) 2 crossings too many were left in
81 periods; up to 2.25 codes, none.

**Straight line or sinc** (simulated, 60-code waves without noise; the error in 1/400 sample and, in
brackets, times the steepness in codes, where the samples' own rounding is 0.29):

| | samples a period | straight line | sinc |
|---|---|---|---|
| sine | 2.5 | 49.8 (18.5 codes) | 17.5 (6.5 codes) |
| sine | 3.3 | 25.8 (7.3) | 1.1 (0.32) |
| sine | 6.1 | 8.6 (1.3) | 1.9 (0.29) |
| sine | 13.3 | 4.8 (0.33) | 4.4 (0.31) |
| square | 13.3 | 16.4 (3.7) | 3.1 (0.70) |
| pulse 10 % | 13.3 | 20.7 (5.4) | 4.2 (1.1) |
| triangle | 333 | 138 (0.25) | 131 (0.24) |

The sinc is right to the rounding of the samples from 3.3 samples a period on; a straight line only
from about 13. Below 3 samples a period 8 samples are not enough for either. Its cost: 200 ns a
crossing on the PC against 74 ns for the line, and the record's extremes and noise 5 µs for 4096
samples; once a frame on the scope that is far below the 32 ms a frame takes now (inferred: about
30 times slower there). The independent trigger uses the sinc where the points are drawn between the
samples, the line where they are every so many samples.

## Averaging for each channel

phoenix averages the records of each channel (0x3d9b8); dsomod moves each record by the trigger's
fraction first. With the independent trigger the other channel's records are moved to its own
crossing next to the trigger before they are averaged; where the trigger is comes from the source's 8
samples in its record (measured at 50 ns/div: the averaged records are the first 864 samples, the
trigger at 432 less the position, the same place as in the drawing). Beyond the record's ends the moved record repeats its end
sample; that part is outside the screen as long as the record is longer than the screen. A record
without a crossing is averaged as captured. Persistence draws each frame as placed. Peak detect is
left as captured.

## Performance and revisions

A crossing search reads the samples from the place of the trigger to the nearest crossing, and the
extremes and noise of at most 8192 samples around it, once a frame for each channel; nothing is
allocated, and only Average copies a record (as it did). The hooks check phoenix's code words before
they act and step back otherwise, as all of dsomod's hooks do; the addresses are phoenix 20250418's.
Align Hardware is phoenix's behaviour, at once.

## Tests

On a PC (`make test-trig`, `tests/trig/strig_test.c`; `make test-align` for `al_move`): sine,
square, triangle and pulse at non-integer numbers of samples a period; small and noisy signals;
glitches; both slopes and Either; the place between the samples against the known one; two
channels at frequencies in step, at whole multiples, not in step and with a phase between them.

On the real scope, done 2026-12-18 ([results](#on-the-real-scope), [holdoff](#holdoff)): CH1 10 MHz
and CH2 7 MHz at 50 ns/div, 200 ns/div and 1 µs/div; horizontal positions from −4 µs to +4 µs;
Average 16; FRR and FFF in both modes; holdoff 20 ns to 5 s in Normal and Auto; Normal, Auto and
Single with Independent; one signal on both channels (the picture and the delays, Normal and Average,
50 ns/div and 10 ns/div); CH2's coupling to GND and back; Sensitivity Auto with sines of 1 kHz to 7 MHz
and a square ([above](#sensitivity-auto)).

Still to do on the real scope:

1. Two slow signals from two generators (10 kHz and 13 kHz at 50 µs/div): the Si5351 here gives
   square waves at its own frequencies, the scope's generator one signal.
2. Small signals without another one coupled into them (with the Si5351 on CH1, ±0.3 V of it was on
   CH2).
