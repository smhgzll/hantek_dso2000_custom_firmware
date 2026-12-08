# Recovery and brick risks

This page lists the ways dsomod or one of its packages could leave a scope unusable.
For each one it says what happens, what dsomod does about it, and how to get the scope
back. It also explains how the scope starts, because that decides which failures are
easy to fix and which need a PC.

> [!IMPORTANT]
> Everything dsomod does to protect the scope was tested in the emulator only
> ([emulator.md](emulator.md)), not on a real scope. The emulator does not run the boot
> ROM or U-Boot, its timings are not the scope's, and its keypad and FPGA are our own
> models.

## Three ways a scope can fail

| Level | What you see | Typical cause |
|---|---|---|
| **Unbootable** | The first logo (U-Boot's) stays on the screen, or the screen stays dark. Nothing reacts. | The kernel or device tree partition is damaged, or the kernel cannot mount the root file system |
| **Boots, no usable phoenix** | Linux runs, but the scope application (phoenix) does not start, crashes again and again, or hangs | A damaged phoenix, start script, library, FPGA file or settings file; a dsomod hook that crashes; a blocked boot script |
| **Stuck in a loop** | The scope restarts by itself again and again, or phoenix restarts again and again | A crash that happens at every start |

## Ways back, from easy to hard

| Way back | What it needs | Works for |
|---|---|---|
| Power-cycle | nothing | hangs that do not come back at the next start |
| dsomod's own failsafes | nothing | phoenix crashes (the watchdog), overclocking that crashes (its failsafe) |
| A file on a USB stick | a stick | `dsomod_menu` opens the dsomod menu (Tools → Reset scope UI settings); `DISABLE_OC` turns overclocking off |
| Phoenix's Update menu | a stick and a working phoenix | the uninstall, restore and kernel packages |
| The factory reset daemon (`35-factory-reset-daemon`, off by default) | the power switch | damaged phoenix UI settings: switch on and off 3 times within 10 s at the second logo |
| USB console or SSH | a PC and a USB cable to the back port (the `10-usb-console` mod), or the network kernel and WiFi | any problem in the root file system while Linux still boots |
| U-Boot prompt on the internal UART | opening the case and a 3.3 V serial adapter | booting with another kernel command line (for example `init=/bin/sh`); see below |
| FEL | a PC, `sunxi-fel`, `fastboot`, Hantek's platform-tools | anything, if FEL knows the scope's flash chip; see [kernel.md](kernel.md#if-the-scope-does-not-boot). Probably **not** on newer scopes with the GD5F1GQ5UExxG chip |

## How the scope starts

### Flash layout

From `/proc/mtd` in the emulator (a DSO2C10 flash dump) and the device tree. Newer scopes
use the same layout.

| Partition | Offset | Size | Contents | Written by dsomod |
|---|---|---|---|---|
| `mtd0` boot | 0x0000000 | 3 MiB | boot0 (SPL), U-Boot at 0xD000, first logo at 0x200000 | never |
| `mtd1` cache | 0x0300000 | 10 MiB | not mounted by the firmware in the emulator | never |
| `mtd2` dtb | 0x0D00000 | 2 MiB | device tree (12004 bytes, the rest erased) | the restore package (in development) |
| `mtd3` kernel | 0x0F00000 | 6 MiB | uImage; U-Boot reads only the first 3 MiB | the kernel packages and the restore package |
| `mtd4` rootfs | 0x1500000 | 79 MiB | UBI, one UBIFS volume: Linux, `/dso` (phoenix), `/cache` (model, calibration), `/data` (saved setups), `/etc/dsomod` | every package |
| `mtd5` data | 0x6400000 | 28 MiB | not mounted by the firmware in the emulator | never |

In the emulator, `/cache` and `/data` are folders on the root file system, so phoenix, its
settings, its calibration files and dsomod all share one UBIFS volume (70 MiB, about
29 MiB free with dsomod 0.8.0 installed).

### U-Boot

Read from the U-Boot in the emulator's flash image (U-Boot 2018.01, built on 2021-05-25,
from the DSO2C10 dump). The user's DSO2D15 has a 2023 build of the same U-Boot with the same
boot command (see [kernel.md](kernel.md#how-the-scope-boots)).

- The environment is built in. There is no saved environment on the flash, so nothing on
  the scope can change it.
- `bootdelay=0`, `stdin=serial`, `stdout=serial`: U-Boot's console is the internal UART
  (`ttyS0`, 115200 baud), not the screen or a USB port.
- Boot command:
  `spi_nand probe 0 40000000; spi_nand read 80500000 f00000 300000;
  spi_nand read 80c00000 d00000 5000; bootm 80500000 - 80c00000`
- Kernel command line: `earlyprintk console=ttyS0,115200 ubi.mtd=4 ubi.fm_autoconvert=1
  root=ubi0:rootfs rw rootfstype=ubifs`.

**When the kernel partition is bad**, `bootm` stops with `Bad Magic Number`,
`Bad Header Checksum` or `Bad Data CRC`. The boot command then ends, and U-Boot waits at
its `=>` prompt on the UART. The screen keeps the first logo. U-Boot does not try
anything else: there is no second kernel, no `altbootcmd` and no boot counter.

At that prompt U-Boot has `spi_nand` (read, write, erase), `bootm`, `setenv`, `printenv`
and `run`. It has no command to load a file over the serial line, USB or an SD card
(none of `loadb`, `loady`, `usb`, `fatload` with a device, `fastboot` or `md`/`mw` were
found in the binary). So the UART cannot bring in a new kernel. It can:

- boot a kernel that is somewhere else on the flash, if there is one;
- boot the normal kernel with another command line, for example
  `setenv bootargs "$bootargs init=/bin/sh"` and then `run bootcmd`. This gives a root
  shell on the UART before any init script runs, which can fix a broken `/etc/inittab`
  or start script.

U-Boot checks for a key on the UART once (`bootdelay=0`). Send characters while you switch
the scope on to get the prompt. None of the UART steps was tried: the emulator does not
run U-Boot.

### Linux

1. The kernel attaches UBI on `mtd4` and mounts the UBIFS root. UBIFS survives power cuts by
   design: after an unclean stop it prints `recovery needed` and `recovery completed`
   (the emulator shows this after every hard stop).
2. BusyBox `init` reads `/etc/inittab`, mounts `/proc`, `/tmp` (tmpfs) and the rest, and
   runs `/etc/init.d/rcS`. **If `/etc/inittab` is empty, init runs nothing**: no boot
   scripts, no phoenix and no login on any console.
3. `rcS` runs every `/etc/init.d/S??*` in name order, one after the other, and waits for
   each one. Scripts that end in `.sh` are read into a subshell.
4. `S31local.sh` starts `/dso/etc/boot.sh` in the background, which runs `/dso/app/app`, the
   start script of phoenix. dsomod adds the `LD_PRELOAD` line for `nograb.so` to this
   script.
5. phoenix configures the FPGA and loads the keypad driver (`/dso/etc/load_fpga_kb.sh`).
   The same script switches the front USB port to host mode. **Before phoenix gets
   there, no front-panel key, USB keyboard or USB stick can be read.** In the emulator
   phoenix starts about 30 s after power-on and the keypad appears about 40 s later. The
   keypad is a part of the FPGA, so a damaged FPGA bitstream also means no keys.

## The risks

How to read the status columns:

- **Prevented**: dsomod's code keeps it from happening.
- **Detected**: dsomod notices it and acts (restarts, safe mode, reverts).
- **No tools**: you can recover at the scope with the keys, the power switch or a USB stick.
- **Console**: needs the USB console or SSH (a PC, but not FEL).
- **UART**: needs the U-Boot prompt on the internal UART.
- **FEL**: only FEL helps.
- **Not covered**: nothing helps yet, other than FEL.

"Before" is the state of dsomod 0.8.0 found by this audit. "Planned" names the item of
the safety work that changes it. The [test results](#worst-case-tests) are at the end.

### Unbootable

| # | What goes wrong | What happens | Before | Planned |
|---|---|---|---|---|
| U1 | Power cut while a kernel package writes the kernel (`dsomod kernel flash`) | The first 3 MiB are partly erased or written; U-Boot stops with `Bad Data CRC` at the first logo | Not prevented; the window is the erase, write and read-back time. **FEL** | Test the cut in the emulator and say what FEL needs (item 6) |
| U2 | The kernel write fails while the scope runs | `kflash` tries again, then writes the old kernel back and reads it back | Detected. Exit code 3 (CRITICAL) if the old kernel could not be written back: the scope stays up, so install the stock kernel package before switching off. **No tools**, if done before the power goes off | none |
| U3 | A kernel that does not know the flash chip (#127, an old network kernel on a GD5F1GQ5UExxG scope) | Kernel panic: cannot mount the root file system | Prevented: `mkpkg.sh` refuses a network kernel that lacks one of #156's 15 flash chips, and it was booted in the emulator with each chip. If it happens anyway: **FEL** | none |
| U4 | A kernel larger than 3 MiB, or a bad block in the 3 MiB U-Boot reads | U-Boot's checksum fails | Prevented: checked at build time and again by `kflash` before it writes | none |
| U5 | Power cut while the restore package writes the kernel or (in development) the device tree | as U1 | as U1. **FEL** | Test (item 6) |
| U6 | The boot loader partition | | Prevented: no dsomod code writes `mtd0` | none |
| U7 | UBIFS damaged by a power cut | UBIFS recovers its journal at the next mount | Prevented by UBIFS. Single files can still come back empty: see B4 | none |
| U8 | `/etc/inittab` emptied by a power cut. `10-usb-console`'s install and uninstall edit it with `sed -i`, and `dsomod usbport` rewrites it. Neither syncs the new file before the rename | init runs nothing: no phoenix, no console. UBIFS writes file data some seconds after the rename, so a cut in that window can leave an empty file | Not prevented. **UART** (`init=/bin/sh`) or **FEL** | Sync before every rename of a boot file; check the new file before the rename (item 4) |
| U9 | A kernel panic while the scope runs | `kernel.panic` is 0: the scope stops until it is switched off | Power-cycle. **No tools** | Optional: reboot after a panic, guarded by the boot counter (item 3) |

### Boots, but no usable phoenix

| # | What goes wrong | What happens | Before | Planned |
|---|---|---|---|---|
| B1 | Power cut during the official firmware step of the main package. Hantek's `do_update.sh` copies phoenix, `libanolis.so`, the resources and the FPGA bitstream over the old files with `cp` | Half-written files: phoenix crashes, or the FPGA does not load and no key works | Not prevented, even when the same files are already installed. **Console** (run the package's steps by hand) or **FEL** | Skip files that are already identical; write the others under a temporary name, sync, then rename; finish an interrupted switch at the next boot (item 4) |
| B2 | Power cut while the mods are unpacked (`tar` over `/usr/bin/dsomod`, `nograb.so`, init scripts) | A half-written `nograb.so` can crash phoenix when it loads; a half-written init script can fail | Not prevented. The watchdog's safe mode still loads `nograb.so`, so it cannot help. **Console** | Staging and rename (item 4); a start without `LD_PRELOAD` (item 2) |
| B3 | Power cut while `60-dsomod/install.sh` or `uninstall.sh` rewrites `/dso/app/app` (new file, then `mv`, no sync before the `mv`) | An empty `/dso/app/app`: phoenix never starts | Not prevented. **Console** or **FEL** | Sync before the rename; keep the original as `/etc/dsomod/app.orig`; the boot script puts it back if `/dso/app/app` is empty or broken (items 2 and 4) |
| B4 | Other files replaced by rename without a sync first: `/etc/mdev.conf` (70-network), `/etc/passwd` and `/etc/shadow` (70-network uninstall), dsomod's settings (`conf_save` syncs only after the rename) | The file can be empty after a cut. Empty `mdev.conf`: no USB stick; empty `passwd`: no console login | Not prevented. **Console**, or the uninstall package | Sync first (item 4) |
| B5 | `nograb.so` crashes when phoenix loads it, or in a hook | phoenix dies | Detected: the watchdog restarts phoenix. After 2 quick deaths it starts it in safe mode (hooks off, but `nograb.so` still loaded); after 4 it gives up until the next start, and every start does the same. A crash in `nograb.so`'s start-up code is not helped. **Console** | The watchdog's next step is a start without `nograb.so`; the boot counter starts the scope in safe mode (items 2, 3) |
| B6 | phoenix crashes again and again (stock phoenix, for example damaged UI settings) | as B5 | Detected, then given up. Reset the UI settings: `dsomod_menu` stick file → Tools → Reset scope UI settings, or the factory reset daemon. **No tools** | Reset from the boot menu (item 5) |
| B7 | phoenix hangs: still running, but no longer draws or reads keys | | Not detected (see [KNOWN_ISSUES.md](KNOWN_ISSUES.md#watchdog)). Power-cycle. **No tools** | A heartbeat from `nograb.so`; restart, then safe mode (item 3) |
| B8 | A settings file is damaged or missing | dsomod's settings (`KEY=VALUE`): bad lines are skipped, missing keys and files give defaults. phoenix's own UI settings (`/data/setup/last.pho`, `/dso/etc/aslf/`): phoenix can hang at the logo (forum reports) | dsomod: prevented, to be tested for every file (item 6). phoenix's: **No tools** (B6) | Test every file with garbage and empty contents (item 6) |
| B9 | The flash (UBIFS) is full | Writes fail. `conf_save` keeps the old file; files written in place are cut short. phoenix's Update copies the `.upk` to `/dso/var/run` and unpacks it there, so it needs about three times the package size; when that fails, the leftovers stay. While `/dso/var/run/package` exists the watchdog believes an update is running and no longer restarts phoenix | Not handled. **Console** to delete files | Free-space check before an install; the boot script removes a stale `/dso/var/run` (items 2, 4); test (item 6) |
| B10 | Out of memory (64 MB, no swap) | The kernel's OOM killer ends the largest process, usually phoenix | Detected: the watchdog restarts phoenix. If the OOM killer ends `dsomod watch`, there is no watchdog any more | Protect the watchdog from the OOM killer (item 3) |
| B11 | A dsomod daemon hangs (`dsomod watch`, `web`, `scpi`, `usbkeys`, `dsomod-net`) | They are separate processes; phoenix keeps working. A hung `dsomod watch` means no watchdog and no menu hotkey | Not detected. Power-cycle. **No tools** | Documented; the watchdog's own loop is kept small |
| B12 | A boot script blocks (`rcS` waits for each script in turn, and phoenix is started by `S31local.sh`) | Everything after the blocked script, phoenix included, never starts | dsomod's own scripts start their programs in the background, except `S30usbnet.sh` (quick `configfs` writes). WiFi, NTP and USB devices are handled in the background (`dsomod-net daemon`, mdev). No guard against a script that blocks. **Console** | A boot monitor that ends a boot step after 90 s (item 2); test with a script that never ends (item 6) |
| B13 | The USB stick is pulled during a write | The stick's FAT file system can be damaged; the scope's flash is not touched. The Update menu copies the package to `/dso/var/run` before it runs it. A restore reads the backup while it writes | Install: prevented. Restore: a half-done restore (FAILED) is possible; the copy made before it is on the stick. **No tools** if phoenix still runs | Test (item 6) |
| B14 | A package for another model | dsomod's packages hold the same phoenix 20250418 for the DSO2C10, 2C15, 2D10 and 2D15. A `dso3kb_` package built for a different Hantek series would replace phoenix and the FPGA bitstream | dsomod's installer checks nothing. Other people's packages: phoenix's Update runs any `dso3kb_*.upk`. **Console** or **FEL** | The installer refuses a board that is not a suniv DSO2000 (device tree, partitions, model) (item 4). Other people's packages: not covered |
| B15 | Two installers at once | phoenix's Update menu runs one package at a time, and the dsomod menu stops phoenix before restore or gencal. Package scripts started by hand from a console are not locked against each other | Not prevented, but needs a console to happen | A lock in the install and uninstall scripts and in the recovery commands (item 4) |
| B16 | Power cut during the uninstall package | as B3, B4 and U8 (`/dso/app/app`, `/etc/inittab`, `/etc/mdev.conf`, `/etc/passwd`) | as there | as there (item 4) |
| B17 | Power cut during the restore package | `settings`, `identity`, `calibration`: half-written files in `/cache` or `/data`; `app`: as B1; `eeprom`: only differing bytes are written, and the serial number bytes do not differ for this scope, so a second run is allowed; `kernel`: as U1 | Run the restore again (the copy made before it is on the stick). **No tools** while phoenix runs; `app`: **Console** | none (the packages agent's files) |
| B18 | Power cut during the gencal package | A half-written `/cache/dds_calbration.dat` or EEPROM bytes 0xDC..0xEF: the generator's level is wrong | Run gencal again. **No tools** | none |
| B19 | Power cut during the backup package | The backup only reads the scope | Prevented | none |

### Stuck in a loop

| # | What goes wrong | What happens | Before | Planned |
|---|---|---|---|---|
| L1 | The same crash at every start (B1, B2, B5, B6, a boot script that crashes the kernel) | Every start fails the same way; a power-cycle changes nothing | Not detected across starts. **Console** | A boot counter: after 3 starts in a row that did not reach "phoenix up and stable", a safe start without dsomod; after 5, no mods at all (item 2) |
| L2 | Overclocking that crashes | `dsomod oc boot` marks a pending overclock; a start that does not stay up for `STABLE_SECS` turns it off at the next start | Detected, reverts itself. `DISABLE_OC` on a stick also turns it off. **No tools** | Offer the boot counter's "confirm or revert" to the overclock code (platform) |
| L3 | phoenix restarts again and again | The watchdog gives up after 4 quick deaths | Prevented (it stops) | Go on to a start without `nograb.so` before giving up (item 3) |
| L4 | A reboot loop caused by a reboot from software (the factory reset daemon, an optional hardware watchdog, a kernel panic reboot) | | The reset daemon reboots once after 3 quick power cycles. dsomod has no watchdog reboots yet | Every automatic reboot is counted by the boot counter, so it cannot loop (items 2, 3) |

## Not covered, and why

- **Anything that breaks the kernel or device tree partition while it is being written
  (U1, U5).** U-Boot has no second kernel and its environment cannot be changed, so the
  scope cannot fall back by itself. Only FEL helps, and FEL may not know newer scopes'
  flash chip.
- **Packages from other people (B14).** phoenix runs every `dso3kb_*.upk` as root.
- **Hardware faults** (a dead flash chip, a failed FPGA) are outside dsomod.

## Worst-case tests

Planned in item 6; the results go here.
