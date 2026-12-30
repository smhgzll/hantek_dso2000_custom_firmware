# Community mods and fixes

Owners of these scopes have written many mods, most of them shared in the EEVblog
["Hacking the DSO2X1X"](https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/)
thread and in DavidAlfa's collection. This page lists:

* the mods in the community pack we work from (unpacked under `workspace/extracted/mods/`
  by `tools/extract_all.sh`);
* what each one does, read from its own install script;
* how it relates to dsomod.

The forum threads (EEVblog, 4PDA) have not been fully worked through yet. Fixes found
there will be added here with a link to their source.

## Already part of dsomod

These ship in the main package as dsomod mods (`workspace/custom_fw/mods/`). Their
binaries and original scripts are DavidAlfa's.

| Community mod | dsomod mod | What it does | Default |
|---|---|---|---|
| USB_Console | `10-usb-console` | root shell on a USB serial port (USB-B port to a PC) | on |
| bmp2png_Daemon | `20-bmp2png` | converts BMP pictures on the USB stick to PNG. Since 0.22.0 the scope's own screenshots are PNG from the start; it does nothing with Format BMP | on |
| Date_Daemon | `30-date-daemon` | keeps the date across reboots (the scope has no RTC); set it from a `date` file on USB | on |
| Factory_Reset_Daemon | `35-factory-reset-daemon` | power-cycling 3 times at the second logo resets the UI settings | off |
| Small_English_Font | `40-small-english-font` | smaller English UI font (replaces `lan_english.so`) | off |
| Overclocking | dsomod menu → Overclock | the same PLL stepping procedure, ported to C, with a failsafe. The install removes the old `S99overclock.sh`; the two must not run together. | — |
| Backup_Builder (backup part) | backup package, dsomod menu → Tools | full system backup to USB | — |
| Backup_Builder (restore part) | restore package, dsomod menu → Tools ([RESTORE.md](RESTORE.md)) | settings, calibration files, EEPROM, `/dso`, kernel from a backup. dsomod's own code: it plans first, saves the present state, and takes calibration and EEPROM data only from a backup of the same scope. No FPGA or model restore. | — |
| Generator_Calibration (`calibrate_gen`) | gencal package, Utility → System → Gen Cal ([GENCAL.md](GENCAL.md)) | the same procedure, formula and data layout, in dsomod's own code. It saves the present values first, checks its inputs, and writes the EEPROM one byte at a time. | — |

## Not included, and why

| Mod | What its script does | Status in dsomod |
|---|---|---|
| Official `usb_fix` (Hantek) | deletes `/dso/app/home/*` (saved user data) and `/dso/app/Square_cusp.tmp`, creates `home/ref` again, runs `do_other_update` from the stick | Not included. See below. |
| Patcher | patches the phoenix binary on flash: the UART decoder's sync/monitor format strings, and the CH1/CH2/FFT colors (found with `bgrep`, written with `dd`; a backup is kept) | Not included. dsomod installs a clean phoenix 20250418 and changes colors in memory instead (PHOENIX_HOOKS.md). The UART decoder fix is a candidate for an in-memory hook. |
| FW_Changer | copies another FPGA bitstream (FW 2015, 3200, 3204, 3205) over the installed one | Not included. FPGA changes would only come as a separate, manual package. |
| 2D15_conversion | changes `Model=` to DSO2D15 and the PCB code in `system.inf` | Not included. It changes the scope's identity. |
| Generator calibration fix | installs a generator calibration taken from another scope, for scopes that lost theirs | Not included. dsomod never installs another scope's calibration. The gencal package measures this scope's own ([GENCAL.md](GENCAL.md)). |
| RTC_Mod | installs a daemon for a DS1307 or DS3231 RTC chip added on I2C | Not included, but dsomod reads and sets such a chip itself when one is there ([CLOCK.md](CLOCK.md#an-rtc-module)). Adding it is a hardware change. |
| Script_Launcher | runs `do_other_update` from the USB stick | Not included. The USB console and SSH cover this. |
| Themes 001–006 | replace menu pictures and colors | Not included. dsomod's colors cover the traces and grid. |
| Doom | starts Doom from a USB stick | Not included. |

## Studied in phase 2

### The USB fix (`dso3kb_usb_fix.upk`)

It circulates as the fix for a front USB port that stopped working. What its script does:

* deletes everything in `/dso/app/home/`: saved waveforms, settings and references;
* deletes `/dso/app/Square_cusp.tmp`;
* creates `/dso/app/home/ref` again;
* runs `do_other_update` from the stick, if there is one.

What `Square_cusp.tmp` does, read from phoenix 20250418 (not tested on a scope):

* phoenix only checks whether the file exists. Nothing reads its content.
* It is checked in three places. One is the code that switches the USB controller between
  host mode (USB stick) and device mode (USB-TMC to a PC), with `echo host` / `echo
  peripheral` into `/sys/devices/platform/soc/1c13000.usb/musb-hdrc.1.auto/mode`. With
  the file present, that code takes another path. The exact conditions were not worked
  out.
* The other two are a key handler in a full-screen window (`sing_wnd`) and a settings
  handler. What they do with the file has not been worked out either.
* Hantek's own update scripts handle the file too. 20211108, 20211217 and 20211221
  delete it. 20250509, which puts back `/dso/*` from an archive, deletes it at the end.
  Most of the others from 20210223 on, 20250418 included, have `touch`, `rm` or `cp` lines for it
  that are commented out.

So deleting the file plausibly changes how the port picks host or device mode. Deleting
`/dso/app/home/*` is a separate step, and it loses the user's saved data.

### dsomod's USB fix (`dso3kb_dsomod_usbfix.upk`, 0.9.0)

The narrow version: it removes only `/dso/app/Square_cusp.tmp`, after saving it to the
stick, and it can put it back. Saved waveforms, settings and references stay, and the
updater's settings reset is skipped. Like the restore package it works on a stock scope
too and asks first:

1. Install `dso3kb_dsomod_usbfix.upk` (Utility → Update). The first run changes nothing.
   It writes `dsomod_usbfix_plan.txt` (whether the file is there, the USB port's mode,
   what a fix would do) and `dsomod_usbfix.txt` to the stick.
2. On a PC, set `ACTION=fix` in `dsomod_usbfix.txt` and install the package again. It
   copies the file to `dsomod_backup/<serial>_usbfix/` (with `MD5SUMS`), checks the copy,
   deletes the file and restarts the scope. The log is `dsomod_usbfix.log`.
3. `ACTION=undo` puts the saved copy back after checking it against `MD5SUMS`.

It refuses, and writes nothing, when there is no file to delete, when the stick already
holds a different saved copy, when the saved copy is damaged, and for an `ACTION=` other
than `fix` or `undo`. The script is `workspace/custom_fw/templates/usbfix.sh`.

From phoenix 20250418's code (not tried on a scope): while the file exists, the port is
put in device mode every 200 ms, whatever is plugged in, and the file also changes
Utility → Calibrate (the factory calibration menu) and two functions in the full-screen
window. SCPI `PRIVate:FACTORY:RESET` deletes it too, with the saved UI settings.

**Tested in the emulator** (2026-12-09, stock firmware, a test file in place of the
factory one): with the file, phoenix kept the port in device mode (`b_idle`) and the
stick was not mounted, also after a restart. Opening Utility → Update still read the
stick, so the package could run. `ACTION=fix` saved and deleted the file and restarted
the scope; then the port was in host mode (`a_host`) and the stick was mounted, and a
file in `/dso/app/home` and `/cache/anolis.conf` were unchanged. `ACTION=undo` put the
same file back (same MD5). The refusals above each wrote nothing. **Not tested on a real
scope**: whether it cures a real scope's USB problem is open.

### Generator calibration (`calibrate_gen`)

What the `cal` tool does, read from its code:

* writes `/cache/dds_calbration.dat` (Hantek's spelling): two coefficients A and B as
  little-endian doubles;
* writes a "calibration present" flag (`0xDC`) and A and B as 16 characters of text
  (`0xE0`) into the EEPROM, with `i2cset -y 0 0x50 ... i` (one 16-byte block);
* `cal -r` resets both to A 1, B 0. `cal -c REF HI LO` computes new coefficients from a
  1 kHz sine measured on a calibrated channel (A = REF / (HI − LO), B = −(HI + LO) / A /
  10), and `cal -s A B` sets them directly. It accepts 0 < A ≤ 10 and |B| < 500.

dsomod's gencal package (phase 2) is a separate implementation of the same layout and
formula. It saves `/cache` and the EEPROM to the stick first, reads the steps and the
measured values from `dsomod_gencal.txt`, accepts only A 0.5–2 and |B| ≤ 100, writes the
EEPROM one byte at a time and reads it back, and logs the bytes before and after. The
layout was checked against a real DSO2D15's file and EEPROM; the package was tested in
the emulator only. Details: [GENCAL.md](GENCAL.md).

### Forum survey

Read on 2026-12-07: the first post and FAQ of DavidAlfa's
[Hantek DSO2000 master thread](https://www.eevblog.com/forum/testgear/hantek-dso2x1x-models-master-thread/)
on EEVblog. The post says its information comes from the author's tests and user reports
and may not be 100% correct. The long "Hacking the DSO2X1X" thread and the 4PDA thread
were searched, not read page by page.

| Problem reported | Community answer | dsomod |
|---|---|---|
| The USB stick is not recognised until you press Update | Hantek's USB fix (above) | `dso3kb_dsomod_usbfix.upk`: removes only `Square_cusp.tmp`, saved first, undoable (above); emulator only |
| The updater stops with error -3 | spaces or special characters in a file or folder name | noted in the README's installation steps |
| Stuck at the boot logo, or no response, after a settings problem | the factory reset daemon; `rm -rf /data/setup/last.pho /dso/etc/aslf/*` in a shell; SCPI `PRIVate:FACTORY:RESET`; FEL | dsomod menu → Tools → Reset scope UI settings does the same `rm` (opens from a `dsomod_menu` file on a stick); the restore package's `settings` item; noted in the README |
| After a Platform-tools (FEL) recovery: model, serial number and generator calibration show "undefined" or are lost | restore them with Backup_Builder's backup package | the restore package's `identity` and `calibration` items find the backup by the EEPROM's serial number ([RESTORE.md](RESTORE.md#after-a-fel-recovery)) |
| Generator calibration lost | the "Generator calibration fix" (another scope's values), or DavidAlfa's `cal` script | the gencal package ([GENCAL.md](GENCAL.md)); another scope's values: refused |
| Decoder broken with FPGA FW 3204; noise at 4M/8M depth before 3203 | use 3202, 3205 or newer | phoenix 20250418 ships FW 3209 ([COMPATIBILITY.md](COMPATIBILITY.md)); dsomod does not change the FPGA |
| Problems with USB 3.0 ports during FEL recovery | use a USB 2.0 port | noted in [kernel.md](kernel.md#if-the-scope-does-not-boot) |
| Random crashes when using the controls | the latest firmware | dsomod installs 20250418; the watchdog restarts a phoenix that exits or hangs ([RECOVERY.md](RECOVERY.md#the-watchdogs)) |
| Zoom bug since 2021.01.05, a freeze when zooming the time base | none | not looked at |

More reports from the forum and a review, checked against phoenix 20250418, are in
[STOCK_ISSUES.md](STOCK_ISSUES.md).

The post names 2025.05.09 as the latest software release. As noted in
[COMPATIBILITY.md](COMPATIBILITY.md), the 20250509 package that circulates is a full
backup of one scope; dsomod stays on 20250418.

## Rules for taking in a community fix

* Read its scripts and check what they change before using anything. Downloaded packages
  are untrusted.
* Fixes that write calibration, the EEPROM, the FPGA bitstream, the kernel or the
  bootloader go into separate packages. Such a package backs up what it changes and asks
  the user to act. Calibration data from another scope is never installed.
* Credit the author and link the forum post. Keep their license terms for binaries we
  cannot rebuild.
* Test in the emulator first, and mark it "not tested on a real scope" until someone has
  done so.
