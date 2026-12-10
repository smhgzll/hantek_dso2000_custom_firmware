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
After any calibration phoenix writes `cali.dat` and restores the setup it saved in
`/tmp/cal_setup.bk`.

Other SCPI commands: `:CALibrate:STATus?`, `:CALibrate:QUIT`, `:CALibrate:GET:CONDition?`,
`:CALibrate:GET:TEMPerture?` (built from a constant, 20, and phoenix's calibration
state; it reads no temperature sensor).

## `dsomod cal`

Shows the above and writes nothing:

```
dsomod cal [show]    every part
dsomod cal short     one line: Utility -> Cal Info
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

The one line (`dsomod cal short`) on the Utility → **Cal Info** button reads, for example,
`Cal stored 2026-05-03 14:22, gains = EEPROM` or `Cal: the shipped default, no Self Cal
stored`.

Tests: `make test-cal` (host, [tests/cal/cal_test.c](../workspace/custom_fw/tests/cal/cal_test.c))
runs it on files the test makes up, every case of the table above. It places the EEPROM
gains the way phoenix's reader walks them, not with `cal.c`'s formulas, and changes each of
the 44 alone. In the emulator (DSO2C10) the file part was checked; the emulated scope has no
EEPROM on its I2C bus, so there `dsomod cal` reports `EEPROM: cannot be read`. Utility →
Cal Info runs from the menu there (`suniv/tests/native_menu.py`, which presses every
Utility button).

## What it does not cover

* **Frequency.** One gain per mode, channel and V/div step: no correction across frequency.
  The front end's roll-off up to the bandwidth limit stays in every measurement and in the
  spectrum. The spectrum analyzer has its own correction for this (calibration profiles,
  `do cal-point`, [SPECTRUM_SCPI.md](SPECTRUM_SCPI.md)).
* **A check.** Nothing compares the scope with a known signal after the factory. Self Cal
  only zeroes the offsets with the inputs open.
* **All V/div steps.** The EEPROM holds gains for V/div steps 2 to 12 only (11 of the 14
  entries per channel), and phoenix uses step 11's gain for steps 12 and 13.
* **The generator's flatness.** [GENCAL.md](GENCAL.md) covers its amplitude and offset at
  one frequency.
* **Time base and trigger level.** No calibration data was found for them.

## What dsomod could add

In order of risk. Only the first two are planned; the rest needs a real scope and a
reference first.

1. ~~**`dsomod cal show`: read only.**~~ Done in 0.9.0 ([above](#dsomod-cal)), in the main
   package.
2. **`dsomod cal check`: compare with a reference, write nothing.** The user connects a
   known DC or a known sine (a calibrator, a good generator; on the D models the
   generator after [GENCAL.md](GENCAL.md)) and steps through the V/div range. The measured
   values go into a report (CSV on the stick) with the error at each step. This shows
   whether a scope needs anything at all.
3. **Frequency response.** With a flat external generator, a sweep (the Bode plot's code)
   gives a CH1 and CH2 response file. The spectrum analyzer's profiles and the measurements
   could use it. It would be dsomod's own file; phoenix's tables stay as they are.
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
