# Compatibility

The release's `compatibility.json`, next to the packages, holds the same facts in a form
scripts can read ([`scripts/release_files.sh`](../workspace/custom_fw/scripts/release_files.sh)).

## Scope models

| Model | Supported | Tested on a real scope |
|---|---|---|
| DSO2C10 | yes | no |
| DSO2C15 | yes | no |
| DSO2D10 | yes | no |
| DSO2D15 | yes | yes, one unit (PCB 003.002.001) |

All four use the same firmware (Hantek's family name `dso3kb`). The D models have the
signal generator, so generator features will only work on them. phoenix and dsomod take
the model from the `Model=` line of `/cache/system.inf`, so the emulator can run as any of
the four.

## Features by model

| Feature | DSO2C10, DSO2C15 | DSO2D10, DSO2D15 | Decided by |
|---|---|---|---|
| Everything that does not use the generator: hooks, menu items, themes, network, logger, Harmonics, spectrum analyzer, logic analyzer, experimental features | yes | yes | the same phoenix and FPGA bitstream on all four |
| Bode plot, curve tracer, Arb slots (menus, `dsomod bode`, `dsomod curve`, `dsomod arb`, the web page's Arb tab) | refused at once: "the DSO2C10 has no signal generator (D models only)" | yes | `Model=`. phoenix builds no Wave Gen menu on the C models (its key says "Signal source not supported"), so their items do not show there; dsomod leaves them out of its own Apps, Spectrum and System menus too (`needs = generator`, [NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#adding-an-item)) |
| Generator calibration (`dsomod gencal`) | refused | yes | `Model=` |
| Spectrum analyzer's tracking generator | refused: use an external generator | yes | `Model=` |
| Spectrum analyzer's nominal bandwidth | 100 MHz (2C10), 150 MHz (2C15) | 100 MHz (2D10), 150 MHz (2D15) | `Model=` (Hantek's data) |
| Packages | yes | yes | the package check takes these four names, nothing else |

A `Model=` that cannot be read does not stop Bode, the curve tracer or Arb (phoenix then
decides); `gencal` writes the EEPROM, so it wants a D model for sure.

**Tested in the emulator** (2026-12-13, `emu/suniv/tests/models.py`, 43 of 43 checks): for
each of the four names in turn, phoenix with nograb.so and no hook left stock, dsomod's
items in phoenix's menus, the package check, phoenix's Wave Gen key (a generator menu on
the D models only), Bode and the curve tracer started and stopped on the D models and
refused on the C models, an Arb write refused on the C models, gencal. The emulated board
is the same for all four; the bandwidth and the generator's output on a real scope are the
hardware's ([HARDWARE_TEST_PLAN.md](HARDWARE_TEST_PLAN.md)).

```sh
podman exec dsomod-suniv python3 suniv/tests/models.py      # from custom_fw/emu
```

## Everything on at once

`emu/suniv/tests/all_on.py` turns on every experimental feature (AUDIO, SDR, CURVE,
SEGMENTS, TV, EXT, PLUGINS, SPECTRUM, MQTT) and Renderer dsomod, restarts phoenix, starts
the spectrum analyzer (CH1), Math → Harmonics (CH1), an overlay text and, with a USB stick
in, the logger. With all of that running it checks phoenix's own functions:

* phoenix runs with nograb.so, no hook left stock, dsomod's items loaded (64);
* each of phoenix's menu keys builds its menu: Trigger, Save/Recall, Acquire, Display,
  Horizontal, Decode, Utility, Math, Measure, Cursor, CH1, CH2;
* Time/Div: while the spectrum is shown it changes the span (the spectrum analyzer takes
  the knobs, [SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md)); with the spectrum off
  it changes phoenix's timebase, and back; then the spectrum goes on again;
* Run/Stop stops and runs again (`:RUNning?`);
* the spectrum job and Harmonics still run, phoenix was not restarted, no OOM kill or
  segfault in the kernel log, memory left.

Then every setting is put back (the settings files checked with md5).

**Tested in the emulator** (2026-12-11, instance as DSO2C10, no USB stick, so no logger):
all checks passed. With all of it on, `dsomod bench now 20` gave phoenix 66.7 % of the
CPU (user 30.4 %), VmRSS 18 412 KB (16 524 KB with Renderer dsomod alone), traces at
3.8 frames a second (6.5 to 6.9 without the spectrum analyzer and Harmonics), paints of
33 ms on average, and 28 MB of memory available. The generator features are covered by
`models.py` on the D models; the network side (web page, SSH) was not part of this test.

```sh
podman exec dsomod-suniv python3 suniv/tests/all_on.py      # from custom_fw/emu
```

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
| Realtek RTL8188SU, RTL8191SU, RTL8192SU (`0bda:8174`), RTL8712U | r92su | adapters package (0.19.0); loads in the emulator, no adapter tried |
| Realtek RTL8188CU/EU/FU, RTL8192CU/EU/FU, RTL8710BU, RTL8723AU/BU; so also the TP-Link TL-WN722N v2 / v3 and TL-WN725N v2 | rtl8xxxu of Linux 6.12 | adapters package (0.19.0); loads in the emulator, no adapter tried |
| WiFi 5: Realtek RTL8811AU/CU, RTL8812AU/BU/CU, RTL8814AU, RTL8821AU/CU, RTL8723DU | rtw88 | adapters package (0.19.0); loads in the emulator, no adapter tried |
| WiFi 5: MediaTek MT7610U, MT7612U | mt76x0u, mt76x2u | adapters package (0.19.0); loads in the emulator, no adapter tried |
| WiFi 6: MediaTek MT7921AU | mt7921u of the backports project (Linux 6.1), with a WiFi stack of its own | adapters package (0.19.0); its WiFi stack joined a WPA2 network in the emulator, with made-up adapters; no adapter tried. Not together with another WiFi adapter |
| Other WiFi 6 and WiFi 7 (MT7902, MT7925U, RTL8852, AIC8800 and others) | — | **does not work**: the drivers need a newer kernel |
| USB Ethernet: ASIX AX88xxx, AX88179, Realtek RTL8152/8153, CDC Ethernet, CDC NCM | asix, ax88179_178a, r8152, cdc_ether, cdc_ncm | emulator only (QEMU usb-net = CDC Ethernet) |
| USB Ethernet: Realtek RTL8155/8156/8157 (2.5 and 5 Gbit/s), AQC111, LAN75xx/78xx/95xx, DM96xx, MCS7830, Pegasus, RTL8150, SR9700/9800, CH9200 | r8152 2.22.1, aqc111, lan78xx, ... | adapters package (0.19.0); loads in the emulator, no adapter tried |
| Android phone, USB tethering | rndis_host, cdc_ncm | 0.19.0; the RNDIS way works in the emulator up to the internet (QEMU usb-net), no phone tried |
| iPhone, iPad, Personal Hotspot over USB | ipheth, dsomod-usbmuxd | adapters package (0.19.0); the pairing program starts and makes its keys in the emulator, no iPhone tried |
| USB stick (FAT) | usb-storage | works (updates and backups use it) |
| USB hub | hub | emulator (QEMU usb-hub with stick and network). On a real DSO2D15 an AR9271 WiFi adapter and an RTL-SDR stick work together in a powered 7-port hub, since 0.16.0; before, the adapter did not work behind it ([why](RTLSDR.md#a-hub-at-the-scopes-port)). With a wireless keyboard's receiver (Logitech, `046d:c52b`) in the same hub all three work |
| USB keyboard, mouse | usbhid (stock kernel) | emulator only (QEMU usb-kbd, usb-mouse, usb-tablet; [USB_INPUT.md](USB_INPUT.md)) |
| USB logic analyzers with the Cypress FX2: `0925:3881` (Saleae Logic clones), `08a9:0014` (USBee AX clones), `04b4:8613`, `1d50:608c` | usbfs (`dsomod la`, fx2lafw firmware loaded by dsomod) | a real `0925:3881` clone works on a PC (every rate up to 24 MHz) and passed through to the emulator; not yet on a real scope; the other IDs not tried ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) |
| PC on the back port, network (`USB_NET=ecm` / `rndis`) | ECM / RNDIS gadget (network kernel) | not tested with a PC; not together with the USB serial console (turning one on turns the other off) |

Which adapter needs which package, step by step: [guides/network-adapters.md](guides/network-adapters.md); all USB IDs: [ADAPTER_IDS.md](ADAPTER_IDS.md).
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
