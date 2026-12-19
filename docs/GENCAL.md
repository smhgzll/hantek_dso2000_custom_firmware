# Signal generator calibration

The DSO2D10 and DSO2D15 have a signal generator. Its output level depends on two
calibration coefficients that phoenix reads at start-up. When they are off, the
generator's amplitude and DC offset are off as well. dsomod can show them, compute new
ones from a measurement, and write them. Writing is done only by a separate package,
after it has saved the present values to the USB stick.

| | |
|---|---|
| Show | Utility → System → **Gen Cal** (one line); `dsomod gencal` in a console or over SSH |
| Change | `dso3kb_dsomod_gencal.upk`, driven by `dsomod_gencal.txt` on the stick |
| Undo | `dso3kb_dsomod_restore.upk` ([RESTORE.md](RESTORE.md)) with the saved copy |
| Emulator | tested (2026-12-07): file, EEPROM, checks and the package steps; the emulator has no generator output |
| Real scope | **not tested yet** |

The procedure and the formula are DavidAlfa's (`calibrate_gen`, the "cal" tool, in his
collection; see [COMMUNITY_MODS.md](COMMUNITY_MODS.md)). dsomod's code is a separate
implementation of the same file and EEPROM layout, read from that tool's code. Credit
for the method is his.

## Where the coefficients are

Two places, which must agree:

| Place | Content |
|---|---|
| `/cache/dds_calbration.dat` (Hantek's spelling) | 40 bytes: byte 0 = 16, byte 2 = 16, A at byte 8 and B at byte 32 as little-endian doubles, the rest 0 |
| EEPROM `0xDC`–`0xDF` | `01 00 00 00`: "calibration present" |
| EEPROM `0xE0`–`0xEF` | A and B as text, 8 characters each: `%.6f` for A, B with as many decimals as fit, for example `0.8328221.955788` (A 0.832822, B 1.955788) |

This layout was checked against the file and the EEPROM of a real DSO2D15. Its values
agreed.

How phoenix uses A and B is not documented. From the formula below, A scales the
amplitude and B corrects the DC offset (B = offset error in mV / A / 10).

For a sine, phoenix writes the amplitude to the FPGA (W 0x57) as the whole number below Vpp / 7 × 2048 × A: the fraction is cut off, not
rounded. With A = 0.83 one step is about 4 mV Vpp, so a small amplitude can be up to one step too low: at 20 mVpp that is as much as a
fifth. The [meter's](METER.md#how-it-works) calibration asks for voltages that lie in the middle of a step, and so knows
what comes out.

## Calibrating

You need the scope, a BNC cable, and about 30 minutes.

1. Install `dso3kb_dsomod_gencal.upk` once, with no `dsomod_gencal.txt` on the stick.
   It shows the present values in `dsomod_gencal.log`, writes a `dsomod_gencal.txt`
   with these steps in it, and changes nothing.
2. Set `STEP=reset` in `dsomod_gencal.txt` and install the package again. It saves the
   present calibration to `dsomod_backup/<serial>_<date>_gencal/` and sets the neutral
   values A = 1, B = 0. The scope restarts.
3. Let the scope warm up for 20 minutes. Run Utility → Self Cal if the channels need it:
   the result can only be as good as the channel's own calibration.
4. Connect the generator output to CH1 with a BNC cable. CH1: probe x1, DC coupling.
   Generator: sine, 1 kHz, 1 Vpp, offset 0. Choose a V/div at which the sine fills most
   of the screen. Read Vmax and Vmin (Measure) in mV.
5. In `dsomod_gencal.txt` (rewritten by step 2 with `STEP=calibrate`), fill in `REF=`
   (the Vpp set on the generator, in mV), `HI=` (Vmax) and `LO=` (Vmin). Install the
   package again. It checks that the present values are still A = 1, B = 0 (so the
   measurement was made with them), saves the present calibration again, computes, writes
   both places, reads them back, and restarts the scope.
6. Measure again: Vmax and Vmin should be close to +REF/2 and −REF/2.

```text
A = REF / (HI - LO)
B = -(HI + LO) / A / 10
```

Example: REF 1000, HI 513, LO −532 gives A 0.956938, B 1.985500.

The package refuses results with A outside 0.5–2 or B outside −100–100. Such values come
from a mistake: a x10 probe setting, AC coupling, volts instead of mV, a missing minus
sign. (DavidAlfa's tool accepts 0 < A ≤ 10 and |B| < 500.)

`STEP=set` with `A=` and `B=` writes known values, for example ones noted before.

## Commands

```text
dsomod gencal [show]              both places, whether they agree, the model
dsomod gencal short               one line (the Utility item)
dsomod gencal compute REF HI LO   A and B from a measurement; writes nothing
dsomod gencal set A B [--check]   write both places and read them back
dsomod gencal reset [--check]     the same as set 1 0
```

`set` and `reset` refuse on scopes without a generator (model not `DSO2D…`). The EEPROM
write goes through `dsomod eeprom-write`: only the changed bytes, one byte per write, then
the whole chip is read back. DavidAlfa's tool writes the 16 text bytes in one I²C block,
which on an EEPROM with 8-byte pages would wrap around inside the page. The file is
written to `dds_calbration.dat.new` and renamed into place only after the EEPROM checked
out.

## Undo

The package's saved copy is a backup folder like the others. Put in
`dsomod_restore.txt`:

```text
BACKUP=<serial>_<date>_gencal
RESTORE=calibration eeprom
```

and install the restore package ([RESTORE.md](RESTORE.md)).

## Tests

In the suniv emulator, with a made-up EEPROM (serial `TEST00000000001`) and the scope's
model set to DSO2D15. The emulator has no generator output, so the effect of the
coefficients was not measured. What was checked is listed in
[IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md).
