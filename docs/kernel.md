# The network kernel

This page explains why dsomod replaces the scope's kernel, how the new kernel is built
from Hantek's source, how the kernel package writes it to the scope, and how to get the
original back. Paths are inside `workspace/custom_fw/` unless they start with `/` (a path
on the scope).

> [!WARNING]
> Writing the kernel partition is the riskiest thing dsomod does. If the scope cannot
> boot the new kernel, recovery needs a PC and FEL mode, and it may not work on newer
> scopes (see [If the scope does not boot](#if-the-scope-does-not-boot)). Test every
> kernel in the emulator with your own scope's backup first ([emulator.md](emulator.md)).

## Why the kernel had to change

Hantek's kernel (Linux 5.2.0-licheepi-nano) is built without TCP/IP:
`# CONFIG_INET is not set`, and there is no network device or wireless support either.
`CONFIG_INET` can only be built into the kernel, not added as a module. So WiFi, SSH, the
web UI and network SCPI all need a new kernel image.

Everything else stays: the boot loader, the device tree (DTB), the root file system and
Hantek's own kernel modules. The new kernel is built from Hantek's published source with
Hantek's configuration, so it drives the hardware the same way.

## How the scope boots

The scope's U-Boot has its settings built in; they are not stored on the flash, so they
cannot be changed. Its boot command is:

```text
spi_nand probe 0 40000000; spi_nand read 80500000 f00000 300000; ...; bootm 80500000 - 80c00000
```

What follows from this:

- The kernel partition (`mtd3`, named `kernel`) starts at 0xF00000 in the SPI NAND and is
  6 MiB long. **U-Boot reads only its first 3 MiB (0x300000 bytes).** A larger kernel is
  cut off and fails U-Boot's checksum test, and the scope does not boot.
- U-Boot does not skip bad blocks while reading. A bad block in those 3 MiB stops the
  boot.
- dsomod uses the other 3 MiB for a kept copy of a kernel that booted
  ([RECOVERY.md](RECOVERY.md#booting-the-kept-kernel)). It can be booted from U-Boot's
  prompt on the internal UART.
- The kernel must be a uImage: ARM, Linux, type kernel, not compressed by U-Boot, load
  and entry address 0x80008000.
- The DTB comes from its own partition (0xD00000). dsomod does not touch it.

Kernels found on scopes and in Hantek's tools:

| Build | Date | Where | Notes |
|---|---|---|---|
| #127 | 2021-04-30 | older scopes; Hantek's platform-tools `images/uImage` | 3,071,480 bytes, gzip |
| #146 | 2023-06 | a 2023 flash dump | adds the GigaDevice GD5F1GQ5UExxG NAND |
| #156 | 2024-01-02 | current scopes | same as #146 for this purpose |

Newer scopes use the GD5F1GQ5UExxG flash chip. A kernel that does not know it cannot read
the root file system on those scopes, and they stop at boot with a kernel panic. #127 and
the kernel in Hantek's GPL source (2022) do not know it; patch 0001 below adds it.

## Source and tools

- **Source:** Hantek's GPL release `SourceCode.rar`, which contains
  `linux_220412.tar.gz` (Linux 5.2.0-licheepi-nano with Hantek's `.config`) and
  `drive.tar.gz` (sources of Hantek's own drivers). Put them where the README says
  ("Building from source", step 3).
- **Compiler:** the `dsomod-env` container (`workspace/toolchain/Containerfile`): Debian
  with `arm-linux-gnueabi-gcc` 12. Hantek built the original with gcc 5.4. Two flags make
  the old tree build with gcc 12: `HOSTCFLAGS=-fcommon` (the 5.2 device tree compiler
  needs it) and `KCFLAGS=-Wno-error`.

## Building

```sh
cd workspace/custom_fw
make kernel                # runs kernel/build.sh net in the container; JOBS=8 for 8 jobs
```

`kernel/build.sh net` does this:

1. On the first run, unpacks the source to `kernel/build/linux/`, keeps Hantek's
   `.config` as `kernel/build/hantek.config` and cleans the tree (Hantek's tarball
   contains old build output).
2. Applies `kernel/patches/*.patch`. A patch that is already in the tree is skipped.
3. Writes the boot logo (`kernel/boot_logo.py`, see below).
4. Copies `kernel/certs/*.hex` into `net/wireless/certs/` (see "Configuration").
5. Starts from Hantek's `.config`, merges `kernel/device.config` and `kernel/net.config`
   into it, and runs `olddefconfig`.
6. Checks that every line of the fragments took effect. A `=y` or `=m` that Kconfig
   dropped (usually a missing dependency) prints `note: '...' not applied`. An `=n` that
   is still on stops the build.
7. Builds `zImage`, the modules and the device trees in `kernel/build/out-net/`.
8. Makes `arch/arm/boot/uImage` with load address 0x80008000 and the name
   `Linux-5.2.0-licheepi-nano+net`. The `+net` suffix tells the on-device flasher that
   this is a dsomod kernel.
9. Stops with an error if the uImage is larger than 3 MiB; otherwise it prints the
   spare space.

`kernel/build.sh stock` builds Hantek's configuration with only `device.config`, into
`kernel/build/out-stock/`. It is never installed; it is used to check the compiler and
for the ABI check below.

The build tree takes about 1.3 GB.

## Configuration

`kernel/device.config` applies to both builds. It brings the GPL `.config` closer to the
kernel that actually runs on the scope. Comparing the strings in the scope's kernel with
a build of the GPL configuration showed two differences: the suniv DMA engine and the
suniv audio codec. The scope's DTB has no node for either, so they can never start on
this board. Turning them off changes nothing and saves space:

```text
CONFIG_DMA_SUN4I=n
CONFIG_SND_SUN4I_CODEC=n
```

`kernel/net.config` adds the network parts:

| Group | Options | Built as |
|---|---|---|
| TCP/IP | `INET`, `IP_MULTICAST`, `NETDEVICES`, `NET_CORE`; no IPv6 | built in |
| WiFi stack | `WIRELESS`, `CFG80211`, `MAC80211` (Minstrel rate control), `RFKILL` | modules |
| WiFi drivers | `ATH9K_HTC` (AR9271), `RT2800USB` with `RT53XX` and `RT55XX` (Ralink RT5370, RT5572), `RTL8XXXU`, `MT7601U`, `MAC80211_HWSIM` (emulator tests) | modules |
| USB Ethernet | `USB_USBNET`, `USB_NET_AX8817X`, `USB_NET_AX88179_178A`, `USB_RTL8152`, `USB_NET_CDCETHER` | modules |
| USB cameras | `uvcvideo`, `videodev`, `videobuf2` and dsomod's own `dsomod_usbfifo` | modules, built beside the kernel by `kernel/build_cam.sh` without a change of its configuration (uvcvideo with [a patch](CAMERA.md#fewer-packets) that asks for fewer packets), so they load into the network kernels that are already on scopes ([CAMERA.md](CAMERA.md)) |
| Network over the back USB port | `USB_CONFIGFS_RNDIS`, `USB_CONFIGFS_ECM` | modules |
| WPA2 crypto | `CCM`, `GCM`, `CMAC`, `AES`, `ARC4`, `ECB` | built in |
| Size | `KERNEL_XZ` | |

Not all of these modules go onto the scope. `kernel/stage_modules.sh` picks the ones
that are shipped ([adding-drivers.md](adding-drivers.md)).

The WiFi stack checks the signature of the regulatory database (the per-country channel
and power rules). Since 2024 that database is signed with a key that Linux 5.2 does not
know. `kernel/certs/wens.hex` is the upstream Linux file with that key; `build.sh` adds
it to the tree.

## Patches

**`0001-spinand-gigadevice-GD5F1GQ5UExxG.patch`** adds the GD5F1GQ5UExxG flash chip
(device ID 0x51) exactly as Hantek added it in #146 and #156: a copy of the
GD5F1GQ4UExxG entry with the new ID. Without it, the network kernel would not boot on
newer scopes.

**`0002-drm-fb-helper-boot-logo-bounds.patch`** and **`kernel/boot_logo.py`** fix the
boot logo. Hantek changed `drm_fb_helper.c` so that the kernel copies a built-in logo to
the screen until phoenix starts. The copy is 768,000 bytes (800 × 480, 16-bit colour),
but the `drivers/gpu/drm/logo.h` in the GPL source is a blank 320 × 240 image of 153,600
bytes. The rest of the copy came from whatever kernel data followed, and showed as snow
at boot.

- `boot_logo.py` takes the real logo from your stock kernel
  (`workspace/extracted/dumps/hantek-kernel-156/uImage`) and writes `logo.h`. If that
  file is missing, it uses the 800 × 480 `logo_hantek.h` from the source tree.
- `LOGO=dsomod` (`make kernel LOGO=dsomod`, or `kernel-fw`) uses dsomod's own picture
  instead ([BRAND.md](BRAND.md#what-the-screen-shows-before-the-splash)). Build once more
  without it to get Hantek's logo back.
- The patch limits the copy to the size of the logo and fills the rest of the screen
  with black.

## The 3 MiB limit

The first network kernel, gzip-compressed like Hantek's, was 3,451,008 bytes. It would
not have booted: U-Boot reads only the first 3 MiB, so its checksum test fails. With `CONFIG_KERNEL_XZ=y` the same
kernel is about 2.48 MB, which leaves about 650 KB spare. The kernel unpacks itself
before it starts, so U-Boot does not need to know about XZ.

Keep new options as modules (`=m`) where you can: modules live in the root file system
and do not count against the 3 MiB.

## Hantek's own modules still load

At start-up the scope loads three of Hantek's kernel modules from the root file system:
`spi-fpga-tn652` (the measurement FPGA), `fpga_i2c_kb` (the front panel) and `usbtmc`.
They are built for Hantek's kernel, so the network kernel must offer them exactly the
same interface.

`kernel/abi_check.sh` checks this. It builds each module's source (from `drive.tar.gz`;
`usbtmc` from the kernel tree) once against the stock build and once against the network
build, and compares the machine code and the size of `struct module`:

```sh
make shell                    # in workspace/custom_fw: shell in the build container
./kernel/build.sh stock       # once, if kernel/build/out-stock does not exist
./kernel/abi_check.sh
```

Each module prints `[SAME] ...: identical object code` or `[DIFF] ...`. All three are
identical. The version magic of both kernels is `5.2.0-licheepi-nano mod_unload ARMv5`
and symbol versioning (`MODVERSIONS`) is off, so the modules load without changes.
Run the check again whenever you change `net.config`.

## Modules for the 70-network mod

`make net-modules` (part of `make` when `70-network` is in `MODS`) runs
`kernel/stage_modules.sh`, which:

1. installs the network build's modules into a temporary folder;
2. picks the modules in its `WANT` list and everything they depend on, according to the
   full build's `modules.dep`;
3. copies them to `build/generated/70-network/lib/modules/<release>/`;
4. runs `depmod -e -F System.map` on that set and stops if any symbol is missing;
5. adds the firmware (`ath9k_htc/htc_9271-1.4.0.fw`, `rt2870.bin`), the regulatory
   database with its signature, and the licence files from `kernel/dl/firmware/`.

`mkpkg.sh` merges `build/generated/70-network/` into the mod, so the main package
installs the modules. The modules and the kernel image must come from the same build:
after `make kernel`, rebuild and install both packages.

## The kernel packages

`make kernel-upk` builds `out/dso3kb_dsomod_kernel_net.upk` (writes the network kernel)
and `out/dso3kb_dsomod_kernel_stock.upk` (writes the original kernel back).

### Checks at build time

`scripts/mkpkg.sh` refuses to build the network package if:

- the kernel does not contain all 15 SPI NAND chips that Hantek's #156 knows (a patch
  did not apply);
- the uImage header or data checksum is wrong;
- the type fields are not ARM / Linux / kernel / uncompressed, or the load and entry
  addresses are not 0x80008000;
- the image is larger than 3 MiB;
- the name does not start with `Linux-5.2.0-licheepi-nano`, or has no `+` (a dsomod
  kernel always has one, the stock kernel never).

### What happens on the scope

`templates/do_update_kernel.sh` stops phoenix and runs `dsomod kernel flash`
(`src/dsomod/kflash.c`):

1. **No USB stick, no install.** The backup goes to the stick, so the package refuses to
   run without one. (The package took the package lock before it stopped phoenix.) Then
   it checks the board, the flash layout and the model, 4 MB free on the stick, and room
   on the flash for the firewall kernel's modules and the saved kernel
   ([RECOVERY.md](RECOVERY.md#one-package-at-a-time-and-the-board-check)).
2. Finds the partition named `kernel` in `/proc/mtd`. It must be NAND, writable, and
   6 MiB.
3. Checks the new image again (the same checks as at build time).
4. Refuses if the 3 MiB that U-Boot reads contain a bad block.
5. Refuses if the current kernel is not a valid uImage, unless the kept kernel (step 7)
   is valid: that is the case after booting the kept kernel from the UART, and then the
   damaged kernel gets no backup. If the current kernel is already the same image, it
   reports "already installed" and stops.
6. Backs up the current kernel, and reads each backup back to check it:
   - every time to the stick: `dsomod_backup/kernel/<serial>_<date>_kernel.uImage`;
   - once to the scope: `/data/dsomod/kernel_orig.uImage` (or
     `/etc/dsomod/kernel_orig.uImage` if `/data` is not mounted). This copy is not made
     when the running kernel is already a dsomod kernel, so it always holds the original.
7. Keeps a kernel that booted in the upper 3 MiB of the partition, which U-Boot does not
   read. Once the scope's own kernel is there, it stays; otherwise the kernel being
   replaced is copied there and read back. If the copy fails, the install goes on without
   it. See [RECOVERY.md](RECOVERY.md#booting-the-kept-kernel).
8. Erases the 3 MiB, writes the new image, reads it back and compares it byte by byte,
   then checks its checksum.
9. If anything fails, it tries once more. If that fails too, it writes the old kernel
   back.
10. Ignores interrupt and hang-up signals while it writes.

The result is shown on the screen and saved as `dsomod_kernel.log` on the stick and
`/etc/dsomod/kernel_install.log` on the scope:

| Code | Message | State of the scope |
|---|---|---|
| 0 | OK - network kernel installed | New kernel written and verified. `/etc/dsomod/kernel` records it. The scope reboots |
| 1 | REFUSED | Nothing was written. The scope reboots |
| 2 | FAILED - the previous kernel was restored | The old kernel is back and verified. The scope reboots |
| 3 | CRITICAL | The partition may be damaged. The scope **does not** reboot: it is still running from RAM, and the scope application comes back so you can run the update or the stock kernel package again. Do not switch it off |

### Going back to the original kernel

`dso3kb_dsomod_kernel_stock.upk` writes the first kernel it finds from this list, with
the same flasher and checks:

1. `/data/dsomod/kernel_orig.uImage` (saved by the network kernel package);
2. `/etc/dsomod/kernel_orig.uImage`;
3. `dsomod_kernel_orig.uImage` on the USB stick (copy one of your
   `dsomod_backup/kernel/*.uImage` there under this name);
4. the kernel inside the package, which is the `hantek-kernel-156/uImage` you supplied at
   build time.

After a successful write it deletes the copy on the scope; the backups on the stick
stay.

## The firewall kernel

`make kernel-fw` builds a third kernel and its package, `dso3kb_dsomod_kernel_fw.upk`: the
network kernel plus `kernel/fw.config`:

* netfilter with iptables' filter table, connection tracking and the matches dsomod's
  firewall uses, as modules. The scope's root file system already has iptables 1.6.1
  (`xtables-multi`) and its extensions.
* the staging driver `r8188eu` for RTL8188EU(S) WiFi dongles (TL-WN722N v2/v3, TL-WN725N
  v2/v3), with `rtlwifi/rtl8188eufw.bin` from linux-firmware. It needs wireless
  extensions, which can only be built into the kernel.

It is built only on request (not by `make` or `make kernel-upk`) and installed only by its
own package. Nothing in it is active by default: the packet filter stays off until
`FIREWALL=1` ([SECURITY.md](SECURITY.md#the-firewall)), and `r8188eu` loads only when
`DRIVERS=` in `dsomod_wifi.txt` names it.

### Its own module set

Both additions change structures the network modules use (`struct net`,
`struct net_device`), so no module built for the network kernel may be loaded into the
firewall kernel. Both kernels keep the release `5.2.0-licheepi-nano`, which Hantek's
modules check. The build host tells them apart: `/proc/version` reads `(root@dsomod-fw)`
for the firewall kernel, and its uImage is named `Linux-5.2.0-licheepi-nano+fw`.

* `kernel/stage_modules.sh fw` stages the firewall kernel's set: 44 modules (the network
  set's drivers built again, the netfilter modules, `r8188eu`, and `crc32c_generic`, which
  connection tracking asks for by name), for `/lib/modules/dsomod-fw/<release>`.
* `/etc/init.d/S01kmodset.sh` (in 70-network, and in the package) runs before mdev loads
  drivers. With the firewall kernel it mounts that set over `/lib/modules/<release>` (a
  bind mount). Without the set it mounts an empty folder there, so nothing built for the
  network kernel is loaded. With any other kernel it does nothing.
* `dsomod-net` loads no drivers on the firewall kernel while nothing is mounted there.
* 70-network's `preinstall.sh` and `uninstall.sh` unmount the set first: the main package
  then writes the network kernel's modules to their own folder, never into the set.
* busybox's `mountpoint` does not see a bind mount within one file system, so these
  scripts look in `/proc/mounts`.

`./kernel/abi_check.sh fw` builds Hantek's three modules against the stock and the
firewall kernel: all three identical (2026-12-09).

### Its package

`dso3kb_dsomod_kernel_fw.upk` runs the network kernel's steps ([above](#what-happens-on-the-scope))
with one more first: it copies its files (the module set, the RTL8188EU firmware, its
licence and a copy of `S01kmodset.sh` in `/usr/share/dsomod-fw/`, `S01kmodset.sh`) to the
root file system and checks each against the package's MD5 list. If that fails, the
previous set is put back and nothing is written (code 1). Then it writes the kernel; when
that kernel is already there, only the files are updated. `/etc/dsomod/kernel` then starts
with `fw`.

`mkpkg.sh kernel-fw` refuses to build when the staged set comes from another build of the
kernel (the uImage's SHA-256 is kept with it), or when its `S01kmodset.sh` differs from
70-network's.

Going back: `dso3kb_dsomod_kernel_net.upk` or `dso3kb_dsomod_kernel_stock.upk`. The set
stays in `/lib/modules/dsomod-fw` (3.1 MB), unused by those kernels. The uninstall
package keeps the set and `S01kmodset.sh` while the firewall kernel is installed, and
removes the set otherwise.

### Tests (suniv emulator, 2026-12-09)

Tested in the emulator only: instance 9 with the network kernel, 0.9.0's main package
installed through the Update menu, a USB stick and USB ethernet.

* The package installed 61 files and checked them, wrote the kernel and rebooted. The
  emulator booted it (`root@dsomod-fw`); `S01kmodset.sh` mounted the set; Hantek's
  modules loaded (`spi_fpga_tn652`, `fpga_i2c_kb`, `usbtmc`, `tp_adc`, the USB console's
  `u_serial` and `usb_f_acm`); `dsomod-net` loaded its eight drivers from the set, and the
  wired network came up.
* The first run found two faults, both fixed: `nf_conntrack` did not load (`libcrc32c`
  needs `crc32c_generic`, which only `modules.softdep` names, and busybox's modprobe does
  not read that file), and `mountpoint` did not see the bind mount.
* The main package installed again while the firewall kernel ran: `preinstall.sh`
  unmounted the set, which kept its modules and its `modules.dep` (same MD5); after the
  reboot it was mounted again.
* The firewall kernel package run again with the set mounted: the set was replaced,
  "this kernel is already installed - nothing to do", code 0.
* The network kernel package afterwards: back on the network kernel, nothing mounted,
  the network set loaded, `FIREWALL=unavailable`.
* Not tried: the uninstall package with the firewall kernel, an RTL8188EU dongle (the
  driver was not loaded), a real scope.

## Test before you flash

Use the suniv emulator with your own backup and your scope's flash chip. It runs
U-Boot's 3 MiB read and checksum test, and boots your scope's own NAND image, so a
kernel that would not boot on the scope does not boot there either. See
[emulator.md](emulator.md), "Testing a kernel".

## If the scope does not boot

Only the kernel partition changed, so the rest of the scope (serial number,
calibration, settings) is untouched. Writing a working kernel back is enough.

If you can open the case and have a 3.3 V serial adapter, first boot the kept kernel from
U-Boot's prompt and install a kernel package from it
([RECOVERY.md](RECOVERY.md#booting-the-kept-kernel)). Otherwise use FEL:

1. Leave the front USB port empty and connect the back USB port to a PC. Hold the key
   named in Hantek's recovery instructions while you switch the scope on and release it
   after about 2 seconds. The screen stays dark: the scope is in FEL mode.
2. On the PC you need `sunxi-fel` (from sunxi-tools) and `fastboot` on Linux, or the
   FEL/fastboot drivers on Windows. Then, from Hantek's platform-tools package (in the
   community collection linked from the README):
   ```sh
   sunxi-fel uboot images/uboot_fb.bin
   fastboot flash kernel <kernel image>
   fastboot reboot
   ```
   For `<kernel image>`, use your own backup (`dsomod_backup/kernel/*.uImage`, or the
   kernel cut out of `mtd3_kernel.bin` as in [BUILDING.md](BUILDING.md#3-add-the-files-that-are-not-in-this-repository)).

   Use a USB 2.0 port on the PC if you can: forum users report problems with USB 3.0
   ports during FEL recovery.

Platform-tools' full recovery scripts write the whole NAND, not only the kernel. After
one, the model and serial number in `/cache/system.inf` and the calibration files are
gone. The restore package puts them back from your backup ([RESTORE.md](RESTORE.md#after-a-fel-recovery)).

> [!WARNING]
> **Newer scopes (kernel #146 or #156, U-Boot from 2023):** the U-Boot files in
> platform-tools are older than the GD5F1GQ5UExxG chip and do not know it. On a scope
> with that chip the FEL route above will most likely not reach the flash. The
> platform-tools `images/uImage` is #127, which does not boot on that chip either.
> On these scopes there is no tested way back if the kernel does not boot. Only install a
> network kernel that has booted in the emulator with your own backup and the
> GD5F1GQ5UExxG model.
