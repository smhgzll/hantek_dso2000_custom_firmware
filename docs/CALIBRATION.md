# Calibration

What phoenix's calibration covers and how it is stored, and what dsomod could add (roadmap
goal 2.5), and `dsomod cal`, which shows it. The facts come from reading phoenix 20250418
(the addresses below) and from the files of three scopes' root file systems. Nothing here
was tried on a real scope, and dsomod writes no calibration data. Rule 5 of the
[roadmap](ROADMAP.md) applies to everything proposed at the end: a separate package, run
by hand, never automatic.

Related pages: [GENCAL.md](GENCAL.md) (the generator's calibration), [RESTORE.md](RESTORE.md)
(backups of the calibration files and the EEPROM), the spectrum analyzer's own calibration
profiles ([SPECTRUM_SCPI.md](SPECTRUM_SCPI.md)).

## Where it is kept

phoenix's `root/` is `/cache` (`/dso/app/root` is a link to it; [suniv/README.md](../workspace/custom_fw/emu/suniv/README.md)).

| Place | Size | What | Written by |
|---|---|---|---|
| `/cache/cali.dat` | 2172 bytes | the channels' offset and gain tables, the time of the last calibration, flags (below) | Utility → Self Cal; the factory calibration menu; phoenix's first start (from the EEPROM) |
| `/cache/gnd.dat` | 8 bytes | read only when flag bit 2 is set; written with `cali.dat` | the calibration that sets bit 2 |
| `/cache/dds_calbration.dat` | 40 bytes | the generator (D models) | [GENCAL.md](GENCAL.md) |
| `/dso/etc/data/cali.dat` | 2172 bytes | a default in the root file system: the same file (same MD5) on the three images looked at, so no scope's own data | the firmware package |
| EEPROM `0x19`–`0x1C` | 4 bytes | a marker: the gains below are there | factory |
| EEPROM `0x28`–`0xD7` | 176 bytes | the channels' gains: 2 modes × 2 channels × 11 V/div steps, 4 bytes each | the factory calibration's gain step (`calibration_amp_result_write_eeprom` `0xbadb0`) |
| EEPROM `0xDC`–`0xEF` | 20 bytes | the generator | [GENCAL.md](GENCAL.md) |

The EEPROM also holds the model at `0x00` and the serial number at `0x08`
([RESTORE.md](RESTORE.md#the-eeprom)).

### `cali.dat`

| Offset | Size | Content |
|---|---|---|
| 0 | 4 | marker `0x12345678` |
| 4 | 4 | `0x00000101`, the value phoenix also writes as the EEPROM marker at `0x19`. The loader does not check it, but the gains are applied only when it is there ([below](#how-the-gains-are-applied)) |
| 8 | 0x840 | the tables (below) |
| 0x848 | 4 | marker `0x89ABCDEF` |
| 0x84C | 0x2C | the time of the calibration: a C `struct tm` (local time) |
| 0x878 | 4 | flags: bit 0 offsets done, bit 1 gains done, bit 2 `gnd.dat` in use, bit 3 the second offset table in use |

The tables are three blocks of 0x2C0 bytes, one per acquisition mode. In 16-bit words, an
entry is found at `mode × 0x160 + channel × 14 + V/div index`, plus the start of the array
it belongs to:

* word 0x10 and word 0x80: offset DAC codes for the two ends of the position range. phoenix
  puts a channel's position (±75 steps) on a straight line between them
  (`FUN_000ba658` `0xba658`, called by `verti_hw_set_offset`). The offset calibration
  (`do_cal_bias` `0x7ebd0` → `push_bias_avg`) fills the second one (`0xbaa54`).
* word 0x48: offset codes used instead when flag bit 3 is set.
* 32-bit gains, filled from the EEPROM range above or by the factory gain step (`0xba9dc`).

Which acquisition mode each block is, and the remaining arrays, are not worked out yet.

### How the gains are applied

phoenix's gain getter (`FUN_000ba908` `0xba908`) returns a channel's gain for the V/div step
only when the gains flag is set (flag bit 1, or the EEPROM path below) **and** the word at
offset 4 of the file it read is `0x00000101`; otherwise, and when the entry is empty, it
returns `0x8000` (a few special cases use `0x400`). V/div steps 12 and 13 use step 11's
gain. The value is written to the FPGA: registers `0x7B` and `0x40` for CH1, `0x7C` and `0x41`
for CH2 (`FUN_000bb7ec`, from `verti_set_coupling`). So the samples phoenix gets from the
FPGA, and everything made from them (the screen, the measurements, dsomod's record reads),
already include the gains.

The gains are analog: the FPGA passes bits 15-7 of `0x7B`/`0x7C` to the ADC as its
full-scale adjust, from 560 mV (0x0000) through 700 mV (0x8000) to 840 mV (0xFFFF). The
amplitude calibration stores 0x8000 + (r − 1) × 163 840 for a measured gain r of 0.8 to 1.2,
which spans exactly that range (decoded bitstream and code, inferred;
[FPGA_INTERFACE.md](FPGA_INTERFACE.md#the-gain-calibration-is-the-adcs-full-scale)). The
copy in `0x40`/`0x41` does not reach the ADC; what the FPGA does with it is not known
(simulated; [FPGA_INTERFACE.md](FPGA_INTERFACE.md#the-spi-port-inside-the-fpga-simulated-2026-12-12)).

The word at offset 4 is kept (at `0x9bff8c`, in `.bss`, so 0 at start) only when a file is
read. By the code, on a start that took the gains from the EEPROM (step 2 below) the word
is still 0, and the gains take effect from the next start, which reads the file then
written. This was not tried.

### At phoenix's start

`init_calibration_result` (`0x80b9c`, from `hw_init`):

1. `/cache/cali.dat` with both markers: the tables, the time and the flags are taken, and
   `gnd.dat` when bit 2 is set. If the file is there but a marker is not, phoenix stops
   reading it (after the first marker the tables are already read) and goes on to none of
   the steps below.
2. No such file: the gains are read from the EEPROM. If its marker (`0x00000101`) is there,
   bit 1 is set and `/cache/cali.dat` is written from them (the gains apply from the next
   start: [above](#how-the-gains-are-applied)). So a scope whose `/cache` was emptied gets
   its gains back from the EEPROM, but not its offsets.
3. Neither: `/dso/etc/data/cali.dat`, the shipped default. It is read the same way and not
   copied to `/cache`.
4. None of these: built-in defaults (mostly the middle code, 0x8000).

## What runs a calibration

| Way | Purpose code | Writes | Needs |
|---|---|---|---|
| Utility → Self Cal (`mi_cali_user_start`) | 0 (or 2 with `/dso/etc/diff_bias.tmp`) | `cali.dat` (offsets, flag bit 0 or 3) | nothing on the inputs |
| SCPI `:CALibrate:STARt` | 0 | the same | the same |
| the calibrate menu (`calibrate_menu.xml`): Off | 0 | the same | — |
| the calibrate menu: Zero | 2 | `cali.dat` (flag bit 3) | — |
| the calibrate menu: Amp | 1 | `cali.dat` (gains, bit 1) **and the EEPROM** `0x28`–`0xD7` | a reference device on the USB port: phoenix switches the port to host mode and reads `/dev/usb_info` (`0xa422c`); otherwise it asks to insert it |
| with `/dso/etc/diff_bias.tmp` present, purpose 0 | 0 | — | an external reference phoenix calls "Mango Ref" (`do_cal_amp` `0x7fbc8`) |

Utility → Calibrate opens the user's menu (Self Cal). phoenix opens the calibrate menu
with Amp instead only when the file `/dso/app/Square_cusp.tmp` exists (`0x6eba0`): a
factory switch, used with the factory's reference equipment. Self Cal changes offsets only.
It never writes the EEPROM.
After a calibration phoenix writes `cali.dat` and restores the setup it saved in
`/tmp/cal_setup.bk`.

### Given up or failed

`do_cal_amp` (`0x7fbc8`) runs once for every record. Its state (`0x9a63a8`) starts at 0 and
ends at 10; an error goes to `0x9a63b8`. **Given up** (`:CALibrate:QUIT`, or the menu), it only
sets the flag `0x9a63bd`, and the state becomes 10 without an error: phoenix marks the
half-finished tables as valid, writes `cali.dat` (after Amp the EEPROM too) and says that all
went well. **Failed**, it writes nothing, but works on with the half-finished tables until the
next start, and with the default setup instead of yours.

Since dsomod 0.22.0 (`nograb.so`, `psafe.c`) the tables (2176 bytes from `0x9bf718`) are put aside
at the start. When the calibration ends in any other way than having gone all the way through,
nothing is written, and the tables and your setup come back. Tested in the emulator: given up,
failed by itself (error `510d1` there), and ended well (written as before). Not tried on a real scope.

Other SCPI commands: `:CALibrate:STATus?`, `:CALibrate:QUIT`, `:CALibrate:GET:CONDition?`,
`:CALibrate:GET:TEMPerture?` (built from a constant, 20, and phoenix's calibration
state; it reads no temperature sensor).

## `dsomod cal`

Shows the above and writes nothing:

```
dsomod cal [show]    every part
dsomod cal short     one line: Utility -> System -> Cal Info
```

It prints no table values (they are the scope's own), only whether each part is there and
whether the parts agree:

| Line | What it says |
|---|---|
| `/cache/cali.dat` | missing (and what phoenix does at its next start), damaged (shorter than 2172 bytes, or a marker missing: phoenix does not fall back then; without the file it would take the EEPROM's gains), or in place |
| `written` | the time in the file, from the scope's clock when it was stored; a year of 1970 means the clock was not set |
| `flags` | the four bits by name |
| `gains` | in use, or not: flag bit 1 clear, or the word at offset 4 is not `0x101` (then phoenix applies none) |
| `tables` | the same as `/dso/etc/data/cali.dat` (no Self Cal was stored), or different (a calibration was stored) |
| `/cache/gnd.dat` | in use (flag bit 2) and 8 bytes, in use and missing, or not used |
| `EEPROM` | the gain marker at `0x19` there or not, and how many of the 44 gains equal the file's |

phoenix reads the EEPROM only when `/cache/cali.dat` is missing, so the file's gains are the
ones in use. A calibration stores every table phoenix holds, the gains with the offsets
(`calibration_store_result`), and the Amp step writes the same gains to both places. So the
two disagree when the file's gains came from somewhere else: a `cali.dat` from another
scope or an older backup, or the shipped default's gains, stored by a Self Cal after a
start on which phoenix did not take the EEPROM's.

The one line (`dsomod cal short`) on the Utility → System → **Cal Info** button reads, for example,
`Cal stored 2026-05-03 14:22, gains = EEPROM` or `Cal: the shipped default, no Self Cal
stored`.

Tests: `make test-cal` (host, [tests/cal/cal_test.c](../workspace/custom_fw/tests/cal/cal_test.c))
runs it on files the test makes up, every case of the table above. It places the EEPROM
gains the way phoenix's reader walks them, not with `cal.c`'s formulas, and changes each of
the 44 alone. In the emulator (DSO2C10) the file part was checked; the emulated scope has no
EEPROM on its I2C bus, so there `dsomod cal` reports `EEPROM: cannot be read`. Utility →
Cal Info runs from the menu there (`suniv/tests/native_menu.py`, which presses every
Utility button).

## `dsomod cal check`

Compares a channel with a reference the user connects, at every V/div step the reference
fits on, and says how far each step is off. It writes no calibration data: it is a way to
find out whether a scope needs anything at all (rule 5 stays for anything that writes).
Console or SSH only, since it needs the reference's value.

```
dsomod cal check CH REF [sine] [--limit PCT]
```

| Argument | Meaning |
|---|---|
| `CH` | 1 or 2 |
| `REF` | the reference at the probe tip, in volts (`1.5`, `500m`): a DC level; with `sine`, a sine's peak-to-peak; `0` with the input at 0 V (shorted, or the probe tip on its ground clip), which checks the offsets |
| `--limit PCT` | the gain error marked as too large, default 3 %. A round number, not Hantek's specification: compare with the data sheet of the model |

What it does:

* It asks phoenix (SCPI) for every setting it changes, and puts them back at the end, also
  after Ctrl-C: the channel's V/div, position, coupling and display, the time base, the
  trigger, the memory depth, Run/Stop.
* The channel is set to DC coupling, position 0, 4000 points, Auto trigger on itself. The
  other channel stays as it is: on or off can matter, since phoenix keeps more than one
  table set (the emulator's notes take them for one and two channels on;
  [suniv/README.md](../workspace/custom_fw/emu/suniv/README.md)). The header line says
  which it was, so run it both ways to cover both.
* The steps are 2 mV/div to 10 V/div, times the channel's probe factor. A step is used when
  the reference fits it well: DC 1 to 3.5 divisions from the middle, a sine 2 to 7 divisions
  high, 0 V every step.
* At each step it waits for the relays and for fresh records, reads four records the way
  Quick Fetch does (25 codes per division; [QUICK_FETCH.md](QUICK_FETCH.md)) and takes their
  median. DC and 0 V: the mean of all samples, at 10 ms/div, so that a record spans several
  periods of mains hum. A sine: its frequency first, then a time base with about 10 periods,
  and the height of the sine that fits the samples best over whole periods. Up to 0.21.0 it was
  the RMS times 2√2, which counts noise and the other channel's crosstalk as signal. The samples already include
  phoenix's calibration ([above](#how-the-gains-are-applied)), so the result is what the
  screen and the measurements show.
* A clipped step is marked, and counts as a failure.
* When too much of a record is not the sine (the other channel's signal, a square), the step
  says "not a clean sine" instead of a number.

Output: one line per step (V/div, the reference in divisions, the measured value, the error
in % or the offset in divisions), then the largest error. With a USB stick in, the rows also
go to `dsomod_calcheck_NNN.csv`. Exit status: 0 every step within the limit, 1 one is not
(or clipped, or the reference fits on no step), 2 it could not run (bad arguments, the Bode
plot, the curve tracer or the spectrum analyzer running, phoenix not answering, cancelled).

The reference must be better than the scope: a calibrator, or a DC supply read with a good
multimeter at the probe tip. A generator's amplitude is only as good as its own data sheet
says; a multimeter's AC range at a low frequency can check it. The D models' built-in
generator is no reference here: [GENCAL.md](GENCAL.md) calibrates it with the scope's own
channel. What the check reports is the difference between the scope and the reference.

### Tested in the emulator

`suniv/tests/cal_check.py`, run twice (16 of 16 checks both times). The emulator's front end
is ideal (no gain or offset error), so the check must find the test signal's own level
exactly. Where the two runs differ, both are given.

| Case | Steps | Result |
|---|---|---|
| CH1 sine 3 Vpp, told 3 Vpp | 500 mV, 1 V | −0.01 %, −0.13 % |
| CH1 sine 10 mVpp | 2 mV, 5 mV | −0.13 %, +0.11 % |
| CH2 square 0–2 V at 1.013 kHz, told 1 V DC (its mean) | 500 mV, 1 V | −0.02 / +0.00 %, −0.05 % |
| the same, told 1.1 V | 500 mV, 1 V | −9.05 / −9.16 %, −9.05 %, "beyond the limit", exit 1 |
| CH1 sine 3 Vpp, told 1 Vpp | 200 mV, 500 mV | 200 mV clipped, exit 1 |
| CH2 at 0 V, told 0 | all 12 | every offset within 0.02 division |
| CH2 off | 500 mV, 1 V | runs, the header says "CH2 off" |
| killed while running | — | exit 2, "cancelled" |

After every run the channel's scale, coupling and display, the time base, the trigger, the
memory depth and Run/Stop were as before. The emulator has no DC source: the square's mean
stood in for one. At 1 kHz it is not a fair one: at 10 ms/div the model samples at 25 kSa/s,
25 times a period, and the square is high for 13 of them, so its mean is 1.04 V, and the check
reported +4.00 % at both steps. At 1.013 kHz the samples fall at every phase.

### On a real scope

2026-12-31, one DSO2D15, nothing written. The zero with the input at GND inside the scope: CH1 −0.01, CH2 −0.04 division at every step,
so it needs no Self Cal. The gain of CH1 with the scope's own generator, 1 kHz, compared from step to step, since that generator is no
reference:

| V/div | Against 500 mV/div |
|---|---|
| 10, 20, 50, 200 mV | about −1 % |
| 100 mV | the same |
| 1 V, 2 V | −2.7 % |

2 and 5 mV/div, 5 and 10 V/div and CH2 were not measured. Which step is the right one needs a reference. With 97.5 MHz on CH2 a sine of
0.1 Vpp on CH1 is refused as not clean: 40 mV of it come from CH2. Take the other channel's signal off for small references.

## `dsomod cal resp`

A channel's frequency response: how much of a sine's amplitude the channel shows as its
frequency rises, measured with an external generator. It writes none of phoenix's
calibration data; with `--profile` it also writes a spectrum analyzer profile, which is
dsomod's own file. Console or SSH only.

```
dsomod cal resp CH [VPP] [--points N] [--profile NAME]
```

| Argument | Meaning |
|---|---|
| `CH` | 1 or 2 |
| `VPP` | the sine's peak-to-peak at the probe tip, in volts (`2`, `500m`). Without it, the gain is against the lowest frequency measured |
| `--points N` | end after N points (1 to 64, default 64) |
| `--profile NAME` | also save the points as the spectrum analyzer's calibration profile `NAME` ([SPECTRUM_SCPI.md](SPECTRUM_SCPI.md#files)): letters, digits, `-`, `_`, `.` |

**Use:** connect the generator to the channel, a sine without DC offset, a few volts high.
Start the command, then change the generator's frequency by hand, one step at a time, and
leave its amplitude alone. Each new frequency (more than 1 % from the ones measured) gets a
line: the frequency, the measured peak-to-peak and the gain in dB. Ctrl-C ends it (or
`--points`). Then it prints the points by frequency and the −3 dB frequency, and writes the
points to `/tmp/dsomod-resp.csv` and, with a USB stick in, to `dsomod_resp_NNN.csv` on it.

What it does:

* It saves and puts back the same settings as `cal check` (also after Ctrl-C), and sets the
  channel the same way: DC coupling, position 0, 4000 points, Auto trigger on it at 0 V.
* **The V/div stays the same all along**, so that only the frequency changes: with `VPP`,
  the smallest step on which the sine is at most 6 divisions high; without it, the step
  found the same way from the sine's height at the start, at 10 ms/div (a record that long
  sees every phase of a sine above 15 Hz). The sine must then be at least a division high.
  The front end switches relays between V/div steps, so the response can differ from one
  step to another: run it at the steps that matter.
* **The frequency** comes from the FPGA's frequency counter, which phoenix shows as its
  frequency measurement and Auto Set uses (R 0x04 and R 0x06,
  [FPGA_INTERFACE.md](FPGA_INTERFACE.md#other-read-registers)). The FPGA counts it, not
  from the record, so the record's sample rate does not alias it (inferred). If the
  counter reads 0, it is found from
  records instead, trying the time bases from 100 ns/div to 10 ms/div from the fastest
  down: the first that shows 4 periods or more samples the sine below its Nyquist
  frequency. A change of more than 1 % at the current time base starts that search again.
* At each new frequency: a time base with about 10 periods on the screen, then four records
  as `cal check` reads them, the peak-to-peak from the RMS over whole periods
  (× 2√2), and their median. Each record's own frequency must be within 2 % of the
  counter's, or the frequency was still changing: it measures again. A point that clips is
  marked CLIPPED and left out of the −3 dB frequency and the profile.
* The gain: 20 log10 (measured / VPP), or against the lowest frequency without VPP. While
  it runs, without VPP, each line's gain is against the first point; the table at the end
  is against the lowest frequency.
* The −3 dB frequency: the first frequency, going up from the lowest point, where the gain
  is 3 dB under that point's, interpolated in log f between the two points around it. With
  points far apart (1, 2, 5, 10 …) on a steep roll-off it can be 20 % off; points close
  together near the corner give it closely.
* Lowest frequency: 15 Hz (a time base of 50 ms/div at most).

The profile holds, for each point that did not clip, the correction (minus the gain) and
an uncertainty of half the spread of the four reads, at least 0.1 dB. The spectrum
analyzer uses it when it is chosen with `PROFile NAME`.

**What the result includes:** everything between the generator and the samples: the
generator's own flatness, the cable and the probe. A generator's amplitude falls or rises
with frequency too; its data sheet says by how much. At high frequencies the scope's 1 MΩ
input does not terminate a 50 Ω cable, and reflections make peaks and dips: use a 50 Ω
feed-through at the input (and `VPP` as the generator's level into 50 Ω), or a short cable.
The 20 MHz bandwidth limit is reported in the header and the CSV; turn it off for the full
response.

Exit status: 0 one point or more, 1 none, 2 could not run (bad arguments, the Bode plot,
the curve tracer or the spectrum analyzer running, no sine at the start, phoenix not
answering).

### Tested in the emulator

The emulator's FPGA model has the frequency counters (R 0x04, R 0x06: the test signal's
periods in the gate phoenix sets, 1 s here, so Hz; `counter-off` turns them off), and phoenix's frequency
measurement shows them. The model's front end is flat, so the test changed the sine's
amplitude along with its frequency, as a roll-off would.

| Case | Result |
|---|---|
| CH1, no VPP, 6 points: 1, 10, 100 kHz at 3 Vpp; 1, 2, 4 MHz at 2.122, 1.5, 0.8 Vpp (−3.01, −6.02, −11.48 dB) | 500 mV/div found; 0.00, 0.00, 0.00, −3.01, −6.03, −11.46 dB; −3 dB at 994.4 kHz; the CSV on the stick; the profile with corrections 0, 0, 0, 3.01, 6.03, 11.46 dB; the settings as before |
| the counter off, VPP 3, 5 points: 1 kHz, then 2 MHz (2.122 Vpp), 500 Hz, 20 kHz, 10 Hz, 4 MHz (0.8 Vpp) | every jump found at its frequency by the search (from 1 ms/div, 2 MHz would alias); 10 Hz: "(no sine on CH1)", no point; −0.00, −3.01, −0.00, −0.00, −11.46 dB; the settings as before |
| Ctrl-C (SIGINT) after 2 points | the table, "no −3 dB point … up to 50.00 kHz", the CSV; the settings as before |
| bad arguments: no channel, channel 3, the profile name `../x` | the usage, exit 2; "a profile name is letters, digits …", exit 2 |

The calculation (sorting, gains, the −3 dB interpolation, the V/div choice) is tested on
its own by `make test-resp` (25 checks: first- and second-order low-passes of known
corner, a peak before the fall, points 1 % apart).

Not tested: a real scope and generator, the counter's own behaviour on a real scope
(which signals it counts, its range below 20 Hz, where phoenix's Auto Set switches to the
period register R 0x20).

## What it does not cover

* **Frequency.** One gain per mode, channel and V/div step: no correction across frequency.
  The front end's roll-off up to the bandwidth limit stays in every measurement and in the
  spectrum. `dsomod cal resp` measures it ([above](#dsomod-cal-resp)); the spectrum analyzer
  can correct for it (calibration profiles, `do cal-point` or `cal resp --profile`,
  [SPECTRUM_SCPI.md](SPECTRUM_SCPI.md)).
* **A check.** Nothing compares the scope with a known signal after the factory. Self Cal
  only zeroes the offsets with the inputs open.
* **All V/div steps.** The EEPROM holds gains for V/div steps 2 to 12 only (11 of the 14
  entries per channel), and phoenix uses step 11's gain for steps 12 and 13.
* **The generator's flatness.** [GENCAL.md](GENCAL.md) covers its amplitude and offset at
  one frequency.
* **Time base and trigger level.** No calibration data was found for them.

## What dsomod could add

In order of risk. The first three are done; the fourth needs a real scope and a reference
first.

1. ~~**`dsomod cal show`: read only.**~~ Done in 0.9.0 ([above](#dsomod-cal)), in the main
   package.
2. ~~**`dsomod cal check`: compare with a reference, write nothing.**~~ Done in 0.9.0
   ([above](#dsomod-cal-check)): every V/div step the reference fits on, a CSV on the
   stick. It steps through the V/div range by itself.
3. ~~**Frequency response.**~~ Done ([above](#dsomod-cal-resp)): `dsomod cal resp`, with an
   external generator whose frequency the user changes by hand; a CSV, and with
   `--profile` the spectrum analyzer's profile. Still open: the measurements using it (they
   would need a correction per V/div step and channel).
4. **Writing phoenix's tables.** Only if 2 shows a need that Self Cal cannot fix. A separate
   package: a backup of `cali.dat`, `gnd.dat` and the EEPROM first (as [RESTORE.md](RESTORE.md)
   does), the change, a check against the reference, and an undo. Never the EEPROM's gains
   without the reference that the factory uses.

## Open questions

* Which acquisition mode each table block belongs to, and the arrays not named above.
* What the FPGA does with the gain registers: a digital scale of the samples or an analog
  setting. Either way the record holds the result.
* What `gnd.dat` holds, and when phoenix sets bit 2 outside the factory menu.
* How much Self Cal changes on a real scope from cold to warm (*scope*).
