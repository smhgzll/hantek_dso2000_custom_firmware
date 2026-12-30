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
| dsomod's own failsafes | nothing | phoenix crashes (the watchdog), overclocking that crashes (its failsafe), starts that fail again and again (the [boot counter](#the-boot-counter)) |
| [Safe mode and the boot menu](#safe-mode-and-the-boot-menu) | the Help key, a USB keyboard or a USB stick | anything dsomod does inside phoenix or in its services; dsomod's settings; phoenix's saved UI settings |
| A file on a USB stick | a stick | `dsomod_menu` opens the dsomod menu (Tools → Reset scope UI settings); `DISABLE_OC` turns overclocking off |
| Phoenix's Update menu | a stick and a working phoenix | the uninstall, restore and kernel packages |
| The factory reset daemon (`35-factory-reset-daemon`, off by default) | the power switch | damaged phoenix UI settings: switch on and off 3 times within 10 s at the second logo |
| USB console or SSH | a PC and a USB cable to the back port (the `10-usb-console` mod), or the network kernel and WiFi | any problem in the root file system while Linux still boots |
| U-Boot prompt on the internal UART | opening the case and a 3.3 V serial adapter | a kernel that does not boot: [boot the kept kernel](#booting-the-kept-kernel); booting with another kernel command line (for example `init=/bin/sh`); see below |
| FEL | a PC, `sunxi-fel`, `fastboot`, Hantek's platform-tools | anything, if FEL knows the scope's flash chip; see [kernel.md](kernel.md#if-the-scope-does-not-boot). Probably **not** on newer scopes with the GD5F1GQ5UExxG chip |

## Safe mode and the boot menu

**Safe mode** starts the scope without dsomod. phoenix runs without dsomod's `nograb.so`:
no dsomod items in phoenix's menus, no hooks, themes or toasts. None of dsomod's services
start: no watchdog, menu hotkey, USB keyboard, web page, network SCPI, WiFi, SSH or USB
network. The scope works like a stock scope, and every setting stays as it was. Safe mode
lasts for one start, unless you turned it on with `dsomod safe on`.

**All mods off** also keeps the other mods' services off (`bmp2png`, the date daemon).
If the small English font mod is installed, phoenix gets the stock font for that start.
Two things stay on so that you can still repair the scope: the USB console
(`10-usb-console`) and the factory reset daemon.

Nothing on this page ever touches Hantek's calibration, the model and serial number in
`/cache`, or the EEPROM.

### How to get there

| Way | What to do | What happens |
|---|---|---|
| Front panel key | Hold **Help**, see [below](#the-boot-key-on-a-real-scope) | the boot menu |
| Front panel key | Hold **Default Setup** in the same way | the boot menu, at **Factory defaults** |
| Phoenix's menu | **Utility → System → Boot Menu** | the boot menu; it stops phoenix, and **Normal start** goes back |
| USB keyboard (front port) | Hold **F12** for 2 s, at the same time as the Help key below | the boot menu |
| USB stick | Put a file named `dsomod_safe` (it may be empty) in the stick's top folder. Have the stick in the front port while the scope starts | This start goes on in safe mode, with no menu. Every start does this while the stick is in |
| By itself | Nothing. A start counts as good when phoenix has run for 45 s | After 3 starts in a row that did not get there, the next start is in safe mode. If that one fails too, the next one has all mods off |
| Console or SSH | `dsomod safe once` (next start), `dsomod safe on` (until `dsomod safe off`), `dsomod boot mods once`, `dsomod boot mods off` (until `dsomod boot mods on`) | From the next start |

### The boot key on a real scope

1. Switch the scope on.
2. Wait until the scope's normal screen (the grid and the menus) appears.
3. Right then, press **Help** and hold it for 3 seconds. The boot menu replaces the scope
   screen.
4. If it does not appear, let go of Help, then press and hold it again for 3 seconds. You
   have about 20 seconds after the scope screen appears.

Holding Help from the moment you switch on does not help. No key can be read until phoenix
has loaded the FPGA and its keypad driver, and that is about when the scope screen appears.
The check starts then and stays open for 20 seconds. phoenix may show its help page for a
moment while you hold the key; that does no harm.

> [!WARNING]
> The boot key was tested in the emulator only. On a real scope it is not yet known whether
> the keypad reports a key that is already held down when the FPGA starts. That is why
> step 4 says to let go and press again. If the key never works on your scope, use the USB
> stick file `dsomod_safe` instead.

You can change the key, the hold time and the window in `/etc/dsomod/dsomod.conf`:
`BOOTKEY` (front panel key code, 26 = Help, 0 = off), `BOOTKEY_USB` (USB keyboard key
code, 88 = F12, 0 = off), `BOOTKEY_DEFAULTS` (front panel key for the factory defaults,
28 = Default Setup, 0 = off), `BOOTKEY_HOLD_MS` (2000) and `BOOTKEY_WINDOW` (20 s).

### The boot menu

| Key | Item | What it does |
|---|---|---|
| F1 | Normal start | phoenix with dsomod, as usual |
| F2 | Safe mode (this start) | Safe mode at once, with no restart. dsomod's services are stopped and phoenix starts again without dsomod |
| F3 | Start without any mods | Restarts the scope with all mods off, for one start |
| F4 | Reset dsomod settings | Sets dsomod's settings back to the defaults, then restarts. The network settings, WiFi, passwords and SSH keys stay |
| F5 | Reset scope UI settings | Deletes phoenix's saved setup (`/data/setup/last.pho` and `/dso/etc/aslf/`), then restarts. Calibration, saved waveforms and setups on the stick stay |
| F6 | Factory defaults | F4 and F5 together. The WiFi and network settings, passwords, SSH keys, the time zone, MQTT and every calibration stay |

The side menu buttons F1 to F6 choose an item. You can also turn the V0 knob and push it;
on a USB keyboard, use F1 to F6, the arrow keys and Enter. If no key is pressed for 60
seconds, the menu picks safe mode after the Help key or F12, and a normal start otherwise.
From the console, `dsomod bootkey menu` opens the same menu, and `dsomod boot factory` resets
at once, for the next start.

**Back to Hantek's own software:** F3 for one start, `dsomod boot mods off` for all starts until
`dsomod boot mods on`, and the uninstall package to remove dsomod.

### How to tell, and how to leave

- While the scope starts, dsomod's boot picture shows `SAFE MODE:` and the reason. With
  the stick file or the boot menu, a notice says so for 5 seconds.
- On the console: `dsomod safe` shows what this start is, why, and how many starts failed.
- To leave safe mode, switch the scope off and on. Take out the stick with `dsomod_safe`
  first. After `dsomod safe on`, run `dsomod safe off`; after `dsomod boot mods off`, run
  `dsomod boot mods on`.

### The file switch

`S03dsomod-switch.sh` runs first among dsomod's start scripts, at every start, in safe
mode too. When the main package was cut off while it renamed its new files into place
(the journal `/etc/dsomod/switch/journal` exists), it finishes the renames; when it was
cut off before that, it removes the staged `*.dsomod-new` files, so the old files stay.
`dsomod-switch status` shows what it did last (`/etc/dsomod/switch/log`).

### One package at a time and the board check

Every dsomod package starts with `tools/pkgcheck.sh`:

- **The lock.** Before it stops phoenix or touches a file, the package takes the lock
  `/tmp/dsomod-pkg.lock` (`dsomod lock take`). If another package or recovery command
  holds it, the package waits up to 10 minutes; if it is still held then, the package
  ends and changes nothing, not even phoenix. `restore.sh`, `gencal.sh` and `backup.sh`
  take the same lock when the dsomod menu runs them, and so do the commands that write
  the flash or the EEPROM: `dsomod kernel flash`, `dtb flash`, `rootfs apply`,
  `eeprom-write`, and `gencal set` and `reset`. A command run by the holder (the kernel
  package's `kernel flash`, the restore package's `restore.sh`) goes on under its lock.
  The lock names its holder; a holder that has ended leaves a stale lock, which the next
  one removes (kernel log: `lock: removed a stale lock of ...`). `/tmp` is in RAM, so no
  lock outlives a start. `dsomod lock status` shows it.
- **The board check** (`dsomod preflight`), after phoenix is stopped and before anything
  is written. The device tree must be an Allwinner suniv, `/proc/mtd` must hold `boot`,
  `cache`, `dtb`, `kernel`, `rootfs` and `data` in that order with the
  [sizes above](#flash-layout) for `boot`, `dtb` and `kernel`, and the model in
  `/cache/system.inf` must be a DSO2C10, DSO2C15, DSO2D10 or DSO2D15. A refusal ends the
  package with "REFUSED", nothing written.

| Package | Model | Room checked |
|---|---|---|
| main | needed | the mods' files, as before (B9) |
| uninstall | may be missing | none: its few writes are checked, and a full flash must not stop it |
| backup | lock only | the stick, as before (`backup.sh`) |
| restore | may be missing, so a damaged `/cache` can be restored | its own checks (`restore.sh`) |
| gencal | needed (which models have a generator) | 128 KB in `/cache` |
| USB fix | may be missing | none (one small file) |
| network or firewall kernel | needed | 4 MB on the stick; on the flash the kernel's modules and, the first time, 4 MB for the saved kernel |
| stock kernel | may be missing | none: it writes no files |

### The boot counter

`S04dsomod-boot.sh` runs next, at every start. It:

- counts the start in `/etc/dsomod/boot/count`. A start is **confirmed** when phoenix has
  run for `BOOT_STABLE_SECS` (45) seconds without a restart, or when dsomod stopped
  phoenix on purpose (its menu, the logic analyzer, an install) for 10 seconds. A
  confirmed start sets the count to 0;
- picks safe mode after `BOOT_SAFE_AFTER` (3) unconfirmed starts in a row, and all mods
  off after 2 more. After a safe mode start that it chose itself, one more failure is
  enough for each step. `BOOT_SAFE_AFTER=0` turns the automatic steps off;
- stops a start script that runs for longer than `BOOT_STEP_MAX` (90) seconds, so that
  the scripts after it, and phoenix, still start. This applies to every script in
  `/etc/init.d`, not only dsomod's;
- repairs what a power cut can leave behind. It removes an old `/dso/var/run` (an update
  that was cut off) and puts back `/dso/app/app` from `/etc/dsomod/app.orig` if the start
  script is empty or cut short;
- starts the boot key check (`dsomod bootkey`), which waits for the keypad in the
  background.

`dsomod boot log` shows the last boot events: safe mode starts and why, failed starts,
stopped scripts, reverts and the boot menu. `/etc/dsomod/boot/` holds the state; deleting
the folder is harmless.

For developers, `dsomod-boot arm NAME 'COMMAND'` gives "confirm or revert" for a risky
change, such as an overclock. The next normal start is the trial. If it is not confirmed,
the start after it runs `COMMAND` (at most 10 s) early, before dsomod's services, to undo
the change. A safe mode start is not a trial: it waits for the next normal start.
`dsomod-boot disarm NAME` cancels it.

### The watchdogs

`dsomod watch` restarts phoenix when it is gone and nobody stopped it on purpose, after
`WATCHDOG_DELAY` (10) seconds. A **failure** is phoenix ending within 60 s of such a
restart, or a hang (below). Failures in a row lead to:

- 2: the next start of phoenix runs with dsomod's hooks off (`nograb.so` is still
  loaded and only fixes the keypad);
- 4: safe mode at once, as in a safe mode start: phoenix without `nograb.so`, dsomod's
  services stopped (the watchdog itself keeps running);
- 2 more in safe mode: it gives up until the next start.

`dsomod watchdog` shows its log. `WATCHDOG=0` in `dsomod.conf` turns it off.

**A crash record** (since 0.22.0). When phoenix crashes, `nograb.so` (`pcrash.c`) writes `/etc/dsomod/crash.txt` before
the program ends: the time, the signal, the place in the program, the registers and the calls that led there. The record of the crash before is kept as
`crash.txt.old`. `dsomod crash` shows the last one, `dsomod crash old` the one before, `dsomod crash clear` deletes both. The watchdog's log and
`dsomod report` name the place as well. If you report a crash, please add this text. It holds no settings and no measurements. Without a record phoenix ended in another
way: it was stopped, ran out of memory, or the watchdog ended it because it hung. Tested in the emulator only.

**Out of memory.** The scope has 64 MB and no swap. When memory runs out, the kernel's
OOM killer ends a process, usually the largest: phoenix. `dsomod watch` sets its own
`oom_score_adj` to −900, so the kernel ends it last and it can start phoenix again.
The programs it starts do not keep that value: phoenix and dbus (`phoenix_start()`), the
dsomod menu and the logic analyzer screen run at 0, and plugins at 1000
([PLUGINS.md](PLUGINS.md)). Checked in the emulator: the watcher at −900; phoenix and
dbus at 0, after a start and after the watchdog restarted a killed phoenix. Not tried:
a real out-of-memory case, and the menu started by the watcher.

**A hung phoenix** still runs but no longer draws or reads keys. phoenix's main thread
runs its event loop, which wakes about 100 times a second. When that thread has not
worked for `HANG_SECS` (60) seconds (no voluntary context switch in
`/proc/<pid>/task/<pid>/status`), the watchdog ends phoenix (`SIGKILL`) and restarts it
as above. It does not count as a hang while phoenix waits for a program it started (its
own scripts, an update's `cp` and `tar`), while an update package runs, and before the
event loop has been seen running after a start. Hangs in a row are forgotten after 10
minutes without one. `HANG_SECS=0` turns this off; less than 20 counts as 20. The check
only reads `/proc`, so it also works with the hooks off. Not seen as a hang: a main
thread that keeps waking up but no longer does its work.

**The hardware watchdog** (`HWWD=1` in `dsomod.conf`, off by default) restarts the
whole scope when Linux stops running for 16 seconds: a kernel hang, or a kernel panic
(the scope's kernel does not restart by itself after one). BusyBox's `watchdog` feeds the
SoC's watchdog every 2 seconds. dsomod-boot starts it only after the start was confirmed
([the boot counter](#the-boot-counter)), so every start it causes has to reach "phoenix
up and stable" again before it can cause another. It is turned off (`dsomod-boot status`
says so) in safe mode, while dsomod stops phoenix on purpose, and while something
installs or writes the flash (an update package, `dsomod kernel`, `dtb`, `rootfs`,
`eeprom-write`, the restore, gencal and USB fix scripts, `flash_erase`, `nandwrite`). A
restart in the middle of a flash write would leave the write unfinished. Turning it on
takes effect at the next start; turning it off, within 2 seconds.

**Tested in the emulator only** (`tests/safety/safety.py hang hwwd`, 2026-12-09):
phoenix stopped with `SIGSTOP` 4 times, `HANG_SECS=20`: each hang was seen and phoenix
restarted after 22 to 27 seconds; after the second the hooks were off, after the fourth
the scope was in safe mode with phoenix running without `nograb.so`. No hang was reported
in a normal start. With `HWWD=1` the hardware watchdog came on after the confirmation, went
off while phoenix was stopped on purpose and on again after it; with its feeder stopped,
the emulated SoC restarted after 18 seconds, and that start was confirmed; `HWWD=0` turned
it off within seconds. Not tested: a real kernel hang, and both on a real scope.

## How the scope starts

### Flash layout

From `/proc/mtd` in the emulator (a DSO2C10 flash dump) and the device tree. Newer scopes
use the same layout.

| Partition | Offset | Size | Contents | Written by dsomod |
|---|---|---|---|---|
| `mtd0` boot | 0x0000000 | 3 MiB | boot0 (SPL), U-Boot at 0xD000, first logo at 0x200000 | never |
| `mtd1` cache | 0x0300000 | 10 MiB | not mounted by the firmware in the emulator | never |
| `mtd2` dtb | 0x0D00000 | 2 MiB | device tree (12004 bytes, the rest erased); dsomod keeps the previous tree at 1 MiB (0xE00000) | the restore package |
| `mtd3` kernel | 0x0F00000 | 6 MiB | uImage; U-Boot reads only the first 3 MiB. The other 3 MiB hold the [kept kernel](#booting-the-kept-kernel) | the kernel packages and the restore package |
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

- boot the kernel that `dsomod kernel flash` keeps in the upper half of the kernel
  partition ([Booting the kept kernel](#booting-the-kept-kernel));
- boot the normal kernel with another command line, for example
  `setenv bootargs "$bootargs init=/bin/sh"` and then `run bootcmd`. This gives a root
  shell on the UART before any init script runs, which can fix a broken `/etc/inittab`
  or start script.

U-Boot checks for a key on the UART once (`bootdelay=0`). Send characters while you switch
the scope on to get the prompt. None of the UART steps was tried: the emulator does not
run U-Boot.

### Booting the kept kernel

`dsomod kernel flash` writes every kernel: the kernel packages and the restore package
use it. Before it writes a new kernel, it keeps a kernel that booted in the upper 3 MiB
of the kernel partition. U-Boot does not read that half.

- If the upper half already holds a kernel that is not a dsomod build (the scope's own
  kernel), that kernel stays.
- Otherwise the kernel being replaced is copied there, read back and compared.
- If that area has a bad block, or the copy fails, the copy is left out with a message
  and the new kernel is still written. Only the upper half is written while the copy is
  made, so a power cut at that moment does not touch the kernel that U-Boot reads.

`dsomod kernel info` shows the kept kernel and the command to boot it.

If the scope stops at the first logo after a kernel was written ([U1](#unbootable), U5,
or a new kernel that does not start), get U-Boot's `=>` prompt on the UART (see above).
Then type the boot command, with the kernel read from flash address 0x1200000 instead of
0xF00000:

```text
spi_nand probe 0 40000000; spi_nand read 80500000 1200000 300000; spi_nand read 80c00000 d00000 5000; bootm 80500000 - 80c00000
```

This boots the kept kernel once. U-Boot's settings cannot be changed, so the next start
reads the damaged kernel again. While the scope runs, install a kernel package from the
USB stick as usual: the stock kernel package, or the network kernel package.
`dsomod kernel flash` finds a damaged kernel at the start of the partition and a valid
kept kernel above it. It takes that as proof that it has the right partition, writes the
new kernel without a backup of the damaged one, and writes the kept kernel back if the
write fails. Without a valid kept kernel it refuses, as before.

The scope's own kernel has no network ([kernel.md](kernel.md#why-the-kernel-had-to-change)),
so while it runs, Wi-Fi and SSH do not work.

### Booting the kept device tree

`dsomod dtb flash` (the restore package's `dtb` item) does the same for the device tree.
U-Boot reads only the first 0x5000 bytes of the 2 MiB `dtb` partition. Before a new tree
is written, the present one is kept at 1 MiB in the partition (flash 0xE00000), if it is
a tree for this board that U-Boot loads whole. A copy that is already the same stays;
after a tree was written once in a start, the copy of the tree that start booted with
stays too. `dsomod dtb info` shows the copy and the command to boot with it.

If the power goes while the tree is written, the scope stops after U-Boot (the kernel
finds no device tree). On U-Boot's prompt on the UART, read the tree from 0xE00000
instead of 0xD00000:

```text
spi_nand probe 0 40000000; spi_nand read 80500000 f00000 300000; spi_nand read 80c00000 e00000 5000; bootm 80500000 - 80c00000
```

Then run the restore package again. `dsomod dtb flash` finds a damaged tree at the start
of the partition and a valid kept copy above it, takes that as proof that it has the
right partition, and writes the copy back if the write fails.

Tested in the emulator: the copy is byte for byte the tree the scope started with; with
the first page of the tree zeroed, the tree was written back from a valid copy. The UART
command was not tried (the emulator does not run U-Boot), and nothing on a real scope.

Tested in the emulator:

- the copy, the three cases above, and the check of the whole partition from the host;
- booting the 3 MiB that this command loads (the kept stock kernel booted, and phoenix
  started);
- after the first erase block of the kernel was erased, as after a power cut: the
  network kernel was written over it and booted;
- with both halves erased, the write was refused.

The UART command itself was not tried, because the emulator does not run U-Boot. Nothing
was tried on a real scope.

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

"Before" is the state of dsomod 0.8.0 found by this audit. "Safety work" says what has
changed since then (**done**) and what is still to come (planned, with the item of the
safety work). The [test results](#worst-case-tests) are at the end.

### Unbootable

| # | What goes wrong | What happens | Before | Safety work |
|---|---|---|---|---|
| U1 | Power cut while a kernel package writes the kernel (`dsomod kernel flash`) | The first 3 MiB are partly erased or written; U-Boot stops with `Bad Data CRC` at the first logo | Not prevented; the window is the erase, write and read-back time. **FEL** | **done**: a kernel that booted is kept in the upper 3 MiB first; it boots from the **UART**, then a kernel package repairs the partition ([Booting the kept kernel](#booting-the-kept-kernel); not tried on a real scope). Still to do: test the cut in the emulator and say what FEL needs (item 6) |
| U2 | The kernel write fails while the scope runs | `kflash` tries again, then writes the old kernel back and reads it back | Detected. Exit code 3 (CRITICAL) if the old kernel could not be written back: the scope stays up, so install the stock kernel package before switching off. **No tools**, if done before the power goes off | none |
| U3 | A kernel that does not know the flash chip (#127, an old network kernel on a GD5F1GQ5UExxG scope) | Kernel panic: cannot mount the root file system | Prevented: `mkpkg.sh` refuses a network kernel that lacks one of #156's 15 flash chips, and it was booted in the emulator with each chip. If it happens anyway: **FEL** | none |
| U4 | A kernel larger than 3 MiB, or a bad block in the 3 MiB U-Boot reads | U-Boot's checksum fails | Prevented: checked at build time and again by `kflash` before it writes | none |
| U5 | Power cut while the restore package writes the kernel or (in development) the device tree | as U1 | as U1. **FEL** | **done**: the kernel as U1; the device tree is kept at flash 0xE00000 before it is written, boots from the **UART**, and the restore package repairs the partition ([Booting the kept device tree](#booting-the-kept-device-tree)) |
| U6 | The boot loader partition | | Prevented: no dsomod code writes `mtd0` | none |
| U7 | UBIFS damaged by a power cut | UBIFS recovers its journal at the next mount | Prevented by UBIFS. Single files can still come back empty: see B4 | none |
| U8 | `/etc/inittab` emptied by a power cut. `10-usb-console`'s install and uninstall edit it with `sed -i`, and `dsomod usbport` rewrites it. Neither syncs the new file before the rename | init runs nothing: no phoenix, no console. UBIFS writes file data some seconds after the rename, so a cut in that window can leave an empty file | Not prevented. **UART** (`init=/bin/sh`) or **FEL** | **Done**: `10-usb-console`'s install and uninstall write a new `inittab`, check that it still has its `::sysinit:` lines, sync it, then rename it; `dsomod usbport` syncs its new file before the rename. Test: `tests/safety/sysfiles_test.sh` |
| U9 | A kernel panic while the scope runs | `kernel.panic` is 0: the scope stops until it is switched off | Power-cycle. **No tools** | **Done**: `HWWD=1` in `dsomod.conf` reboots 10 s after a panic, but not when all mods are off, so a panic at every start cannot become a reboot loop; the boot counter counts those starts ([the watchdogs](#the-watchdogs)) |

### Boots, but no usable phoenix

| # | What goes wrong | What happens | Before | Safety work |
|---|---|---|---|---|
| B1 | Power cut during the official firmware step of the main package. Hantek's `do_update.sh` copies phoenix, `libanolis.so`, the resources and the FPGA bitstream over the old files with `cp` | Half-written files: phoenix crashes, or the FPGA does not load and no key works | Not prevented, even when the same files are already installed. **Console** (run the package's steps by hand) or **FEL** | **Done**: the main package no longer runs Hantek's script. Its files go in through `dsomod-switch`: files that are already the same are skipped, the others are put next to the old ones, synced, and renamed only after a journal is on the flash; `S03dsomod-switch.sh` finishes a switch cut short at the next start. The builder refuses an official script with steps it does not know. Power-cut test: `safety.py switch` |
| B2 | Power cut while the mods are unpacked (`tar` over `/usr/bin/dsomod`, `nograb.so`, init scripts) | A half-written `nograb.so` can crash phoenix when it loads; a half-written init script can fail | Not prevented. The watchdog's safe mode still loads `nograb.so`, so it cannot help. **Console** | **Done**: the mods' files go in through the same switch as B1, so a power cut leaves the old or the new `nograb.so`, never half of it. [Safe mode](#safe-mode-and-the-boot-menu) still starts phoenix without `nograb.so` |
| B3 | Power cut while `60-dsomod/install.sh` or `uninstall.sh` rewrites `/dso/app/app` (new file, then `mv`, no sync before the `mv`) | An empty `/dso/app/app`: phoenix never starts | Not prevented. **Console** or **FEL** | **Done**: `install.sh` and `uninstall.sh` sync the new file before the rename and check it first (`sh -n`); the original is kept as `/etc/dsomod/app.orig`; `S04dsomod-boot.sh` puts it back if `/dso/app/app` no longer starts phoenix: it must hold the line that starts phoenix and parse (`sh -n`). Tested with an empty and a cut-short script and a power cut ([tests](#a-damaged-start-script-damaged-settings-a-pulled-stick)) |
| B4 | Other files replaced by rename without a sync first: `/etc/mdev.conf` (70-network), `/etc/passwd` and `/etc/shadow` (70-network uninstall), dsomod's settings (`conf_save` syncs only after the rename) | The file can be empty after a cut. Empty `mdev.conf`: no USB stick; empty `passwd`: no console login | Not prevented. **Console**, or the uninstall package | **Done**: `mdev.conf`, `passwd` and `shadow` the same way, each checked for its own content first (a `root` line, the `70-network` rule); dsomod's settings are synced before the rename (`conf_save`) |
| B5 | `nograb.so` crashes when phoenix loads it, or in a hook | phoenix dies | Detected: the watchdog restarts phoenix. After 2 quick deaths it starts it with the hooks off (`nograb.so` still loaded). **Console** | **Done**: after 4 the [watchdog](#the-watchdogs) goes to safe mode at once (no `nograb.so`); the boot counter starts the scope in safe mode after 3 failed starts; safe mode by hand |
| B6 | phoenix crashes again and again (stock phoenix, for example damaged UI settings) | as B5 | Detected, then given up. Reset the UI settings: `dsomod_menu` stick file → Tools → Reset scope UI settings, or the factory reset daemon. **No tools** | **Done**: boot menu F5 (Reset scope UI settings), no stick needed. Planned: also in the dsomod menu (item 5) |
| B7 | phoenix hangs: still running, but no longer draws or reads keys | | Not detected. Power-cycle. **No tools** | **Done**: the [watchdog](#the-watchdogs) sees a main thread that has not worked for `HANG_SECS` (60 s), ends phoenix and restarts it; hangs count as failures (hooks off, then safe mode). Tested in the emulator with `SIGSTOP` |
| B8 | A settings file is damaged or missing | dsomod's settings (`KEY=VALUE`): bad lines are skipped, missing keys and files give defaults. phoenix's own UI settings (`/data/setup/last.pho`, `/dso/etc/aslf/`): phoenix can hang at the logo (forum reports) | dsomod: prevented, to be tested for every file (item 6). phoenix's: **No tools** (B6) | **Done** for dsomod's files: all 18 tested full of garbage and empty; the scope starts normally, with the hooks, and nothing crashes ([tests](#a-damaged-start-script-damaged-settings-a-pulled-stick)) |
| B9 | The flash (UBIFS) is full | Writes fail. `conf_save` keeps the old file; files written in place are cut short. phoenix's Update copies the `.upk` to `/dso/var/run` and unpacks it there, so it needs about four times the package size (measured in the emulator: 14 MB for the 3.6 MB of 0.16.0; the 6.1 MB of 0.15.0 did not fit into 21.7 MB); when that fails, it says `Updated Failed! Error code is -5` and the leftovers stay. While `/dso/var/run/package` exists the watchdog believes an update is running and no longer restarts phoenix | Not handled. **Console** to delete files | **Done**: `S04dsomod-boot.sh` removes a stale `/dso/var/run` at every start; the main package is packed twice since 0.16.0 and so much smaller ([how](mods-and-packages.md#how-mkpkgsh-packs-a-mod)); it checks the free space before it changes anything and stops with nothing changed. The kernel packages check the stick and the flash for the kernel backups, the modules of the firewall kernel and the saved kernel; gencal checks `/cache` ([one package at a time](#one-package-at-a-time-and-the-board-check)) |
| B10 | Out of memory (64 MB, no swap) | The kernel's OOM killer ends the largest process, usually phoenix | Detected: the watchdog restarts phoenix. If the OOM killer ends `dsomod watch`, there is no watchdog any more | **Done**: `dsomod watch` runs with `oom_score_adj` −900, so the kernel ends other programs first; phoenix, dbus and the menu it starts keep 0 ([the watchdogs](#the-watchdogs)) |
| B11 | A dsomod daemon hangs (`dsomod watch`, `web`, `scpi`, `usbkeys`, `dsomod-net`) | They are separate processes; phoenix keeps working. A hung `dsomod watch` means no watchdog and no menu hotkey | Not detected. Power-cycle. **No tools** | Documented; the watchdog's own loop is kept small |
| B12 | A boot script blocks (`rcS` waits for each script in turn, and phoenix is started by `S31local.sh`) | Everything after the blocked script, phoenix included, never starts | dsomod's own scripts start their programs in the background, except `S30usbnet.sh` (quick `configfs` writes). WiFi, NTP and USB devices are handled in the background (`dsomod-net daemon`, mdev). No guard against a script that blocks. **Console** | **Done**: `dsomod-boot monitor` stops a start script that runs for longer than `BOOT_STEP_MAX` (90 s); tested with a script that never ends |
| B13 | The USB stick is pulled during a write | The stick's FAT file system can be damaged; the scope's flash is not touched. The Update menu copies the package to `/dso/var/run` before it runs it. A restore reads the backup while it writes | Install: prevented. Restore: a half-done restore (FAILED) is possible; the copy made before it is on the stick. **No tools** if phoenix still runs | **Done**: the restore unpacks its files beside the scope's and switches them only when all are unpacked, so a pulled stick changes none of them; a backup archive it cannot read stops the restore instead of skipping the item. The backup reads its files back and says "NOT complete" (exit 1) when a write failed. Tested ([tests](#a-damaged-start-script-damaged-settings-a-pulled-stick)) |
| B14 | A package for another model | dsomod's packages hold the same phoenix 20250418 for the DSO2C10, 2C15, 2D10 and 2D15. A `dso3kb_` package built for a different Hantek series would replace phoenix and the FPGA bitstream | dsomod's installer checks nothing. Other people's packages: phoenix's Update runs any `dso3kb_*.upk`. **Console** or **FEL** | **Done**: every dsomod package refuses a board that is not a suniv DSO2000 with its flash layout, and a model other than the DSO2C10, 2C15, 2D10 or 2D15, before it writes anything ([the board check](#one-package-at-a-time-and-the-board-check)). Other people's packages: not covered |
| B15 | Two installers at once | phoenix's Update menu runs one package at a time, and the dsomod menu stops phoenix before restore or gencal. Package scripts started by hand from a console are not locked against each other | Not prevented, but needs a console to happen | **Done**: one lock for every package, for `restore.sh`, `gencal.sh` and `backup.sh`, and for the commands that write the flash or the EEPROM. A package waits up to 10 minutes for the one before it and changes nothing when it gives up ([one package at a time](#one-package-at-a-time-and-the-board-check)) |
| B16 | Power cut during the uninstall package | as B3, B4 and U8 (`/dso/app/app`, `/etc/inittab`, `/etc/mdev.conf`, `/etc/passwd`) | as there | **Done** for the files as B3, B4 and U8; the font mod keeps its synced stock copy and never puts back an empty one. Power-cut test: goal 1.6 of the [roadmap](ROADMAP.md#goals-by-priority) |
| B17 | Power cut during the restore package | `settings`, `identity`, `calibration`: half-written files in `/cache` or `/data`; `app`: as B1; `eeprom`: only differing bytes are written, and the serial number bytes do not differ for this scope, so a second run is allowed; `kernel`: as U1 | Run the restore again (the copy made before it is on the stick). **No tools** while phoenix runs; `app`: **Console** | **Done**: `settings`, `identity`, `calibration` and `app` go in through the [file switch](#the-file-switch): old or new files, never half-written; the next start or the next restore run finishes a cut switch. `dtb` as U5, `kernel` as U1 |
| B18 | Power cut during the gencal package | A half-written `/cache/dds_calbration.dat` or EEPROM bytes 0xDC..0xEF: the generator's level is wrong | Run gencal again. **No tools** | none |
| B19 | Power cut during the backup package | The backup only reads the scope | Prevented | none |

### Stuck in a loop

| # | What goes wrong | What happens | Before | Safety work |
|---|---|---|---|---|
| L1 | The same crash at every start (B1, B2, B5, B6, a boot script that crashes the kernel) | Every start fails the same way; a power-cycle changes nothing | Not detected across starts. **Console** | **Done**: the [boot counter](#the-boot-counter): after 3 starts in a row that did not reach "phoenix up and stable", a safe mode start; if that fails too, all mods off. Tested with power cuts in the emulator |
| L2 | Overclocking that crashes | `dsomod oc boot` marks a pending overclock; a start that does not stay up for `STABLE_SECS` turns it off at the next start | Detected, reverts itself. `DISABLE_OC` on a stick also turns it off. **No tools** | **Done**: the overclock waits for the boot counter's confirmation of the start; a new setting gets 3 trial starts (a stability test, then 10 minutes); a failed test puts the stock clocks back at once ([README](OVERCLOCKING.md#overclocking-safe-limits)) |
| L3 | phoenix restarts again and again | The watchdog gives up after 4 quick deaths | Prevented (it stops) | **Done**: after 4 failures safe mode at once (no `nograb.so`); it gives up only after 2 more there |
| L4 | A reboot loop caused by a reboot from software (the factory reset daemon, an optional hardware watchdog, a kernel panic reboot) | | The reset daemon reboots once after 3 quick power cycles | **Done**: every start is counted, so a reboot loop ends in safe mode, then all mods off. The optional [hardware watchdog](#the-watchdogs) starts only after a confirmed start, so its restarts cannot follow each other quickly |

## Not covered, and why

- **Anything that breaks the kernel or device tree partition while it is being written
  (U1, U5).** U-Boot has no second kernel and its environment cannot be changed, so the
  scope cannot fall back by itself. For the kernel, the
  [kept kernel](#booting-the-kept-kernel) can be booted by hand on the UART, which means
  opening the case. For the device tree, and without a UART, only FEL helps, and FEL may
  not know newer scopes' flash chip.
- **Packages from other people (B14).** phoenix runs every `dso3kb_*.upk` as root.
- **Hardware faults** (a dead flash chip, a failed FPGA) are outside dsomod.

## Worst-case tests

The power-cut tests of the boot guard are in `tests/safety/safety.py`; the tests of
goal 1.6 of the [roadmap](ROADMAP.md#goals-by-priority) are there too.

### The main package's file switch

`tests/safety/safety.py switch` stages 20 files with `dsomod-switch`, holds the switch
after 7 renames and cuts the power there (`podman kill`): after the next start all 20
files are the new ones and no `.dsomod-new` file is left. A second power cut right after
the staging, before the switch: all 20 files are the old ones, the staged ones are
removed. Both are logged.

**Tested in the emulator only, 2026-12-09:** 9 of 9 checks pass. The 0.9.0 main package
was also installed over 0.8.0 from a console with the new installer: 20 files written,
562 already the same (all of Hantek's), the next start confirmed, every hook on.

### One package at a time and the board check

`tests/safety/pkgguard_test.sh` (as root, in the emulator) holds the lock from one shell
and checks that a second taker and `kernel flash`, `dtb flash`, `eeprom-write` and
`rootfs apply` are refused; that a killed holder's lock is taken over and logged; that
commands run by the holder go on; that a waiter gets the lock when the holder ends and
gives up after its time. It then shows `dsomod preflight` other boards by bind-mounting
small files over `/proc/mtd`, the device tree's `compatible` and `/cache/system.inf`: a
foreign model, no model, a renamed, resized or missing partition, another SoC.

**Tested in the emulator only, 2026-12-09:** 34 of 34 checks pass. The packages, run in
the emulator as the updater runs them, with a folder as the USB stick:

- the restore package while a console held the lock for 25 s: phoenix kept running and
  nothing was stopped while it waited; then it ran (plan written) and rebooted;
- the gencal and network kernel packages with a foreign model in `system.inf`: refused,
  nothing written, the kernel partition's checksum unchanged;
- the network kernel package with a 2 MB stick: "not enough room on /mnt/udisk",
  nothing written;
- the main package: board check passed, installed (3 files written, 579 the same).

### The kept device tree and the restore's files

Tested in the emulator only, 2026-12-09; the steps are in
[RESTORE.md](RESTORE.md#tests) ("The kept device tree and the file switch"): the copy
of the device tree, a damaged tree written back from it, the restore's files through
the switch, and a restore stopped in the middle of its switch and finished by the next
run. A real power cut during a restore was not tried; the switch itself was cut with
the power above.

### A damaged start script, damaged settings, a pulled stick

`tests/safety/safety.py` (the emulator must run with `USB=1` for `usbpull`):

- `app`: phoenix's start script `/dso/app/app` emptied, then cut after 200 bytes (the
  variable that names phoenix is still in it, the line that starts it is not), each
  followed by a power cut. The old check passed the cut-short script, and phoenix never
  started; it now looks for the start line and runs `sh -n`.
- `conf`: `tests/safety/conf_garbage.sh` fills all 18 of dsomod's settings files
  (`/etc/dsomod/*.conf`, the boot counter, the USB network address, the web password and
  a `menu.d` file) with bytes taken from `/bin/busybox`, then empties them. After each
  round: the start is confirmed and normal (no safe mode), phoenix runs with the hooks
  and is not restarted for 40 s, `dsomod watch` runs, 12 dsomod commands and the dsomod
  menu run without a crash, the clocks stay at stock, the kernel log has no crash.
- `usbpull`: a full backup is made on the stick with a 12 MB file added to `/data`, the
  scope's settings are changed, and the restore package's steps run with
  `RESTORE=settings calibration`; the stick is pulled as soon as the restore unpacks.
  Then a full backup runs and the stick is pulled after 25 s.

**Tested in the emulator only, 2026-12-09:** `app` 8 of 8, `conf` 25 of 25, `usbpull` 10
of 10 checks pass. With the stick pulled the restore said "none of the files of settings
calibration was changed" and FAILED; every file was as before and no switch was left
pending. The backup said "the backup is NOT complete", named the parts it could not
write and ended with exit code 1; phoenix ran on, and the stick mounted again when it
was put back.

Found by these tests and fixed: the cut-short start script above; a restore whose stick
was pulled read the backup's file list as empty, skipped the calibration as "not in the
backup" and reported success; a backup whose writes failed said "Done".

A real power cut while the main package installs was not repeated here: the switch's
test above cuts the power in the middle of it.

### The mods' edits of system files

`tests/safety/sysfiles_test.sh` runs the real install and uninstall scripts of
`10-usb-console`, `70-network` and `40-small-english-font` with every path moved under a
temporary folder. It checks that each file is changed as it should be and keeps its
mode, that no `.new` file is left, that a second install changes nothing, and that an
edit is refused when the result would be wrong: an `inittab` without its `::sysinit:`
lines, or an empty stock font copy.

**Tested on the PC and in the emulator (BusyBox), 2026-12-09:** 19 of 19 checks pass. The
scripts from before this change fail two of them (a damaged `inittab` is replaced; an
empty font copy is put back).
