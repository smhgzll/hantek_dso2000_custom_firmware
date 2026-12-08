# Compatibility

The release's `compatibility.json`, next to the packages, holds the same facts in a form
scripts can read ([`scripts/release_files.sh`](../workspace/custom_fw/scripts/release_files.sh)).

## Scope models

| Model | Supported | Tested on a real scope |
|---|---|---|
| DSO2C10 | yes | no; the emulator models a DSO2C10 |
| DSO2C15 | yes | no |
| DSO2D10 | yes | no |
| DSO2D15 | yes | yes, one unit (PCB 003.002.001) |

All four use the same firmware (Hantek's family name `dso3kb`). The D models have the
signal generator, so generator features will only work on them.

## Scope firmware

| Part | Needed | Notes |
|---|---|---|
| phoenix + libanolis | **20250418** (installed by the main dsomod package) | SHA-256 in [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md) |
| FPGA bitstream | FW 3209, from 20240326 (the 20250418 update ships the same file) | installed with phoenix |
| Kernel | stock 5.2.0-licheepi-nano (#127 or #156) for the main package; the dsomod network kernel for anything that uses the network | the stock kernel has no TCP/IP |
| U-Boot | stock (the tested DSO2D15 has 2018.01, built 2023-06-12) | loads only the first 3 MiB of the kernel partition, so a kernel must stay under 3 MiB |

With any other phoenix build:

* the color and SCPI hooks check phoenix's code and switch themselves off;
* the menu items use exported libanolis functions only and may work, but are untested;
* the main package always installs 20250418, so this only happens if something else
  replaces phoenix afterwards.

The 20250509 package that circulates on 4PDA is a full backup of one person's scope, not
an update. dsomod refuses to use it as a base.

## SPI NAND chips

The network kernel knows the same 15 SPI NAND chips as Hantek's kernel #156, including
**GD5F1GQ5UExxG (ID 0x51)**, which kernel #127 and older dsomod network kernels do not know.
A kernel without the right chip does not boot. The package build refuses a network kernel
that lacks any of the 15 chips.

## USB devices

The scope has one USB controller, used either as host (front USB-A port) or as device
(USB-B port to a PC). WiFi, USB Ethernet, keyboards and mice need it as host; network over
the back port (`USB_NET`) uses it as device.

| Device | Driver | Status |
|---|---|---|
| TP-Link TL-WN722N **v1** (Atheros AR9271) | ath9k_htc | **works on a real DSO2D15** (client) |
| Ralink/MediaTek RT5370 | rt2800usb | emulator only (real dongle passed through to QEMU: detected, scans) |
| Realtek RTL8188CUS, RTL8192CU, RTL8192EU, RTL8723AU, RTL8723BU | rtl8xxxu | not tested (0.5.0: the driver and firmware are installed and load; no dongle tried). Some RTL8188CUS/8192CU IDs are left out of kernel 5.2's driver |
| MediaTek MT7601U | mt7601u | not tested (0.5.0: installed, loads; no dongle tried) |
| TP-Link TL-WN722N v2 / v3, TL-WN725N (Realtek RTL8188EUS) | — | **does not work**: kernel 5.2 has only a staging driver that needs a different network kernel |
| USB Ethernet: ASIX AX88xxx, AX88179, Realtek RTL8152/8153, CDC Ethernet | asix, ax88179_178a, r8152, cdc_ether | emulator only (QEMU usb-net = CDC Ethernet) |
| USB stick (FAT) | usb-storage | works (updates and backups use it) |
| USB hub | hub | emulator only (QEMU usb-hub with stick and network) |
| USB keyboard, mouse | usbhid (stock kernel) | emulator only (QEMU usb-kbd, usb-mouse; [USB_INPUT.md](USB_INPUT.md)) |
| USB logic analyzers with the Cypress FX2: `0925:3881` (Saleae Logic clones), `08a9:0014` (USBee AX clones), `04b4:8613`, `1d50:608c` | usbfs (`dsomod la`, fx2lafw firmware loaded by dsomod) | a real `0925:3881` clone works on a PC (every rate up to 24 MHz) and passed through to the emulator; not yet on a real scope; the other IDs not tried ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) |
| PC on the back port, network (`USB_NET=ecm` / `rndis`) | ECM / RNDIS gadget (network kernel) | not tested with a PC; not together with the USB serial console (turning one on turns the other off) |

Adding another driver: [adding-drivers.md](adding-drivers.md).

## Software on the scope

glibc 2.23, busybox, dropbear 2017 (no ed25519 keys), wpa_supplicant 2.6, hostapd. dsomod
programs are linked statically. `nograb.so` must not use any glibc symbol newer than
2.23; the build checks this.

## Checking a scope

From the USB console or SSH:

```sh
cat /proc/version                  # kernel build (#127, #156, or the dsomod network kernel)
sha256sum /dso/app/phoenix         # compare with PHOENIX_HOOKS.md
lsusb 2>/dev/null || ls /sys/bus/usb/devices
dsomod native usb                  # the same list in one line
```
