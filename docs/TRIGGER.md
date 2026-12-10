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
| 0 | Edge | source CH1, CH2, EXT or Line; slope rising, falling or either; level; 50 % |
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
- **Holdoff:** 16 ns to 10 s, in steps of 8 ns (the FPGA counts a 125 MHz clock).
- **Levels:** CH1 and CH2 only. The external input and Line have no level; the external input
  is most likely a 3.3 V logic input (inferred).
- **Hysteresis:** phoenix chooses it from the volts per division when the level is set,
  between 7 and 25 ADC codes; a later V/div change does not set it again
  ([below](#stability-the-band-auto-set-and-jitter-research)). The user cannot set it.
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

## Stability: the band, Auto Set and jitter (research)

Roadmap goal 2.7. **Research**: nothing in this section is built yet, and nothing was tried
on a real scope. The report it starts from (the owner, on a real DSO2D15): set up by hand, the trace wanders and will not lock; after Auto Set it locks.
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

* After the level is set at 20 mV/div, h is 15. Changing the V/div to 50 mV, to 500 mV and
  back to 20 mV, or moving the position, leaves h at 15: **a V/div change does not write
  the band again.** At 500 mV/div h stayed 15, where the table says 7.
* Once, after the position and the V/div were changed together (5 V/div → 20 mV/div), h
  was 7 at 20 mV/div until the level was set again. Which path wrote that was not found.
* A sine of 20 mV peak-to-peak at 20 mV/div, level 0, h 15: `:TRIGger:STATus?` said
  `NOTRIG` six times out of six. Its swing is 12.5 codes each side, less than h.

So the band depends on the V/div step at the moment the level was last set, not on the
step in use. A signal that fills less than about a division can stay untriggered at one
step and trigger at another, with the same settings on screen. In Auto sweep an
untriggered trace free-runs: it wanders.

### The level when the V/div changes

Seen in the emulator (2026-12-11): CH1 offset 0, the level set to 20 mV at 20 mV/div, one
division above the middle (W 0x13/0x14 `0x998a`/`0xa899`). The V/div was then changed to
50 mV, 10 mV, 500 mV and back to 20 mV without touching the level.
`:TRIGger:EDGe:LEVel?` read 50 mV, 10 mV, 500 mV and 20 mV, and the two registers did not
change. **The level keeps its place on the screen, not its value in volts.** A 2021 review
saw it drop to the bottom of the screen at every V/div change instead; 20250418 no longer
does that ([STOCK_ISSUES.md](STOCK_ISSUES.md#the-level-moves-when-the-vdiv-changes)).

So after a V/div step that makes the signal smaller on screen, the level can sit above it
(inferred). Together with the band above, that is a second way a setup made by hand stops
triggering while Auto Set's (level in the middle of a large signal) does not.

### What Auto Set does differently

`autoset_voltbase_rough_do` (`0x7afc8`, run from the acquisition loop as special task 2)
sets, among others (code):

* the edge type, Auto sweep, rising slope, holdoff 20000 (phoenix's unit), the first
  channel that is on as the source;
* a V/div at which the signal is several divisions high (inferred from its steps, which
  read the signal's maximum and minimum at each V/div);
* AC coupling for a channel with an AC signal, DC for a DC one;
* the level 0 with h = 10 codes (`set_trig_src_lvl`).

AC coupling and level 0 put the level in the middle of the signal, the signal is large, and
the band is small against it. That is enough to explain the report; it is not confirmed on
a real scope.

### Horizontal jitter

The FPGA reports the trigger to the sample: status bits 2–4 give its place inside an
8-sample word, and phoenix adds that to the read start (`0xb602c`;
[FPGA_INTERFACE.md](FPGA_INTERFACE.md#status-r-0x0d)). Nothing was found that places it
between samples. At the fastest time bases, where a division holds few samples, each frame
can then sit up to one sample left or right of the last (inferred; not measured). R 0x00, 8
samples stored with every record, may be the samples around the trigger (inferred); phoenix
was not seen using them for that.

### What dsomod could change

In order of risk; none is built.

1. **Keep the band with the V/div step.** When the V/div changes, write the level again so
   that h follows the table, as the level knob would. phoenix's own values, written at the
   time it should have written them.
2. **A smaller band, as an option.** For example Auto Set's 10 codes at every step, or a
   fixed fraction of a division. More sensitive, so more false triggers on a noisy signal:
   an option in phoenix's Trigger menu, off by default.
3. **Keep the level in volts, as an option.** When the V/div changes, work out the codes
   for the same level in volts at the new step, keep them on the screen, and write them
   through phoenix's own level function, so that the marker, the readout and the band
   follow. Off by default: it changes how phoenix behaves.
4. **Level to the middle.** In Auto sweep, when there has been no trigger for a while and a
   signal is there, offer (or do) what Auto Set does for the level only: put it in the
   middle of the signal, without touching the rest.
5. **Sub-sample alignment** in dsomod's renderer at fast time bases: find the crossing near
   the trigger point by interpolation and shift the trace by the fraction of a sample. Only
   if a real scope shows the jitter.

### A test on the real scope

No dsomod needed:

1. A small sine (for example 20 mV peak-to-peak, 1 kHz) on CH1, DC coupling, trigger CH1,
   rising edge, Auto.
2. Set 20 mV/div and turn the level knob to the middle of the signal. Does it lock?
3. Now set 5 mV/div (the signal is larger on screen) without touching the level knob. Does
   it lock? Turn the level knob one step and back: does it lock now?
4. Go back to 20 mV/div without touching the level knob, then turn it one step and back.

If locking changes in steps 3 and 4 only after the level knob is turned, the band follows
the level knob and not the V/div, as above.

In steps 3 and 4, also look at the level marker and the level readout: if the marker stays
where it was and the readout changes, the level keeps its place on the screen, as in the
emulator ([above](#the-level-when-the-vdiv-changes)).

### Open questions

* Which path wrote h = 7 at 20 mV/div once (above).
* How the real FPGA uses the three codes (arm and fire as the emulator assumes, or
  otherwise) (*scope*).
* How large the horizontal jitter is at each time base (*scope*).
* Whether the trigger knob has a push action (50 %) on this model: the keypad notes in
  [FPGA_INTERFACE.md](FPGA_INTERFACE.md) list a "trigger 50 %" key, but no 50 % function was
  found in phoenix, and the key numbers there and in phoenix's key table do not agree on
  which key it is (*scope*).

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
