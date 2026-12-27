# Adding a USB network driver

This page shows how to make another USB WiFi dongle or USB Ethernet adapter work on the
scope. Read [kernel.md](kernel.md) first: a driver change means a new kernel build, and
installing it means writing the kernel partition again.

Paths are inside `workspace/custom_fw/` unless they start with `/` (a path on the
scope).

## Before you start

Check that the device can work at all:

- **Linux 5.2.** The scope runs Linux 5.2. The driver must be in 5.2 and must list your
  device's USB ID. Drivers added to Linux later are not there, and backporting them is
  a project of its own.
- **One USB port, slow.** The front port is driven by a Mentor MUSB controller in host
  mode, using programmed I/O. It has 5 transmit and 5 receive endpoints besides the
  control endpoint. A device that needs more endpoints will not work. Expect a few
  Mbit/s at most.
- **Power.** How much current the front port can supply is not known. The AR9271 draws
  about 250–300 mA while transmitting and works.
- **Firmware.** Many WiFi chips need a firmware file. Its licence must allow you to
  redistribute it, because the package ships it.
- **Size.** Build the driver as a module (`=m`). Modules live in the root file system.
  A built-in driver (`=y`) makes the kernel image bigger, and the image must stay
  under 3 MiB ([kernel.md](kernel.md#the-3-mib-limit)).

To find the driver and check the USB ID, search the kernel source after one
`make kernel` (the source is unpacked to `kernel/build/linux/`). For a Ralink RT5370
with ID `148f:5370`:

```sh
grep -rn "0x148f, 0x5370" kernel/build/linux/drivers/net/wireless/
#  .../ralink/rt2x00/rt2800usb.c:1120:    { USB_DEVICE(0x148f, 0x5370) },
```

Open the file at that line and look above it. Some IDs sit inside an `#ifdef`: this one
is in the `#ifdef CONFIG_RT2800USB_RT53XX` block, so it is compiled in only with that
option. The `Kconfig` file in the same folder gives the driver's option name
(`config RT2800USB`) and what it depends on.

## Steps

### 1. Turn the driver on

Add the option to `kernel/net.config`, together with any menu or dependency it needs:

```text
CONFIG_WLAN_VENDOR_RALINK=y
CONFIG_RT2X00=m
CONFIG_RT2800USB=m
CONFIG_RT2800USB_RT53XX=y
```

### 2. Build the kernel

```sh
make kernel
```

Watch for `note: 'CONFIG_...' not applied` in the output. It means Kconfig dropped the
option, usually because a dependency is missing from `net.config`. The build stops if the
image grows past 3 MiB.

Run `./kernel/abi_check.sh` in `make shell` to check that Hantek's own modules still fit
the new kernel ([kernel.md](kernel.md#hanteks-own-modules-still-load)).

### 3. Ship the module

Add the module name (the `.ko` file name without the extension) to `WANT` in
`kernel/stage_modules.sh`:

```sh
WANT="cfg80211 mac80211 ath ath9k_hw ath9k_common ath9k_htc
      crc-ccitt rt2x00lib rt2x00usb rt2800lib rt2800usb
      mii usbnet asix ax88179_178a r8152 cdc_ether libphy"
```

You only need to list the driver. The script adds every module it depends on from the
build's `modules.dep`, and stops with `unresolved symbols in shipped modules` if one is
still missing.

### 4. Ship the firmware

Find the file names the driver asks for:

```sh
make shell
modinfo -F firmware $(find kernel/build/out-net -name rt2800usb.ko)
#  rt2870.bin
```

Put the file and its licence in `kernel/dl/firmware/`. Then add lines to
`stage_modules.sh` that copy the file to the path the driver asks for under
`/lib/firmware/`, and the licence to `/usr/share/dsomod-net/`. The existing lines for
`rt2870.bin` and `htc_9271-1.4.0.fw` show the pattern. The kernel looks for firmware
only in `/lib/firmware/`.

### 5. Load the module on the scope

The kernel does not load drivers by itself when a device is plugged in. `dsomod-net` does it: since
0.19.0 it looks the new device up in `modules.alias` and loads the module that knows it, if it
is a network driver (a module under `/net/`). So a driver with the right IDs needs no entry
anywhere; `stage_modules.sh` writes the lists.

`dsomod-net adapters` shows what is plugged in, the driver of each interface and the last messages.

To load a fixed list instead, for a test on one scope, add a `DRIVERS=` line to
`dsomod_wifi.txt` and import it from the stick as usual. It turns the automatic choice off, so
include all the drivers you want; commas or spaces separate the names:

```text
DRIVERS=ath9k_htc,rt2800usb,asix
```

This works only if the module is already on the scope (step 3).

### A driver newer than the kernel

Drivers that Linux 5.2 does not have, or has in an old version, are built outside the kernel's
tree by `kernel/build_netdrv.sh` and go into the adapters package:

1. Put the source as `kernel/netdrv/src/NAME.tar.xz` (unchanged files, only what is compiled),
   what makes it fit 5.2 into `patches/`, the list of objects into `kbuild/`, and origin and
   licence into [`kernel/netdrv/README.md`](../workspace/custom_fw/kernel/netdrv/README.md).
2. Add the firmware with its licence to `kernel/dl/firmware/adapters/`.
3. Name the module in the adapters list of `kernel/stage_modules.sh`.
4. `make adapters`, then `python3 scripts/adapter_ids.py > ../../docs/ADAPTER_IDS.md`.

A WiFi driver that needs a newer `mac80211` than 5.2's goes through the backports project instead:
`kernel/build_wifi6.sh` ([how](../workspace/custom_fw/kernel/netdrv/README.md#wifi-6-wifi6)).

`dsomod-net` uses the first `wlan*` interface for WiFi (set `IFACE=` to choose another),
and gives every `eth*` and `usb*` interface an address by DHCP, except the back port's
own interface when `USB_NET` is on.

### 6. Build the packages

```sh
make               # main package with the new modules and firmware
make kernel-upk    # kernel package with the new kernel
```

Every `make kernel` produces a new kernel image, and the modules are only guaranteed to
fit the image from the same build. Install both packages on the scope: the main package
and `dso3kb_dsomod_kernel_net.upk`.

### 7. Test

Test in the emulator before you install on a real scope. The suniv emulator can pass a
real USB device from your PC to the emulated scope (`HOSTUSB=<vid:pid>`, see
[emulator.md](emulator.md#a-real-usb-device-from-your-pc)). It runs the network kernel,
your modules and `dsomod-net` exactly as the scope would.

On the scope (or in the emulator), check:

```sh
dmesg | tail -30        # driver messages, firmware loading
lsmod                   # is the module loaded?
ls /sys/class/net       # did an interface appear?
dsomod-net status       # state and the last lines of /tmp/dsomod-net/log
```

## Worked example: Ralink RT5370

The RT5370 support in dsomod was added exactly this way:

1. `net.config`: `CONFIG_RT2X00=m`, `CONFIG_RT2800USB=m` and `CONFIG_RT2800USB_RT53XX=y`.
   The RT5370 IDs are only compiled in with `RT53XX`.
2. `stage_modules.sh`: `rt2x00lib rt2x00usb rt2800lib rt2800usb` in `WANT`
   (`rt2800usb` alone would be enough; the others come from its dependencies).
3. Firmware: `rt2870.bin` from linux-firmware, with `LICENCE.ralink-firmware.txt`, which
   allows redistribution.
4. `dsomod-net`: `rt2800usb` in its list of drivers (needed until 0.18.0; now it is found by its ID).
5. Test: a real RT5370 dongle passed to the emulator with `HOSTUSB=148f:5370`.

Only the TP-Link TL-WN722N v1 (AR9271) has been tested on a real scope so far.
