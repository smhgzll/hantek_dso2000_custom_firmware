# The emulators

dsomod comes with two QEMU emulators, so packages and kernels can be tried before they
reach a real scope. Both run in podman containers. Paths are inside
`workspace/custom_fw/emu/` unless they start with `/` (a path in the emulated scope).

| | suniv (`suniv/`) | versatilepb (this folder) |
|---|---|---|
| What it is | A model of the scope's own chip (Allwinner F1C200s), added to QEMU 11.1.4 | QEMU's stock `versatilepb` board, which has the same CPU core (ARM926EJ-S) |
| Kernel | The scope's own kernel and DTB, loaded from the flash image | Linux 6.6, built for the emulator |
| Flash | The scope's SPI NAND, with the real partitions and UBI file systems | An ext4 copy of the root file system |
| Use it for | Installing packages through the scope's Update menu, kernel packages, the menu and front panel, USB devices | Network tests with virtual WiFi (`mac80211_hwsim` and `hostapd`) |

For most work, use suniv. The rest of this page is about it; versatilepb is described in
[emu/README.md](../workspace/custom_fw/emu/README.md).

## What suniv models

| Part of the scope | Model |
|---|---|
| CPU and 64 MiB RAM | QEMU `arm926` |
| Interrupt controller, clock unit, GPIO | new models; clocks lock at once |
| SPI controllers | new model, with FIFO, bursts and chip select |
| SPI NAND flash | new model: Winbond W25N01GV by default, 128 MiB image. Can act as the GigaDevice chips of newer scopes |
| Measurement FPGA | new model: loads the bitstream like the real Gowin FPGA, speaks phoenix's register protocol and returns test signals (time base, edge trigger, calibrated front end, one or two channels) |
| Front panel (keys, knobs, LEDs) | new model: 36 keys and 8 knobs, from the VNC keyboard or a script |
| RTC module | QEMU's `ds1338`, read like a DS1307, with the PC's time; only with `RTC=1` (not part of the scope, [CLOCK.md](CLOCK.md#an-rtc-module)) |
| EEPROM (24C02) | QEMU's `at24c-eeprom`, only when you give it a dump (`EEPROM=`) |
| LCD | new model: 800 × 480 at 60 Hz, on VNC; red and blue are swapped as on the real panel |
| USB port | new model of the Mentor MUSB controller in host mode, with a QEMU USB bus behind it |
| Timer, watchdog, I2C, serial ports | QEMU's existing models |
| Everything else (DMA, PWM, SD card, audio) | reads return 0, writes are ignored |

The models are in `suniv/qemu/` (copied into the QEMU source tree when it is built).
`suniv/patches/0001-usb-storage-short-pad.patch` fixes a bug in QEMU's USB stick model
that the MUSB controller exposes.

### Boot

The emulator does not run the scope's boot ROM or U-Boot. Instead, on every reset it does
what the scope's U-Boot boot command does:

- reads **only 3 MiB** of the kernel partition (0xF00000) and the DTB from 0xD00000;
- checks the uImage magic, header checksum, **data checksum** and type fields. An image
  larger than 3 MiB fails the data checksum, as on the scope;
- writes the kernel command line into the DTB and starts the kernel.

So a kernel written to the flash image boots on the next reset, the same way as on the
scope. Changes to the boot partition (`mtd0`: boot loader) cannot be tested here.

## Building

Host tools: podman and the `dsomod-env` image (built by any `make` in
`workspace/custom_fw/`).

```sh
cd workspace/custom_fw/emu
make suniv-qemu              # downloads QEMU 11.1.4 to dl/, builds it (container limited to 5 GB RAM)
```

`suniv/build-qemu.sh` unpacks QEMU, runs `suniv/apply-overlay.sh` (copies the models,
adds them to the build files, applies `suniv/patches/`) and builds only `qemu-system-arm`
with this machine. `JOBS=3` is the default number of parallel jobs.

## A flash image

The emulator needs an image of a scope's 128 MiB flash. Make it from your own full
backup ([Backups](guides/backup-and-recovery.md#backups)): in the `<serial>_<date>_full` folder, run

```sh
cat mtd0_boot.bin mtd1_cache.bin mtd2_dtb.bin mtd3_kernel.bin mtd4_rootfs.bin mtd5_data.bin \
  > <repository>/workspace/custom_fw/emu/build/nand.bin
```

The emulator writes to this image, as the scope writes to its flash. Keep the backup
files as they are and make a new image when you want a clean start. The image must be
inside the `workspace` folder, because only that folder is visible in the container.

Your backup also has `eeprom.bin`. Pass it with `EEPROM=` to give the emulated scope your
EEPROM contents. Without it, the EEPROM does not answer.

### Your scope's flash chip

The flash model is a Winbond W25N01GV unless you choose another chip. Newer scopes
(kernel #146 or #156) can have a GigaDevice GD5F1GQ5UExxG, which old kernels do not know
([kernel.md](kernel.md#how-the-scope-boots)). When you test a kernel for such a scope,
emulate that chip:

```sh
QEMU_EXTRA="-global spi-nand.jedec-id=0xc85100 -global spi-nand.oob-size=128"   # GD5F1GQ5UExxG
QEMU_EXTRA="-global spi-nand.jedec-id=0xc8d100 -global spi-nand.oob-size=128"   # GD5F1GQ4UExxG
```

If you do not know which chip your scope has, test with each of them.

## Running

```sh
NAND=build/nand.bin suniv/run.sh              # console in this terminal (root, no password); Ctrl-A X quits
NAND=build/nand.bin suniv/run.sh --headless   # in the background, container "dsomod-suniv"
make suniv-stop                               # stop the background emulator
```

The screen is on `vnc://127.0.0.1:5901`. The VNC keyboard drives the front panel. In
headless mode the console log is `build/suniv/console.log`.

`suniv/run.sh` reads these settings from the environment:

| Setting | Meaning |
|---|---|
| `NAND=<file>` | Flash image. Default: `build/suniv/nand.bin`, a copy of a DSO2C10 flash dump that is not in this repository |
| `FRESH=1` | Make the default image again from that dump |
| `KERNEL=<uImage>` | Erase the kernel partition of the image and write this kernel there before booting |
| `EEPROM=<file>` | 256-byte EEPROM dump. The emulator works on a copy |
| `USB=1` or `USB=<file>` | Boot with a USB stick plugged in. `1` means `build/usb.img`, which `make usb` writes (FAT32, holding `../out/*.upk`) |
| `RTC=1` | An RTC module at address 0x68 of the I2C bus, with the PC's time in UTC, for [CLOCK.md](CLOCK.md#an-rtc-module). QEMU's chip goes back to the PC's time at every restart of the scope |
| `USBNET=1` | A USB Ethernet adapter (handled by `cdc_ether` in the network kernel) on QEMU's user network. Host `127.0.0.1:2223` goes to SSH, `127.0.0.1:8080` to the web UI and `127.0.0.1:5025` to network SCPI (`SSH=`, `WEB=`, `SCPI=` change the ports) |
| `FX2LA=1` or `realtime` | A virtual FX2 logic analyzer (`usb-fx2la`) with a known test pattern on D0–D7; `realtime` sends the samples at the real rate. See [LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#testing-in-the-emulator) |
| `HOSTUSB=<vid:pid>` | Pass a real USB device from your PC to the scope's port (see below) |
| `EXTSERIAL=<port>` | An FTDI USB serial adapter (QEMU `usb-serial`, 0403:6001) whose other end is a socket on `127.0.0.1:<port>` inside the container: run the [external module](EXT_MODULE.md) simulator there with `podman exec -d dsomod-suniv python3 /work/ext/sim/dsomod_ext_sim.py --connect 127.0.0.1:<port>` |
| `DUT_FC=<Hz>` | CH1 sees the D model's signal generator, CH2 the same through an RC low-pass with this corner frequency: a circuit to test the Bode plot on ([BODE.md](BODE.md#tested-in-the-emulator)). The generator plays its wave table when it is not a sine (Square, Ramp, ARB slots: [AWG.md](AWG.md#tested-in-the-emulator)) |
| `DUT_DIODE=<ohms>` | with `DUT_FC=`: CH2 sees instead the voltage across a resistor of that many ohms in series with a silicon diode from the generator to ground (Is 1e-14 A, n 1): a part to test the curve tracer on ([EXPERIMENTAL.md](EXPERIMENTAL.md#curve-tracer)). `qom /machine/fpga dut-diode-ohm N` changes it while the emulator runs |
| `VNC=<port>` | VNC port; `VNC=0` turns it off |
| `APPEND='...'` | Replace the kernel command line |
| `USB_DEBUG=1` or `2` | Log every USB transfer of the MUSB model (`podman logs dsomod-suniv`) |
| `GDB=<port>` | QEMU's GDB server on that port |
| `QEMU_EXTRA='...'` | Extra QEMU arguments, such as the flash chip above |

Two properties of the FPGA model are set while it runs (`suniv/sunivctl.py qom /machine/fpga NAME VALUE`). They were made for the
[LCR meter, the impedance graph, the part tester and the voltmeter](METER.md):

| Property | Meaning |
|---|---|
| `lcr "gnd rk=1000 c=100e-9 cc=100e-12"` | The LCR meter's circuit between the signal generator (50 Ω) and the channels. First what is connected: `off`, `both` (both channels on the generator), `zero` (both inputs shorted), `gnd` (the part from CH2 to ground) or `top` (the part from CH1 to CH2). Then `rk=` the known resistor, `r= l= c=` the part in series, `rp= cp=` across it, `cc=` each channel's cable in farads, `probe=` 1 or 10. Instead of `r= l= c=` a part that is not linear, only with `gnd`: `vf=` a diode to ground (its volts at 1 mA), `vr=` one the other way round or a zener's volts, `hfe=` the collector of a transistor with the resistor `rb=` (100000) to its base (negative: PNP), `vth=` a MOSFET with its gate on its drain (negative: P channel); `rp=` is across it. Without a value it tells the circuit and what the generator really gives |
| `chan-err 1` | The channels are not perfect any more, within Hantek's limits: another gain error at each V/div, an offset, CH2 180 ps late, AC coupling with two different corners, a converter that is not quite straight. The generator has 12 bits |

`USB`, `USBNET`, `FX2LA` and `EXTSERIAL` can be used together; they then sit behind a USB
hub (full speed), on ports 1.1, 1.2, 1.5 and 1.6.

## Scripting it

`suniv/sunivctl.py` controls a headless emulator. Run it inside the container, so that
paths are the same as QEMU's:

```sh
X="podman exec dsomod-suniv python3 suniv/sunivctl.py"
$X wait 'spi_fpga_tn652'                 # wait for a console line (here: phoenix loaded its modules)
$X sh 'cat /proc/mtd'                    # run a command as root; prints the output, returns its exit code
$X stopapp                               # stop phoenix and D-Bus, as the installers do
$X push ../build/dsomod/dsomod /tmp/dsomod   # copy a file in over the console (checked, about 40 KB/s)
$X pull /mnt/udisk/dsomod_la_001.sr build/la.sr   # copy a file out (checked)
$X key 'utility wait1500 f3'             # press front-panel keys
$X screenshot build/suniv/shot.png       # save the LCD
$X usb-unplug; $X usb-plug               # pull the USB stick out and put it back
$X quit                                  # stop QEMU
```

Other commands: `login`, `leds` (front-panel LEDs), `qom` (read or set a property of a
QEMU device). The key names are listed in
[emu/suniv/README.md](../workspace/custom_fw/emu/suniv/README.md). Stop
phoenix before you push large files: it fills the console with messages.

### USB keyboard, mouse and mDNS

`suniv/tools/` has two helpers for the phase 3 features. Both run in the container, like
`sunivctl.py`, with the emulator started with `USB=1 USBNET=1` (that is what puts the
hub on port 1).

```sh
T="podman exec dsomod-suniv python3 suniv/tools"
$T/usbinput.py net-off                   # unplug the network adapter: too few USB endpoints for all four
$T/usbinput.py add                       # usb-kbd on hub port 1.3, usb-mouse on 1.4
$T/usbinput.py key u                     # u = Utility (QEMU key names: esc, f6, ret, up, ...)
$T/usbinput.py key esc 3600              # Esc held 3.6 s: the dsomod menu opens
$T/usbinput.py wheel down 3; $T/usbinput.py click left
$T/usbinput.py del; $T/usbinput.py tablet     # only a usb-tablet: it takes places (mouse: only a usb-mouse)
$T/usbinput.py do 'to 730 75;wait 100;click;wait 700;to 570 165;click'   # pixels of the LCD; also move DX DY, down, up, key
$T/usbinput.py del; $T/usbinput.py net-on
$T/mdns.py fwd                           # UDP 127.0.0.1:5354 in the container -> guest port 5353
$T/mdns.py q phoenix.local A             # unicast mDNS query; also PTR, SRV, TXT
```

- QEMU needs `CONFIG_USB_HID` for `usb-kbd` and `usb-mouse`. `suniv/apply-overlay.sh`
  turns it on; a QEMU built before dsomod 0.5.0 must be built again (`make suniv-qemu` in `emu/`).
- `input-send-event` with a `device` argument crashes QEMU 11 on this headless machine
  ("qemu-fixed-text-console.device not found"). `usbinput.py` sends events without it;
  the USB keyboard and mouse are then the only receivers.
- With the stick, the network adapter, a keyboard and a mouse all plugged in, the guest's
  MUSB driver runs out of endpoints (`int hwep alloc failed for 1x4`), as the real scope's
  would.

### Regression tests

`suniv/tests/` holds tests that drive the emulated front panel. With dsomod installed in
the emulated NAND:

```sh
podman exec dsomod-suniv python3 -u suniv/tests/native_menu.py   # or: make test-native
```

`native_menu.py` checks dsomod's items in phoenix's Utility menu
([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md)) and phoenix's own items next to
them. It takes about five minutes, restarts phoenix three times and puts the settings
back at the end. Its exit status is the number of failed checks.

## Installing a package

Exactly as on the scope, through the Update menu:

```sh
make usb                                        # build/usb.img with ../out/*.upk
NAND=build/nand.bin USB=1 suniv/run.sh --headless
$X key 'utility wait1500 f3 wait1500 f1'        # Utility → Update → Update Firmware
$X key 'multi-'                                 # knob V0 moves the selection (multi+ goes up)
$X key 'multi.push'                             # select the file
$X key 'f3'                                     # Start update
$X wait 'dsomod-install: Done'
```

The file list is in alphabetical order. You can also do the same with the VNC keyboard.
The install log and any backups are written to the virtual stick. Kernel packages refuse
to run without a stick, as on the scope.

`suniv/tools/upkrun.py` does these steps for one package: it puts the file alone on the
stick image (the stick is unplugged meanwhile), opens the file list, selects the file and
starts the update, checking each step on a screenshot. Run it on the PC from `emu/` (it
needs Pillow and mtools); `--wait` waits for a console line:

```sh
python3 -I suniv/tools/upkrun.py -i 2 ../out/dso3kb_dsomod_0.11.0.upk --wait 'dsomod-install: Done'
```

## One current image for every instance

Each instance keeps its own flash image (`build/sunivN/nand.bin`), and with it whatever
was last installed there. `suniv/golden.py` makes one image with the current packages,
installed as a user installs them, and copies it to the instances:

```sh
python3 -I suniv/golden.py make --pkgs ../out   # instance 12: stock dump -> network kernel -> main package
python3 -I suniv/golden.py use 2 3 4            # build/suniv{2,3,4}/nand.bin <- build/golden/nand.bin
```

`make` starts a fresh copy of the stock dump as instance 12, installs
`dso3kb_dsomod_kernel_net.upk` and then the main package through the Update menu
(`upkrun.py`), waits until dsomod confirms the next start, and keeps the flash as
`build/golden/nand.bin`; `build/golden/INFO` names the packages, the dsomod version and
the model. The dump is a DSO2C10's; `make` sets the model to DSO2D15, as
[suniv/README.md](../workspace/custom_fw/emu/suniv/README.md) describes, so that the
generator features can be tested (the dump's own file stays as
`/cache/system.inf.dso2c10`). Images made before 2026-12-11 run as DSO2C10: set `Model=` as
the README shows, or make the image again. `suniv/tests/models.py` runs as each of the four
models in turn ([COMPATIBILITY.md](COMPATIBILITY.md#features-by-model)).
`use` keeps an instance's old image as `nand.bin.prev` and refuses an instance that runs.
An instance started with `EEPROM=1` keeps its own `eeprom.bin`.

## Testing a kernel

1. Make a flash image from your own backup and choose your scope's flash chip (above).
2. Boot it with the stick and install `dso3kb_dsomod_kernel_net.upk` through the Update
   menu, as above:
   ```sh
   NAND=build/nand.bin EEPROM=<backup>/eeprom.bin USB=1 \
     QEMU_EXTRA="-global spi-nand.jedec-id=0xc85100 -global spi-nand.oob-size=128" \
     suniv/run.sh --headless
   ```
3. After the reboot, check which kernel was loaded and that the scope came up:
   ```sh
   podman logs dsomod-suniv | grep 'Booting kernel'
   $X wait 'spi_fpga_tn652'
   $X sh 'cat /proc/version; ls /proc/sys/net/ipv4 >/dev/null && echo TCP/IP ok'
   ```
4. Install `dso3kb_dsomod_kernel_stock.upk` the same way and check that the original
   kernel boots again.

To boot a kernel without the package, pass it directly:
`KERNEL=../kernel/build/out-net/arch/arm/boot/uImage NAND=build/nand.bin suniv/run.sh`.

## A real USB device from your PC

`HOSTUSB=<vid:pid>` hands a USB device on your PC to the emulated scope, through QEMU's
`usb-host`. This is how WiFi dongles are tested: the network kernel, the driver, the
firmware and `dsomod-net` run as they would on the scope. For example `0cf3:9271` (AR9271)
or `148f:5370` (RT5370).

- Once, as root, let your user open USB devices:
  `sudo cp suniv/70-dsomod-usb.rules /etc/udev/rules.d/ && sudo udevadm control --reload`.
  Then unplug the device and plug it in again.
- The device takes the only port, so `HOSTUSB` cannot be combined with `USB` or `USBNET`.
  (QEMU's hub is full speed only; the dongles need high speed.) Install packages first,
  then restart the emulator with the dongle.
- Your PC loses the device while the emulator runs, and gets it back when QEMU exits.
- If you unplug the device, restart the emulator.
- **AR9271:** run `rmmod ath9k_htc` in the emulated scope before you quit or reboot it.
  Otherwise the dongle keeps running its firmware, and the PC has trouble taking it back.

## Comparing speed

By default the guest runs as fast as the PC allows, so its timing depends on the PC. For
comparing two firmwares or settings, count instructions and give the SPI bus its real
duration:

```sh
cd workspace/custom_fw/emu
QEMU_EXTRA='-icount shift=2 -global allwinner-sun6i-spi.timed=on' INSTANCE=2 suniv/run.sh --headless
X="podman exec -e SUNIV_B=build/suniv2 dsomod-suniv2 python3 suniv/tools/perf.py"
$X boot      # right after the start: guest time until phoenix has read 10 captures
$X reset     # Default Setup, menu closed: before every case
$X run       # 2 x 20 guest seconds: captures, CPU shares, memory
$X keys      # menu keys: press to the first and last change on the LCD
$X knob      # time/div steps
$X prof      # where the CPU's time goes, by library or function
```

`perf.py` needs nothing of dsomod in the guest, so Hantek's firmware can be measured too.
The guest then runs slower than real time (about 3 times on the PC used here); the results
do not depend on that. While it works, other `sunivctl.py` commands for the same instance
wait. What was found, what the method leaves out and how it compares with a real ARM926:
[BENCHMARKS.md](BENCHMARKS.md#how-the-comparison-is-measured).

## Slow time bases in Normal

From 100 ms/div on phoenix uses the FPGA's scan mode. In Normal the FPGA model waits there for a trigger with an empty record, then the sweep begins, and the record is complete
when the part behind the trigger is in. That follows from what phoenix's code expects; it was not compared with a real FPGA. Until after 0.21.0 the model never waited in scan mode.
In Roll and Scan a sample keeps the channel position it was taken with, as it must behind a converter; before, a changed position moved the samples that were in the ring already.

## What the emulator cannot tell you

- Whether the boot loader (`mtd0`) works: it is not run.
- Real timing: caches, RAM speed, the LCD's share of it, overclocking. The clock model
  accepts every setting. [Comparing speed](#comparing-speed) works without them.
- How much current the front USB port gives a dongle.
- What the real FPGA sends for the screen above 4K memory. The FPGA model gives every
  memory depth (4K to 8M points) with the right length and sample rate, and whole records
  read through phoenix are right. But the compressed views phoenix draws from at 40K and
  above have a format the model guesses (one min/max pair per group of samples)
  ([suniv/README.md](../workspace/custom_fw/emu/suniv/README.md)).
- Radio range and signal quality.

A kernel that boots in the emulator with your own flash image and chip is a good sign,
not a guarantee.
