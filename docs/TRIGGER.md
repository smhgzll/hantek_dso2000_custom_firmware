# Trigger: what the scope has and what dsomod adds

This page lists the trigger types and settings of phoenix 20250418 (Hantek's scope
application) and what the FPGA does with them. It also covers what the hardware lacks and
what dsomod adds in Trigger's own menus.

> [!IMPORTANT]
> Nothing on this page was tested on a real scope. Facts about phoenix and the FPGA come from
> phoenix's code ([FPGA_INTERFACE.md](FPGA_INTERFACE.md) has the register port). dsomod's
> additions were tested in the emulator only ([emulator.md](emulator.md)), against its own FPGA
> model, which triggers on edges only.

## phoenix's trigger types

Trigger → Type offers 14 types. phoenix numbers them 0 to 13 in this order everywhere: in the
menu, in SCPI and in the FPGA's type register (write register 0x2f, low byte).

| # | Type | Settings |
|---|---|---|
| 0 | Edge | source CH1, CH2, EXT or Line; slope rising, falling or either; level; **50%** puts the level in the middle of the signal (from the FPGA's highest and lowest code, R 0x08 and R 0x09) |
| 1 | Pulse | source, polarity, condition (=, ≠, >, <), width, level |
| 2 | Video | source, polarity, NTSC or PAL, sync (any line, a line number, odd field, even field, all fields), level |
| 3 | Slope | source, rising or falling, two levels, condition, time |
| 4 | Timeout | source, polarity, time, level |
| 5 | Window | source, two levels (fires on leaving the window either way) |
| 6 | Pattern | AND or OR; a code for each channel; level of the selected channel |
| 7 | Interval | source, rising or falling, condition, time, level |
| 8 | Runt | source, polarity, condition, width, two levels |
| 9 | UART | source, idle level, trigger point (start, stop, data, parity error, any error), baud rate, parity, data bits, data byte and condition |
| 10 | LIN | source, baud rate, idle level, ID, data, trigger point |
| 11 | CAN | source, baud rate, idle level, ID, data, trigger point |
| 12 | SPI | clock and data sources, clock edge, width, data and mask, timeout |
| 13 | I2C | clock and data sources, address, trigger point, data and mask |

Settings shared by all types:

- **Sweep:** Auto or Normal (Single is a Normal capture that then stops).
- **Holdoff:** 16 ns to 10 s, in steps of 8 ns (the FPGA counts a 125 MHz clock). phoenix's count
  wraps round past 147.6 ms (1 s became 115 ms, measured); dsomod writes the right one
  ([TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#holdoff)).
- **Levels:** CH1 and CH2 only. The external input and Line have no level; the external input
  is most likely a 3.3 V logic input (inferred).
- **Hysteresis:** phoenix chooses it from the volts per division when the level is set,
  between 7 and 25 ADC codes; a later V/div change does not set it again
  ([below](#stability-the-band-auto-set-and-jitter-research)). phoenix has no setting for
  it; dsomod adds [Sensitivity](#sensitivity).
- **Times and widths:** 8 ns to 10 s in the menus. The FPGA's registers hold at most about
  4.29 s; longer values are cut to that.

The FPGA registers in short (write registers; all set by phoenix):

| Register | What |
|---|---|
| 0x2f | type (low byte); 0x80 there forces a trigger |
| 0x2c bit 0 | Auto sweep |
| 0x0a, 0x0b | holdoff, in 8 ns clocks − 1 |
| 0x1f | source (bits 2-4: 0 CH1, 1 CH2, 2 EXT, 3 Line, 4 and 5 for CH3 and CH4), slope or polarity (bits 5-6), a second source for SPI and I2C (bits 7-9) |
| 0x1d | condition (=, ≠, >, <) |
| 0x13, 0x14 / 0x15, 0x16 | CH1 / CH2 levels with the hysteresis, in ADC codes |
| 0x04 to 0x09 | width or time in 1 ns units, with bounds 5 % above and below |
| 0x1c | pattern: 3 bits per channel, AND/OR in bit 12 |
| 0x0c | video: line, sync mode, polarity |
| 0x20 to 0x38 | the serial triggers (baud rate divider, data, mask, ID, address, trigger point) |
| 0x7a bits 14-15 | 00 with the external source, 11 otherwise (most likely the D models' generator BNC switched to the trigger input; phoenix turns the generator off then) |

## What the hardware does not have

As far as phoenix's code shows:

- **Trigger coupling, HF/LF reject, noise reject.** phoenix has the SCPI commands, but they do
  nothing: `:TRIGger:COUPling` and `:TRIGger:NREJect` answer fixed values, and
  `:TRIGger:SENSitivity` drops its value. No FPGA register exists for them.
- **Nth edge, delay (A then B), setup and hold.** No such trigger type.
- **A trigger output or a pass/fail output.** phoenix drives no output pin for them.
  `:MASK:OUTPut` only sets a flag inside phoenix. The only pins phoenix drives are the FPGA's
  chip select and one more GPIO.
- **Pattern duration.** The menu item is hidden, and its value never reaches the FPGA.

Hidden by phoenix, but in the code:

- **Pattern codes X, R, F and D.** See below.
- **UART trigger points 5 to 9** (most likely parity cases; their meaning is a guess) and the
  **CAN DLC** (SCPI `:TRIGger:CAN:DLC` only). dsomod does not offer them: what they do is
  not known.
- **UART stop bits** (SCPI only) are stored but never reach the FPGA.

## dsomod's additions

### Pattern codes (Trigger → Pattern → CH1 Code, CH2 Code)

phoenix's Pattern item offers 0 and 1 for each channel. The FPGA's pattern register has a
3-bit code per channel. phoenix's `:TRIGger:PATTern:PATTern` command takes six codes, writes
them to the FPGA, and phoenix's Pattern item can show them:

| Code | Meaning |
|---|---|
| X | any (the channel is ignored) |
| H | high (1) |
| L | low (0) |
| R | rising edge |
| F | falling edge |
| D | either edge |

**CH1 Code** and **CH2 Code**, on the Pattern menu's second page, set one channel's code.
For example, "CH1 R, CH2 H" means a rising edge on CH1 while CH2 is high. Logic (AND/OR) and
the levels stay phoenix's own items.

- **Status: experimental.** Whether the FPGA's pattern trigger acts on R, F and D is not
  known. phoenix hides them, and nobody has tried them on a scope. The emulator's FPGA model
  triggers on edges only, so it cannot show it either.
- An item shows what dsomod last set or read. phoenix's own Pattern item can change the
  codes too; the dsomod items do not see that until they are used again. `--` means not read
  yet: choosing it reads phoenix's codes.
- Console: `dsomod trig pattern` shows both codes; `dsomod trig pattern 1 R` sets CH1.

### Qualify: a software-qualified capture (Trigger → Qualify)

Qualify keeps capturing until a capture passes a test, then stops with that capture on the
screen. The test runs in software, after each capture:

| Choice | A capture passes when |
|---|---|
| Zone In | the trace enters the box of the manual cursors |
| Zone Out | the trace does not enter the box |
| Meas 5% | a measurement on the screen is more than 5 % away from its value in the first capture |
| Meas 20% | the same with 20 % |

The box is the area between the two X cursors (time) and the two Y cursors (volts) of
Cursor → Mode **Manual**, on the cursors' source channel: set the X pair, switch the type,
and set the Y pair. The measurements are the ones ticked in Measure → Type.

**How it works.** The trigger works as set (any type), with the sweep set to Normal. For each
try, dsomod presses Single and waits until phoenix has stopped. It then tests the capture:
the zone tests read the whole record (as Quick Fetch does), the measurement tests read
phoenix's measurements. A capture that fails is dropped and dsomod presses Single again. When
one passes, the sweep goes back and the scope stays stopped on that capture. The message
says which try it was, and what passed. While a Single waits, phoenix's sweep reads SINGle.
A press that shows neither that nor a stop within 2.5 s is made again, 3 presses at most;
after that Qualify ends with "phoenix does not take Single".

**Dead time.** The scope does not capture during the test and the next Single: an event in
that time is missed. This is a filter for repeating signals, not a trigger for one fast
event. In the emulator a try took 0.8 to 2.2 s at 4K memory, about 1.8 s on average (see
the checks below).

**Use:** set up the trigger, the cursors or the measurements, then Trigger → Qualify. While
it runs, the top of the wave area shows the tries and the time each takes. A press on the
item stops it; the scope then runs again as before.

Limits:

- The zone tests need 4K or 40K memory (the record is read for each try).
- A trace on the scope is drawn from the record, so the box applies where the cursors are
  drawn. phoenix 20250418's readout of the X cursors has the opposite sign of what the screen
  shows: a cursor drawn right of the centre reads negative (seen in the emulator with both
  renderers). dsomod follows the screen.
- The box is measured from the centre of the screen. A record longer than the screen is
  taken as centred on it.
- Qualify and Acquire → Segments do not run together.
- For about 25 s after phoenix starts, it ignores the front panel keys. A Qualify started
  then ends with "phoenix does not take Single"; start it again later.
- Console: `dsomod trig qualify zin|zout|m5|m20|off`, `dsomod trig status`, and
  `dsomod trig qualify run MODE` in the foreground.

### On V/div (Trigger → Edge → On V/div)

What happens to the edge trigger's level and its band when the source channel's V/div
changes: **Fix Band** (the default), **Keep Volts** or **Stock**. Why, how and the
emulator's results: [On V/div (dsomod)](#on-vdiv-dsomod) below.

### Align (Trigger → Edge → Align)

**Hardware** (the default) draws both channels as the trigger captured them. **Independent** draws
the channel that is not the source from its own edge next to the trigger, so that two signals that
are not in step both stand still; the time between the channels on the screen is then not real.
`dsomod trig align hardware|independent`. On a DSO2D15 with 10 MHz and 7 MHz the other channel's
edge stood within 0.1 px from shot to shot (29 px with Hardware). How, what it checks of itself,
measurements and its limits:
[TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#independent-trigger-software-for-each-channel).

## Stability: the band, Auto Set and jitter (research)

Roadmap goal 2.7. Built from it, and tried in the emulator only: On V/div
([below](#on-vdiv-dsomod)), [Auto Level](#auto-level) and [Sensitivity](#sensitivity), all
on page 2 of Trigger → (Edge). Nothing was tried on a real scope. The report it starts from (the owner, on a real DSO2D15): set up by hand, the trace wanders and will not lock; after Auto Set it locks.
And jitter.

Sources: phoenix's code (addresses below), the register list in
[FPGA_INTERFACE.md](FPGA_INTERFACE.md#trigger), and the emulator, whose FPGA model takes
the trigger levels from the registers phoenix writes
([suniv/README.md](../workspace/custom_fw/emu/suniv/README.md)). Emulator results show what
phoenix writes; how the real FPGA reacts to it is an assumption of the model.

### The hysteresis

The edge trigger has a band around the level. phoenix writes, per channel, the codes
L − h, L and L + h (W 0x13/0x14 for CH1, W 0x15/0x16 for CH2; `0xbe6fc`), with 25 codes per
division. The emulator's model fires on a rising edge when the signal has been below L − h
and then reaches L (falling: above L + h, then down to L); a signal that does not swing h
past the level never triggers.

Where h comes from (code):

| Who writes the level | h |
|---|---|
| the level knob, `:TRIGger:EDGe:LEVel` (`trig_edge_set_level` `0x46144`) | from a table by the channel's V/div step (`0xc9d3c`): 2 mV/div 25 codes (1 division), 5 to 50 mV/div 15 (0.6 division), 100 mV 7, 200 mV 15, 500 mV/div and up 7 |
| Auto Set (`set_trig_src_lvl` `0x7a704`, from `autoset_judge_signal` `0x7a878` and `autoset_voltbase_rough_do` `0x7afc8`) | 10 codes in most of its steps, 25 in one; the level 0 |

Seen in the emulator (registers read with `qom /machine/fpga poke`):

* After the level is set at 20 mV/div, h is 15. Changing the V/div with
  `:CHANnel1:SCALe` to 50 mV, to 500 mV and back to 20 mV, or moving the position, leaves
  h at 15: **that path does not write the band again.** At 500 mV/div h stayed 15, where
  the table says 7.
* With the V/div knob (2026-12-11), phoenix sets the level again after each step, from its
  value in volts ([below](#the-level-when-the-vdiv-changes)), so h follows the table.
  Except when the level's code does not change: a level on the channel's zero line (level
  0, offset 0: 20 mV/div → 100 mV/div left h at 15, the table says 7), or one held at the
  edge of the screen at both steps. `trig_edge_set_level` does nothing when the code is
  the same.
* Once, after the position and the V/div were changed together (5 V/div → 20 mV/div), h
  was 7 at 20 mV/div until the level was set again. Which path wrote that was not found.
* A sine of 20 mV peak-to-peak at 20 mV/div, level 0, h 15: `:TRIGger:STATus?` said
  `NOTRIG` six times out of six. Its swing is 12.5 codes each side, less than h.
* A sine of 100 mV peak-to-peak, level 0 set at 20 mV/div (h 15), then the V/div knob to
  100 mV/div: h stayed 15, the sine swings 12.5 codes each side, and `:TRIGger:STATus?`
  said `NOTRIG` four times out of four. With dsomod's On V/div at Fix Band
  ([below](#on-vdiv-dsomod)) h became 7 and it said `TRIGed` four times out of four.

So the band depends on the V/div step at the moment the level was last set, not on the
step in use. A signal that fills less than about a division can stay untriggered at one
step and trigger at another, with the same settings on screen. In Auto sweep an
untriggered trace free-runs: it wanders.

### The level when the V/div changes

Seen in the emulator (2026-12-11): CH1 offset 0, the level set to 20 mV at 20 mV/div, one
division above the middle (W 0x13/0x14 `0x998a`/`0xa899`). What happens depends on how the
V/div changes.

**`:CHANnel1:SCALe`** (without fine steps), and loading a setup or a waveform: to 50 mV,
10 mV, 500 mV and back to 20 mV, `:TRIGger:EDGe:LEVel?` read 50 mV, 10 mV, 500 mV and
20 mV, and the two registers did not change. **The level keeps its place on the screen,
not its value in volts.** These paths (`0x8f1d8` → `verti_set_vdiv_index` `0x40188`) send
phoenix's `ch_off_vb` event only, and nothing turns that into a level change.

**The V/div knob** (`0x3fef0`, event `ch_vb`): the screen's handler
(`sing_wnd_on_model_event` `0x2fb7c`) scales the level marker by the old V/div (saved at
`ch_vb_before`) over the new one, keeps it on the screen (±4 divisions) and sets the level
from it (`trig_apply_level_from_plot` `0x27724` → `trig_edge_set_level`). **The level keeps
its value in volts while it fits on the screen:**

| V/div knob | `:TRIGger:EDGe:LEVel?` | W 0x13 / 0x14 |
|---|---|---|
| 20 mV/div | 20 mV | `0x998a` / `0xa899` |
| three steps to 2 mV/div | 8 mV (the top of the screen) | `0xe4d5` / `0xf3e4`: h 15, the table says 25 |
| three steps back to 20 mV/div | 8 mV | `0x8a7b` / `0x998a` |

A level that had to be held at the edge of the screen has lost its value: back at
20 mV/div it is 8 mV, not 20 mV. Its band is that of 5 mV/div, the last step at which its
code changed.

A 2021 review saw the level drop to the bottom of the screen at every V/div change;
20250418 no longer does that ([STOCK_ISSUES.md](STOCK_ISSUES.md#the-level-moves-when-the-vdiv-changes)).

So after `:CHANnel<n>:SCALe`, or after the knob held the level at the edge of the screen,
the level can sit outside a signal that was inside it before (inferred). Together with the
band above, that is a second way a setup made by hand stops triggering while Auto Set's
(level in the middle of a large signal) does not.

### What Auto Set does differently

`autoset_voltbase_rough_do` (`0x7afc8`, run from the acquisition loop as special task 2)
sets, among others (code):

* the edge type, Auto sweep, rising slope, holdoff 20000 (phoenix's unit), the first
  channel with a wave as the source (not with dsomod, [below](#auto-with-two-signals-dsomod));
* a V/div at which the signal is several divisions high (inferred from its steps, which
  read the signal's maximum and minimum at each V/div);
* DC coupling (the status bar says DC after it, real scope) and the channel's position, so that the middle of the
  signal is in the middle of the screen, or of its half with two signals;
* the level there, with h = 10 codes while it measures (`set_trig_src_lvl`).

So the level is in the middle of the signal, the signal is large, and
the band is small against it. That is enough to explain the report; it is not confirmed on
a real scope.

### Auto and channels that are off (dsomod)

Auto's menu has a **Source**: **All** or **Only Display**. phoenix keeps it in one byte (`0x9a6388`, 1 = All), clears it at every start and saves it nowhere
(code), so Auto normally looks only at the channels that are on. With none on, the function that makes the list of channels (`0x7ad94`) sets
the step to 6, the end, and Auto changes nothing and says nothing. With CH1 on and the signal on CH2 it says that there is no signal.

Since 0.22.0 (`nograb.so` `pauto.c`, always on) the channels that are on still come first. When none is on, or none of them has a signal
(`0x7a878` leaves the step at 6), Auto begins once more with the list for All. **Source** stays as it is set. What comes out:

| On before Auto | Signal on | After Auto |
|---|---|---|
| none | CH1 | CH1 (also seen on a real scope) |
| none | CH2 | CH2 |
| CH1 | CH2 | CH2; CH1 is off |
| CH1 | CH1 | CH1, as before; CH2 is not looked at |
| none | neither | CH1, "no signal" |
| CH2 | neither | CH2, "no signal" |

Looking twice takes 1 to 3 s longer (emulator). **Cancel** brings everything back. The probe's setting cannot be found this way: the scope does not know whether the
switch on the probe is at 1X or 10X. `emu/suniv/tests/auto_channels.py` goes through nine such cases.

### Auto with two signals (dsomod)

Only one signal can stand still with an edge trigger: the source's, and those that are in step with it. phoenix's Auto
counts the frequency of every channel, and then takes the first one with a wave for the source and the time base. With a
fast signal on CH1 and a slower one on CH2 the slower one runs across the screen, even when both come from one clock and
CH2's is that clock divided. Auto also measures the heights at that time base (code), so a signal much slower than CH1's
is measured in a piece of one period (inferred).

Since 0.12.1 Auto takes the slowest signal, for both (`nograb.so` `pauto.c`, always on). A clock and the same clock divided
then both stand still. Two things decide against a slow signal (`tl_source` in `tlevel.h`):

* it is less than a fifth as high as the other one, in volts: hum on an open probe;
* it is more than three quarters as fast. Then they are taken for equals, and the first channel is the source, as before.

On a real scope (DSO2D15, 2026-12-17), 180 MHz on CH1 and 50 MHz on CH2 from two outputs of one source that are not in step. The place of CH2's wave
at the trigger in 14 records, as a part of its period:

| After Auto | Source | Time base | CH2 |
|---|---|---|---|
| Before | CH1 | 2 ns/div | 0.00 to 0.94: anywhere |
| Now | CH2 | 10 ns/div | 0.74 to 0.81 |

CH1 is not in step with it and cannot stand still as well. Single-Period (2 ns/div), Cancel (everything as it was) and Auto with only one
channel on do what they did.

With 100 MHz on CH1 and 50 MHz on CH2 (2026-12-18), which are in step, both stand still. Two more things were needed for that. CH2's wave had
the other channel's 100 MHz on it, so there was a second, smaller hump in each period:

* **Auto counted 100 MHz on CH2 as well.** Its band while it counts is 10 codes, about 5 % of that wave. At its end the waves are now
  counted once more with a band of a quarter of their height (about 50 ms). When that gives a whole number of times less, it is the frequency
  (`tl_humps`).
* **The level was on the hump.** The middle of the wave was just where the hump ends, and 5 of 100 records were triggered there instead of on
  the edge after it. About a second after Auto the level now moves to where the wave goes through quickly, when it stays longer at the middle than a
  triangle would (`tl_clear`, four frames). Then 0 of 74 records were wrong. With CH2 alone, where the hump is higher, the only place that the wave
  passes once in a period is near its foot, and the level goes there. The level of a sine, a triangle, a square wave or pulses stays in the middle
  (`make test-trig`).

### Horizontal jitter

The FPGA starts a record at a whole sample: status bits 2–4 give the trigger's place inside an
8-sample word, and phoenix adds that to the read start (`0xb602c`;
[FPGA_INTERFACE.md](FPGA_INTERFACE.md#status-r-0x0d)). The signal crosses the level somewhere
between two samples, each time somewhere else. On a real scope (a DSO2D15, 2026-12-17, 50 MHz
on both channels, 500 MSa/s, 60 records with Segments) the edge moved by 0.86 samples peak to
peak on CH1 and 1.00 on CH2, 0.25 and 0.28 rms: one whole sample, as expected (0.29).

**What phoenix does about it** (code, checked by the measurements below). With less than 800
samples on the screen it draws points between the samples. It draws the 8 samples around the
trigger (R 0x00) the same way, looks for the point next to the trigger level (`0x5655c`) and
starts the picture that many points later. This leaves three faults:

* **At 50 ns/div it does nothing.** The 8 samples are drawn with 2.5 points a sample, the record
  with 2, so the number of points does not fit. From 100 ns/div on there are no points between
  the samples, and nothing is moved; one sample is 1 pixel or less there.
* **Average is worse than Normal.** The records are averaged first, each at its whole sample,
  and the result is moved by the place of the last record alone. It also flattens fast edges.
* **The weights are not exact.** libanolis draws the points between the samples with a table of
  8 weights for each of 400 steps. It makes a sine of 50 MHz up to 3.3 % too high or too low
  (at 500 MSa/s), one of 150 MHz up to 4 %, differently at each step (worked out from the table).

#### Between the samples (dsomod)

On with every start. `nograb.so` (`palign.c`, `palign.h`) works out where the signal crosses
the level, in 1/400 of a sample, from the same 8 samples: on the curve between the two in the
middle, or on a straight line through all 8 when the edge is that slow. Then

* the channels are drawn from exactly that place, at all time bases with points between the
  samples;
* with Average, each record is moved by its own place before it is added up;
* a better table of weights takes the place of libanolis's: 0.2 % at 50 MHz, 0.4 % at 150 MHz;
* the channels' points are drawn, and the records for Average moved, with 16 samples a point instead of
  8 (`al_draw`, `al_shift`). Eight are not enough above 0.3 of the sample rate: 10 % of the height at 180 MHz and
  500 MSa/s, so that the tops of a steady sine were of different heights. With 16 it is 0.2 % up to 190 MHz, 2 % at 200
  (calculated). The 8 samples at the trigger are all there are; with them the place is 0.03 ns off at 180 MHz.

It is for the Edge trigger with CH1 or CH2 as its source, that channel on. Otherwise, and
during Auto Set and the self-calibration, phoenix's own way is used. The record in the memory
is not touched: Segments, saved records and the web page's Analyzer have the samples as they
were.

```
dsomod trig place stock     # phoenix's way and its table, to compare
dsomod trig place fine      # the default
```

`PLACE=` in `/etc/dsomod/trigger.conf`; applies within a second. `/tmp/dsomod-align.stats` has
the number of captures and placed ones, every 5 s.

Measured on the DSO2D15: how far the trace moves at the trigger from one picture to the next (rms,
25 to 30 screenshots each). The 50 MHz signal is 2.5 divisions high; the radio signal, around 100 MHz, is one that
the probe picked up, at 20 mV/div:

| | 50 MHz, phoenix's way | 50 MHz, dsomod | radio, phoenix's way | radio, dsomod |
|---|---|---|---|---|
| 10 ns/div | 0.09 ns | 0.01 ns | 0.125 ns | 0.055 ns |
| 10 ns/div, Average of 4 | 0.48 ns | less than 0.01 ns | 0.403 ns | 0.050 ns |
| 50 ns/div | 0.43 ns | 0.01 ns | 0.423 ns | 0.189 ns (0.2 of a pixel) |

60 ns away from the trigger, where the clock's own movement counts ([below](#what-is-left-the-scopes-clock)), the 50 MHz edges
move by 0.19 to 0.27 ns at 10 ns/div both ways, by 0.48 and 0.25 ns at 50 ns/div, and by 0.53 and 0.13 ns with Average.

It costs no speed: 25 captures a second and 32 ms of CPU time for each, both ways.
`make test-align` checks the arithmetic on the PC.

#### What is left: the scope's clock

Away from the trigger the edges still move, the more the farther away they are: 0.25 ns rms at
60 ns. That is not the placement but the clock the samples are taken with. It moves by
**±0.26 ns, about 1.48 million times a second** (measured 2026-12-17 on the DSO2D15). The rate
wanders by some hundred Hz from record to record, like a free-running switching regulator (inferred).

How that was found: radio stations between 88 and 108 MHz, which the probes pick up, were used
as clocks that have nothing to do with the scope. With no signal connected, 14 of them moved
together, in step, at this one frequency and at no other between 0.9 and 2.1 MHz. The same
calculation on made-up records finds the movement when the sampling clock has it, and nothing
when only the signal has it.

The edges of a 50 MHz signal from a battery-powered clock generator moved by ±0.55 ns at the
same rate and in step with it, so about twice as much; a 180 MHz signal from an outside source by the same ±0.55 ns, on both
channels. Where the other half comes from is not known. A 175.0245 MHz signal, which that source (an Si5351) makes with a whole
number as its PLL's ratio, moves by the same ±0.54 ns at the same 1.48 MHz, so the source's fraction is not the reason. CPU load, the display's backlight and another setting of the generator (50.008 and 50.000 MHz) change nothing.

Two smaller things in the same records, at 170, 175 and 180 MHz, not explained: every 20 to 60 µs one to three samples are off by up to a third of the
wave's height, at the same moment on both channels; and the wave runs 126 to 146 ppm slower in the record than the frequency counter says.

Firmware cannot take this away. It shows at 10 ns/div and faster: ±0.26 ns is a little more
than one pixel at 10 ns/div. At the trigger itself the edge stands still to 0.01 ns, on CH1 and CH2,
on rising and falling edges, and at 500 MSa/s and 1 GSa/s.

**Average makes it smaller.** How far the trace moves on the screen from one picture to the next (50 MHz,
10 ns/div, 100 mV/div, the same scope, 30 pictures each; pixels rms, CH1 and CH2):

| Acquire | Flat parts | Steep edges |
|---|---|---|
| Normal | 1.5, 2.0 | 3.5, 3.4 |
| Average 4 | 1.0, 1.3 | 2.0, 2.0 |
| Average 16 | 0.6, 0.8 | 1.0, 1.1 |

The flat parts move by noise: one step of the 8-bit converter is two pixels high.

#### Measuring it: `dsomod segments jitter`

dsomod can measure how far the edge moves between records. Capture some records with
Segments, then ask where the edge crosses the level in each one:

```
dsomod segments run 50
dsomod segments jitter            # CH1, rising edge
dsomod segments jitter 2 --fall   # CH2, falling edge
```

The level is the middle of the first record (halfway between its lowest and highest
sample). In each record, `jitter` finds the crossings of that level on the chosen edge and
keeps the one nearest the trigger point. Between the two samples around it, it places the
crossing by straight-line interpolation. It then prints the spread of those places, in
samples and in ns, peak to peak and rms, and the mean place. The trigger point is the
middle of the record, where phoenix puts it when the horizontal position is 0; for another
position give it with `--at SAMPLE`. `-v` prints each record's place.

Records with another length or sample rate than the first, or with no crossing in the
nearest half record, are skipped and counted. The signal must span at least 8 codes
(a third of a division), and at least 2 records must have a crossing.

The signal to use: a sine from an external generator, a few divisions high, at a frequency
where one period spans 20 to 50 samples (`jitter` prints the sample rate: at 250 MSa/s
that is 5 to 12 MHz, at 1 GSa/s 20 to 50 MHz). A slower sine works too, but noise then
moves the crossing more. On a square wave the edge falls inside one sample and the
interpolation has nothing to work with. The scope's own generator is clocked from the FPGA, so its signal may keep the same
phase to the sample clock and read near 0 even if the trigger is placed to the sample
only (inferred).

What the result means: a scope that places the trigger to the whole sample, on a steady
signal that is not locked to its clock, spreads the crossing evenly over one sample:
about 1 sample peak to peak and 0.29 rms. Much less means the FPGA places it more finely
than phoenix's code shows. Much more means something else moves the trace (noise on a slow
edge, the band, or the generator). This is the jitter as the screen shows it, at the
sample rate of the record; [the placement between the samples](#between-the-samples-dsomod)
on the screen is not included.

**In the emulator:** the result is 0: 20 records of a 1 MHz sine at 250 MSa/s, every
crossing at sample 2000.000 (rising and falling, CH1 and CH2). The emulator's FPGA model
starts each record exactly on the trigger sample, so it shows no jitter. That is a property
of the model, not of the scope. The calculation itself is tested on its own in
`make test-jitter` (crossings of sine records shifted by a known fraction of a sample are
found within 0.05 sample; nearest edge, falling edge, window, flat record, statistics).
On a real DSO2D15: 0.86 and 1.00 samples peak to peak ([above](#horizontal-jitter)).

### What dsomod could change

In order of risk. All are built.

1. **Keep the band with the V/div step.** When the V/div changes, write the level again so
   that h follows the table, as the level knob would. phoenix's own values, written at the
   time it should have written them. *Built: On V/div → Fix Band, the default.*
2. **A smaller band, as an option.** For example Auto Set's 10 codes at every step, or a
   fixed fraction of a division. More sensitive, so more false triggers on a noisy signal:
   an option in phoenix's Trigger menu, off by default. *Built: [Sensitivity](#sensitivity).*
3. **Keep the level in volts, as an option.** When the V/div changes, work out the codes
   for the same level in volts at the new step, keep them on the screen, and write them
   through phoenix's own level function, so that the marker, the readout and the band
   follow. Off by default: it changes how phoenix behaves. *Built for the knob, where
   phoenix already keeps the level in volts: On V/div → Keep Volts remembers the level
   asked for, so a level held at the edge of the screen comes back.*
4. **Level to the middle.** In Auto sweep, when there has been no trigger for a while and a
   signal is there, offer (or do) what Auto Set does for the level only: put it in the
   middle of the signal, without touching the rest. *Built: [Auto Level](#auto-level), off
   by default. By hand, phoenix's own 50% item does it.*
5. **Sub-sample alignment** in dsomod's renderer at fast time bases: find the crossing near
   the trigger point by interpolation and shift the trace by the fraction of a sample. *Built:
   [Between the samples](#between-the-samples-dsomod), on by default.*

### On V/div (dsomod)

Trigger → (Edge) → page 2 → **On V/div**, or `dsomod trig vdiv band|volts|stock` on the
console. The setting is `VDIV=` in `/etc/dsomod/trigger.conf` and applies from the next
V/div change. `nograb.so` (`ptrig.c`) listens to phoenix's own V/div events; addresses and
checks are in [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#model-listener-ptrigc).

| Choice | When the trigger source's V/div changes |
|---|---|
| Fix Band (the default, and with no `trigger.conf`) | after phoenix has done its part, the band is written for the new step with phoenix's own table and writer (`0xbe720`), as its level knob would. The level is not moved |
| Keep Volts | the same; and on the V/div knob the level asked for is remembered while only the V/div changes, so a level phoenix had to hold at the edge of the screen comes back when the V/div steps back. phoenix's screen handler is run once more with the marker there, so the marker and the readout follow |
| Stock | nothing |

Only the Edge trigger, with CH1 or CH2 as its source, and only for that channel's V/div.
Nothing is done during Auto Set, Auto Range, self-calibration and the factory tests, which
set the level themselves. Keep Volts leaves an inverted channel's level to phoenix.
`:CHANnel<n>:SCALe` and loads keep phoenix's level (its place on the screen) with either
choice; only the band is fixed there. A loaded waveform sets its level before its V/div,
and moving the level on those paths would undo that.

Emulator (2026-12-11, DSO2C10 image, CH1 offset 0, W 0x13/0x14):

| Test | Stock | Fix Band | Keep Volts |
|---|---|---|---|
| level 0, knob 20 → 100 mV/div | h 15 (`0x8071`/`0x8f80`) | h 7 (`0x8079`/`0x8780`) | |
| the same with a sine of 100 mV peak-to-peak | `NOTRIG` 4 of 4 | `TRIGed` 4 of 4 | |
| level 20 mV, knob 20 → 2 mV/div | 8 mV, h 15 | | 8 mV, h 25 (`0xe4cb`/`0xfde4`) |
| then the knob back to 20 mV/div | 8 mV | | 20 mV (`0x998a`/`0xa899`); readout `T 20mV`, marker one division up |
| and on to 100 mV/div | | | 20 mV, h 7 (`0x857e`/`0x8c85`); readout `T 20mV` |
| level 20 mV, `:CHANnel1:SCALe` 0.5, 0.1, 0.002, 0.02 | h stays 15 | h 7, 7, 25, 15; the level keeps its place on the screen | at 0.5: as Fix Band |
| Auto Set from 100 mV/div, level 100 mV | `0x8079`/`0x8780` | the same | |
| trigger source CH2, CH1's knob two steps | | CH1's codes unchanged | |
| 25 knob steps written at once | | | phoenix kept running (same pid); level and codes agree |

With no `trigger.conf` the item shows Fix Band, its first choice; a choice writes the file
and shows a message. Not tried on a real scope.

### Auto Level

Trigger → (Edge) → page 2 → **Auto Level** (Off, the default, or On), or
`dsomod trig autolevel on|off`; `AUTOLEVEL=` in `/etc/dsomod/trigger.conf`. Applies within a
second.

With Auto Level on, the level goes to the middle of the signal when all of this is true:

* the type is Edge, its source CH1 or CH2, that channel is on and not inverted;
* the sweep is Auto, the scope runs, and the time base is one that triggers (not Roll or
  scan);
* phoenix's state badge has shown AUTO, not TRIG'D, for a second;
* the FPGA's highest and lowest code of the channel (the registers phoenix's 50% item
  reads) were the same within 4 codes twice in a row, so the signal is steady enough;
* the level and its band miss the signal, and in its middle they would not.

It changes nothing else. A level that triggers is never touched, nor is one you are turning:
it waits 2 s after the last change. A signal too small for the band is left alone; try
Sensitivity → High. In Normal and Single it does nothing, so a level set outside the signal
on purpose stays there.

### Sensitivity

Trigger → (Edge) → page 2 → **Sensitivity**, or `dsomod trig sens normal|high|low|auto`; `SENS=`
in `trigger.conf`. How far the signal has to swing past the level before an edge counts (the
band h [above](#the-hysteresis)):

| Choice | Band | For |
|---|---|---|
| Normal (the default up to 0.21.0) | phoenix's: 7 to 25 codes by the V/div; 15 in place of 7 for a signal that is large enough (below) | |
| High | half of it, rounded up | signals less than about a division high |
| Noise Rej. | twice it | noisy signals that trigger in the wrong place |
| Auto (since 0.12.1; the default since 0.22.0) | phoenix's, wider when the noise on the edge asks for it ([below](#auto)) | slow signals with noise or another signal on them |

phoenix's band is 15 codes from 5 to 50 mV/div and at 200 mV/div, but only 7 at 100 mV/div and from 500 mV/div up. On a slow
edge that is less than the noise now and then: a 1 kHz sine of 200 mV at 100 mV/div was counted as 1013 to 1027 Hz, with 14 codes as
1000 (real scope, 2026-12-17), and each of those extra edges can also trigger. So with Normal, since 0.12.1, 7 becomes 15 when the scope has triggered for
a second and the signal goes 20 codes or more past the level on both sides. It is 7 again at once when the signal gets smaller, and
after a second without a trigger; then it stays 7 for 5 seconds.

**Fast signals get less than phoenix's band** (Normal, since 0.12.1). The FPGA compares single samples with the band, and the samples of
a fast wave miss its tops: at 180 MHz and 500 MSa/s the highest sample of a period can be as low as 0.43 of the height. On the real
scope (2026-12-17) a 180 MHz wave of 18 codes to each side, at 50 mV/div with its 15 codes, was counted as 109 MHz in one hour and 179.64 to
179.86 MHz in the next, and the edges that are not counted do not trigger either. With 8 codes, and with 5, it was 180.0007 MHz each
second. So for a signal that counts 15 MHz or more the band is at most 0.6 of its height past the level, times what the samples can
miss (`tl_fast()` in `tlevel.h`). It goes back to phoenix's after five seconds without such a signal: writing the band starts the FPGA's
counters anew, and they say 0 for a second or two. The other channel's counter follows the same rule.

**Half a period off with a slow sine** (real scope, 2026-12-18): a 1 kHz sine of 3 Vpp at 500 mV/div with ±0.3 V of a
10 MHz square coupled into it triggered on its falling slope in about half of the frames with Normal's 15 codes, also in the
Normal sweep, and in none with Noise Rej.'s 30 ([TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#jitter-wrong-triggers-and-traces-that-jump-by-half-a-period)).
When a slow wave jumps by half a period, Noise Rej. or Auto is the setting to try.

**Why Auto is the default since 0.22.0** (real scope, 2026-12-31): the scope's generator with a 1 kHz sine on CH1, and an external generator with
97.5 MHz on CH2, of which about 40 mV peak-to-peak also reach CH1.

| CH1 | Normal: captures on the falling slope | Auto |
|---|---|---|
| 0.2 Vpp at 50 mV/div | 45 of 92, FREQ 0 | none, FREQ 1.009 kHz |
| 0.5 Vpp at 100 mV/div | 47 of 180 | none of 182 |
| 1 Vpp, 100 Hz | none | none |

A scope that has a `trigger.conf` with `SENS=normal` keeps Normal: a setting that is stored is not changed by an update. Choose Auto in the
menu once.

It applies to the Edge type on CH1 and CH2, from any source of a level: the knob, SCPI, 50%,
Auto Set (once it has finished), a restart. With High or Noise Rej. the band also follows the
V/div step when On V/div is at Stock.

**A level far outside the screen.** The FPGA's level register has 8 bits: 128 codes, 5.12 divisions, to each side of the middle. phoenix puts
any value into it, so over SCPI a level further away came round on the other side: with CH2 at 2 V/div and its position at −4 divisions,
`:TRIGger:EDGE:LEVel 20` landed inside the signal and triggered (real scope). Since 0.22.0 it stops at the end of the register and does not trigger,
as it should; this holds for all trigger types.

**`:TRIGger:STATus?` is a moment.** It answers the FPGA's bit of that instant (code), and between two captures that bit is 0. With a slow signal
some answers are `NOTRIG` although every capture is triggered. Ask several times.

How: every writer of the edge level in phoenix calls `0xbe6fc`, which dsomod replaces
([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-edge-level-ptrigc)).

#### Auto

With Auto the source's band starts as phoenix's (with Normal's rules above) and is made wider for as
long as the signal needs it. dsomod looks at two things, every 200 ms:

- **The edge in the record**, each frame (Normal and Peak acquisition): after the wave has been three
  quarters of the way to the far side (between its 4 % and 96 % points), how far it goes back across
  the level once it has reached it. The band asked for is 1.5 times the most of a second, plus 2 codes.
- **What the trigger did**, because the record cannot show noise faster than its own sample rate (at
  200 µs/div it has 1.25 MSa/s; a 10 MHz square on top of the signal folds into a slow wobble there,
  while the FPGA compares every sample at the full rate):
  - captures half a period off ([`ALIGN_STATS`](TRIGGER_ENGINE.md#jitter-wrong-triggers-and-traces-that-jump-by-half-a-period)):
    2 or more in a second and 1 in 8, or 3 or more in 5 s and 1 in 16;
  - the FPGA's counter more than 2 % (+2 Hz) above the frequency of the waves on the screen;
  - the FPGA's counter more than twice what the frame's own crossings of the same level and band allow,
    also with less than a period on the screen ([MEASUREMENTS.md](MEASUREMENTS.md#the-counter-against-the-frame)).

  Either makes the band half as wide again (at least 4 codes more). dsomod keeps that band for the
  V/div until the V/div changes or a second passes without a trigger.

| | |
|---|---|
| Widest | 0.8 of how far the signal goes past the level on its nearer side, and 60 codes |
| Narrowest | phoenix's |
| Wider | after a second that asked for 3 codes more (at once to a band learned from the trigger) |
| Narrower | after 5 s that asked for 4 codes less, at once when the signal got too small for it |
| phoenix's again | after a second without a trigger (then untouched for 5 s), or 5 s without either reason |
| Not looked at | for 2 s after a change of the V/div, the level or the source, or a band phoenix wrote itself |

Not for a source whose counter is more than 1/8 of the points on the screen a second (its record is
folded and shows nothing about the edge: the rule for fast signals above applies), for Either, an
inverted channel, Roll and Single.

**The other channel's counter.** The channel that is not the source has a level and a band of its
own in the FPGA, which only its counter uses (FREQ, `:MEASure:CHANnel<n>:FREQ?`); dsomod puts that
level at the middle of its wave and the band at a fifth of its height, 4 to 15 codes
([MEASUREMENTS.md](MEASUREMENTS.md#what-was-wrong-on-a-real-scope)). With Auto that band also goes past the noise on its edges (both
slopes, from its frames), and half as wide again, kept for the V/div, after a second in which the
counter said more than the frames' own frequency, or more than twice what their crossings allow; at most 0.8 of half its height and 60 codes; narrower
after 10 s that asked for 4 codes less (`tl_count` in `tlevel.h`). Nothing triggers on it, so this
changes only what its counter counts. Back to Normal, it gets its band without Auto again.

Measured on the real scope (2026-12-18, DSO2D15): CH2, the scope's generator at 500 mV/div with ±0.3 V
of a 10 MHz square from CH1 on it, trigger CH2, Rising, 0 V:

| Signal | Normal (15 codes) | Auto |
|---|---|---|
| 1 kHz sine, 3 Vpp, 200 µs/div | 10 to 16 of 21 to 27 captures in 5 s half a period off | 15 → 22 → 33 codes in about 15 s, then none off; later 49 codes, FREQ 1.000 kHz |
| 1 kHz sine, 1 Vpp | FREQ 135 to 207 kHz | 27 to 28 codes (its limit), FREQ 1.000 to 1.011 kHz; the same in the Normal sweep |
| 100 kHz sine, 2 µs/div, Normal sweep | | 33 codes, none off, FREQ 100 kHz |
| 7 MHz sine, 50 ns/div | | phoenix's band, all on the rising slope, FREQ 7.000 MHz |
| CH1's 10 MHz square at 1 µs/div, 20 µs/div, 50 ns/div | | phoenix's band |

| CH2's counter, CH2 not the source (1 kHz, 3 Vpp, 200 µs/div, trigger CH1) | 495 to 522 kHz with 15 codes | 33 to 37 codes in about 10 s, then 1000 to 1005 Hz; 3 s back from Normal |
| the same, CH2 at 7 MHz (50 ns/div) and 100 kHz (2 µs/div) | | 7.000 MHz and 100 kHz each second |

On made-up records ([TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#sensitivity-auto)) a 75-code sine with
steps of 15 codes on it asked for 30 to 33 codes and got 47 to 51: none of 40 triggers off, against
about half of 9200 with 15 codes. A wider band also has a cost: a signal that is only a little more
than the band past the level is not triggered on at all; Auto never goes past 0.8 of it.

### Auto Level and Sensitivity in the emulator

2026-12-12, DSO2D15 image. CH1: a 1 kHz sine of ±1.5 V. CH2: a square from 0 to 2 V. Both at
1 V/div.

| Test | Result |
|---|---|
| phoenix's 50% item, source CH2, level at 3 V | 1 V, `TRIGed` |
| Auto Level off, CH2, level 3 V, 4 s | stays at 3 V, `NOTRIG` |
| on, CH2, level 3 V | 1 V, `TRIGed` |
| on, CH1, level 2.48 V | 0 V, `TRIGed` |
| on, CH1, level 1 V (inside the sine) | stays at 1 V |
| on, sweep Normal, level 2.48 V | stays; moved to 0 V after the sweep went to Auto |
| CH1 20 mV peak-to-peak at 20 mV/div, level 0: Normal | h 15, `NOTRIG` 3 of 3 |
| the same with High | h 8, `TRIGed` 3 of 3 |
| the same with Noise Rej., then Normal again | h 30, then 15, `NOTRIG` |
| High, V/div knob to 2 V/div; Auto Set; phoenix restarted | h 4, 4, 4 (phoenix's own 7) |

`make test-trig` checks the decisions on the PC against a small model of the edge trigger:
170 440 checks over signals, levels and bands, with none failed. After Auto Level the model triggers wherever a level in the
middle can, the level moves once, and noise of a few codes never moves it.

Not known: how the real FPGA gathers R 0x08 and R 0x09 (over which time), so how slow a signal
may be for Auto Level (*scope*).

### A test on the real scope

No dsomod needed (the emulator's results are [above](#on-vdiv-dsomod)):

1. A sine of 100 mV peak-to-peak, 1 kHz, on CH1, DC coupling, offset 0, trigger CH1,
   rising edge, Auto.
2. Set 20 mV/div and put the level in the middle of the signal (readout 0 V). Does it lock?
3. With the V/div knob, go to 100 mV/div (the signal is one division high) without
   touching the level. Does it lock? Turn the level knob one step and back: does it lock
   now?

If it locks in step 3 only after the level knob is turned, the band follows the level and
not the V/div, as in the emulator. With dsomod and On V/div at Fix Band it should lock at
once.

4. Set the level to 20 mV at 20 mV/div, turn the V/div knob to 2 mV/div and back to
   20 mV/div, and read the level after each step. In the emulator: 8 mV at 2 mV/div (the
   top of the screen), and still 8 mV back at 20 mV/div; with Keep Volts, 20 mV again.

### Open questions

* Which path wrote h = 7 at 20 mV/div once (above).
* Whether the other trigger types have the same band problem. Each has its own level
  function (`0x49610` picks it by type), and On V/div leaves them alone.
* How the real FPGA uses the three codes (arm and fire as the emulator assumes, or
  otherwise) (*scope*).
* Why the edges of a clock generator's signal move twice as far as the scope's own clock does
  ([above](#what-is-left-the-scopes-clock)), and whether other scopes of the series have the
  same movement (*scope*).
* Which key the keypad notes in [FPGA_INTERFACE.md](FPGA_INTERFACE.md) call "trigger 50 %":
  phoenix's 50% is a menu item (`0x56ac4`), and in the emulator the trigger knob's push sets
  the level to 0 V (*scope*).

## Checks done (emulator)

`tests/instruments/trig_test.py` ran in the suniv emulator on 2026-12-09. It used the
emulator's 1 kHz sine on CH1 (1.5 V), the emulator's own FPGA model, 4K memory and
200 µs/div. In the last run all 13 checks passed:

| Check | Result |
|---|---|
| The Pattern menu command answers at once (no SCPI in it) | 0.1 s |
| phoenix takes CH1 F, then CH2 D; the state file has both | `F,H`, then `F,D` |
| Zone In, box on the trace (0 to 100 µs, 0.28 to 0.48 V) | found at try 1; the scope stays stopped; the sweep goes back to Auto |
| Zone Out, same box, stopped after 25 s | never found (12 tries); the scope runs again |
| Zone Out, box beside the trace (−100 to 0 µs) | found at try 1 |
| Zone In, box beside the trace, stopped after 25 s | never found (13 tries); 0.8 to 2.0 s between captures |
| Meas 5 %, ideal signals | nothing found in 4 tries |
| Meas 5 %, after the sine's amplitude went from 1.5 V to 1 V | found at try 6 (CH1 PkPk 2 V, first 2.96 V) |

A separate 90 s Zone In run never found anything (box beside the trace) and made 49 tries
without a stall. Acquire → Segments, which now uses the same Single code, took 5 records
1.7 s apart.

Three faults found while testing are fixed. Each one made an earlier run of the test fail.

- **phoenix applies a sweep change late.** phoenix answers `:TRIGger:SWEep NORMal` before it
  has applied it. Applying it puts the acquisition back to running. A Single pressed at
  once was undone, and the job waited for ever. dsomod now waits until the sweep reads
  back, then 300 ms more, before the first Single. Acquire → Segments had the same race
  and now waits too.
- **phoenix sometimes drops a Single press.** This was seen right after `:RUNning ON` over
  SCPI, with the scope stopped by a Single before. phoenix's log shows no single
  acquisition for the press. The scope ran on and the job waited for ever. dsomod now
  checks that the press was taken (the sweep reads SINGle, or the scope stops) and
  presses again (see above). Segments uses the same code.
- **`:RUNning?` sometimes gives no usable answer right after a Single.** In the emulator
  this happened once in each of the last three test runs, 0.2 to 1.3 s after the press.
  One lost answer used to end the job with "phoenix does not answer"; now it takes three
  in a row.

Not checked: a real scope; the FPGA pattern codes R, F and D (the emulator's model has no
pattern trigger); memory depths other than 4K.
