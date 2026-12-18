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
| Independent alignment of the channel that is not the source (Trigger → Edge → Align) | built and tested on a PC; **not tried on a scope or in the emulator yet** |
| Average aligned for each channel | built with it; not tried yet |
| Delays between the channels while it is on | put right by the known move; none with Average |
| Holdoff on the real scope | not measured yet: the test is [below](#holdoff) |
| Software holdoff, a Software mode for all channels | the engine has the parts (`st_hold`); not offered until the holdoff is measured |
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
picoseconds. 0xbdbfc turns it into FPGA clocks: the time × the FPGA's clock / 10^12 − 1, written
to W 0x0a as 32 bits. At 8 ns a step that holds up to 34 s; the menu offers 16 ns to 10 s. The
same function writes it again whenever phoenix sets the trigger up again (0x4799c). No unit or
overflow error is in that path. The value is one for all trigger types.

**Reports**: a web search found no report that holdoff does nothing on the DSO2000 series; the
similar reports were about another maker's scope. So nothing here is taken as a fault before it
is measured.

**Not measured yet.** A possible reason for holdoff seeming to do nothing (inferred): in Auto
sweep the FPGA captures without a trigger when none comes for a while, and a holdoff longer
than that wait cannot show; at short holdoffs the time phoenix needs to read and draw a record
(tens of ms) is longer than the holdoff anyway.

**Test** (real scope): captures in 5 s from `/tmp/dsomod-align.stats` (`captures=`; edge trigger,
fewer than 800 samples on the screen) and W 0x0a from phoenix's copy of the registers
(0x9bffac + 2 × register). Holdoff 16 ns, 1 ms, 100 ms, 1 s and 5 s; sweep Normal, then Auto;
1 kHz and 50 MHz. If holdoff works, Normal gives at most 5 / holdoff captures in 5 s.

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

A check for the real scope: records from `/api/wave`, the slope of the source at the trigger in
each; a jump shows as records that fall there (to do).

## Independent trigger (software, for each channel)

**Trigger → Edge → Align**: Hardware (the default: phoenix's way) or Independent.
`dsomod trig align hardware|independent` does the same; `ALIGN=` in `/etc/dsomod/trigger.conf`
keeps it, read once a second. Choosing it shows "Independent: the time between channels is not
real".

For two signals that are not in step (for example CH1 10 MHz and CH2 7 MHz) the hardware holds the
source still. The other channel is placed in software, from the same capture:

- where the trigger is: the screen's centre less the horizontal position, in the record (the
  record is centred on the horizontal position, as for the record bar,
  [UI_ARCHITECTURE.md](UI_ARCHITECTURE.md#status-bar-layout-and-the-record-bar));
- in each frame that channel's samples are searched for its own crossing (`strig.h`): the level and
  band phoenix has in the FPGA for that channel (W 0x13 / 0x15), the slope set, the middle of the
  signal when that level misses it, a band of at least 6 times its noise, nearest to the trigger,
  within 4096 samples;
- with points between the samples (fewer than 800 samples on the screen) the channel is drawn from
  that crossing, to 1/400 of a sample (`palign.c`);
- otherwise its segments start that many samples later on the screen for that drawing only
  (`pwave.c`); their samples are not touched;
- with Average each of its records is moved to its own crossing before it is added
  (`al_move` in `palign.h`), so that two signals that are not in step do not average to a flat
  line.

The records in the memory are not changed: Segments, saved records, the web page and SCPI have them
as captured. The source channel is drawn as before.

**Measurements.** Those of one channel use its window as before. The delays between the channels
(FRR, FFF, FRF, FFR and the four to the last edge) are worked out from the traces; where a trace was
drawn from another place, the delay is put right by exactly that move, so they still give the real
time between the channels. With Average there is no single move, and they say `*****`.

**It is not used** with peak detect (its points are pairs), with zoom (on the screen), with another
trigger type than Edge, a source other than CH1 or CH2, or while phoenix runs a task of its own
(Auto Set, calibration).

**Checks it makes of itself**, every 5 s in `/tmp/dsomod-align.stats`: `align=`, `moved=` (frames
moved), `off=` (a move that would have run past the record's end: drawn as captured), `none=` (no
crossing), `view=` (moved on the screen, not found), `avg_moved=`, `order=` (frames whose channels
were not the ones expected: should stay 0), and `geo=` / `vgeo=`: mean, rms and largest distance, in
1/400 sample, from where the source's own crossing should be to where it is. Near 0 means the trigger
is where it was thought to be; a steady offset would mean the record's geometry is different, and
the other channel would stand still but away from the trigger's marker.

**Limits.**

- The time relation between the two channels on the screen is not real while it is on.
- The record has to reach the other channel's crossing next to the trigger: with points between the
  samples the drawing must stay within the record (`off=`).
- A signal that is not periodic only stands still at its own crossing, as with a trigger.
- The crossing is as steady as the signal's noise allows: on a fast edge it moves by the noise of one
  sample divided by the steepness; on a slow edge by less, because a straight line through up to 64
  samples places it.
- Nothing on the screen shows the mode after the message, apart from the Align item in Trigger → Edge.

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
crossing before they are averaged. Beyond the record's ends the moved record repeats its end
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

On the real scope (to do, with the owner's sources):

1. Align Independent, CH1 10 MHz and CH2 7 MHz (Si5351), 50 ns/div and 10 ns/div: both traces
   still; `geo=` near 0, `order=0`, `off=` and `none=` small.
2. CH1 10 kHz (the scope's generator) and CH2 13 kHz, 50 µs/div (no points between the samples):
   `view=` counts, `vgeo=` near 0.
3. One signal on both channels, Independent: the same picture as Hardware; FRR the same.
4. Average 16 with 10 MHz / 7 MHz: CH2 keeps its height.
5. Small and noisy signals; time bases from 10 ns/div to 1 ms/div; Auto, Normal and Single with
   Align Hardware and Independent.
6. Holdoff 16 ns, 1 ms, 100 ms, 1 s and 5 s, Normal and Auto ([above](#holdoff)).

Results go into this page.
