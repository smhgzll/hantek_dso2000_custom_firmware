# hantek-dso2c10: F1C200s machine (QEMU 11.1.4)

Upstream QEMU has no Allwinner suniv (F1C100s/F1C200s) machine; this directory adds it.
The difference from the `versatilepb` emulator (../README.md): here **the scope's own kernel, its own
DTB and the NAND dump boot unchanged**. The kernel sees the real SoC's registers: the SPI-NAND
driver, sun4i-drm, pinctrl, watchdog and UBI/UBIFS go through the same code path as on the scope.
So anything that writes to the kernel partition (network kernel, `dsomod kernel`) can be tried here
before it goes to a scope.

## What is modeled

| Block | Address / IRQ | Model |
|---|---|---|
| ARM926EJ-S, 64 MiB DRAM | 0x80000000 | QEMU `arm926`, high vectors |
| SRAM A/D, BROM | 0x0, 0x10000, 0xffff0000 | RAM/ROM (BROM empty) |
| INTC | 0x1c20400 | `allwinner-suniv-intc` (new): 64 IRQs, mask/enable/force, IRQ+FIQ |
| CCU | 0x1c20000 | `allwinner-suniv-ccu` (new): register file, PLLs LOCK at once |
| PIO | 0x1c20800 / 38-40 | `allwinner-suniv-pio` (new): 6 banks, DATA input/output GPIO lines, PD/PE/PF external interrupts (edge/level, function 6) |
| Timer, WDT | 0x1c20c00 / 13-15, 0x1c20ca0 | upstream A10 PIT + sun6i WDT; WDT reset = machine reset |
| SPI0, SPI1 | 0x1c05000 / 10, 0x1c06000 / 11 | `allwinner-sun6i-spi` (new): FIFO, burst, DHB, automatic/manual CS |
| SPI-NAND (SPI0 CS0) | | `spi-nand` (new): default W25N01GV, EF AA 21, 2048+64, 1024 blocks; image = 128 MiB dump. The chip changes with `-global spi-nand.jedec-id=0xc85100 -global spi-nand.oob-size=128` (GD5F1GQ5UExxG) / `0xc8d100` (GD5F1GQ4UExxG) |
| Measurement FPGA (SPI1 CS1 / CS0) | PE5, PE6, PE7 | `hantek-dso-fpga-cfg` + `hantek-dso-fpga` (new): Gowin SSPI configuration (IDCODE, bitstream, CONF_DONE), phoenix's register protocol, test signals for measurement memory reads: time base, edge trigger, calibrated front end (V/div, position, DC/AC/GND), single/dual channel (below) |
| TWI0 | 0x1c27000 / 7 | upstream sun6i I2C |
| Front panel (MSP430, TWI0 0x37) | PE4 | `hantek-dso-kbd` (new): 36 keys + 8 knobs, code queue, PE4 interrupt, LED byte; VNC keyboard and `key` property |
| EEPROM (24C02, TWI0 0x50) | | upstream `at24c-eeprom`, 256 bytes; **only with `EEPROM=<file>`** (`-M hantek-dso2c10,eeprom=`) (a dump taken from a scope, e.g. the backup UPK's `eeprom.bin`). Without it, 0x50 does not answer, as before |
| UART0-2 | 0x1c25000.. / 1-3 | 16550, 4-byte register spacing |
| TCON + DEBE | 0x1c0c000 / 29, 0x1e60000 | `allwinner-suniv-lcd` (new): 60 Hz vblank IRQ, 4 layers through 2 pipes (RGB565, ARGB4444, 8 bits with a palette, transparency) → 800x480 console (VNC / screendump); `rb-swap` (on in hantek-dso): swaps red and blue, like the real panel |
| USB OTG + PHY | 0x1c13000 / 26, 0x1c13400 | `allwinner-suniv-musb` (new): Mentor MUSB, **host role**, sunxi register layout (endpoint window selected with INDEX, no CONFIGDATA → 0xde), ep0 + 5 endpoints, PIO FIFOs; a QEMU USB bus behind it, a single root port. The role comes from the ID/VBUS forcing in the PHY's ISCR (`usb_bord_mount.sh` → `mode = host`). With `USB=<image>` it boots with a usb-storage stick plugged in |
| the rest (DMA, PWM, MMC, codec...) | | `unimplemented-device`: reads return 0, writes are ignored (visible with `-d unimp`) |

**The U-Boot step is emulated** (`hantek-dso.c`). BROM, SPL and U-Boot are not run. Instead,
on every reset the machine does what the scope's `bootcmd` does:

* Shows the boot logo the way the scope's U-Boot does (see "Boot screens" below).
* Reads **only 0x300000 bytes** (3 MiB) from NAND 0xf00000, and 0x5000 bytes of DTB from 0xd00000.
* Checks the uImage magic, the header CRC, the **data CRC** and the ARM/Linux/kernel/uncompressed fields.
  An image larger than 3 MiB stops with "Bad Data CRC", as in the real U-Boot.
* Writes `/chosen/bootargs` into the DTB (the U-Boot env, or `APPEND=`).
* Jumps to the kernel with r2 = DTB.

Result: a watchdog reboot loads the kernel from NAND again, from the start. So a new image written
to the kernel partition really boots on the next boot. Work that changes the boot partition
(mtd0: SPL/U-Boot) **cannot be tested** here.

### Boot screens

What the LCD shows from power-on until phoenix draws, on the scope and in the model:

| Time (emulator, low host load) | What | Where it comes from |
|---|---|---|
| 0 – 2 s | U-Boot's logo | U-Boot (2018.01 sunxi; the scope builds of May 2021 and June 2023 do the same): `video_hw_init` puts an 800 × 480 RGB565 framebuffer at the top of DRAM (0x83F44000: 64 MiB minus 768,000 bytes rounded up to 4 KiB), fills it with black, then reads **768,000 bytes raw from NAND 0x200000** (inside mtd0 "boot") into it and shows it on DEBE layer 0. The model does the same from the NAND image at every reset; the picture is not built into QEMU |
| 2 – 5 s | stripes | the booting kernel reuses that memory (its page tables and memory map are put at the top of RAM); the backend keeps showing it. The model shows the same memory, so the scope very likely shows this too, for about a second (not checked on a scope) |
| from 5 s | the kernel's logo | sun4i-drm starts (`[drm] Initialized sun4i-drm`) and Hantek's change in `drm_fb_helper.c` copies a logo built into the kernel image into the new framebuffer (0x83700000 in the model); [docs/kernel.md](../../../../docs/kernel.md), patch 0002. This is the "second logo" of the factory reset daemon's description |
| rcS | the dsomod splash, then phoenix | `/etc/init.d/S05dsomod-splash.sh` ([docs/SPLASH.md](../../../../docs/SPLASH.md)), then phoenix |

Before this, the model left the display off until the kernel set it up, so the first seconds
were black. The **snow** that the emulator flashes showed after that, until phoenix, is not a
model problem: their kernel partition holds the first dsomod network kernel (built 6 Dec 2026,
2,476,312 bytes), from before the boot logo fix of patch 0002. Its logo copy reads 768,000 bytes
from a 153,600-byte array. Write the current kernel into an instance with
`KERNEL=../kernel/build/out-net/arch/arm/boot/uImage` (run.sh) to see the scope's real kernel
logo there.

## Usage

```bash
make suniv-qemu        # build qemu-system-arm (podman, --memory=5g, JOBS=3)
make suniv-run         # console in this terminal (root, no password), quit with Ctrl-A X
make suniv-headless    # in the background; console build/suniv/console.log, sockets build/suniv/*.sock
make suniv-stop
```

* Screen: `vnc://127.0.0.1:5901` (`VNC=<port>` changes it, `VNC=0` turns it off).
* `build/suniv/nand.bin` is a copy of the dump; the guest writes to it. `FRESH=1` makes it again
  from the dump.
* With `KERNEL=<uImage>`, run.sh first erases the kernel partition with 0xFF and then writes the
  image (as `dsomod kernel flash` does).
* `APPEND='...'` changes the kernel command line.
* `USB=1`: boots with a USB stick plugged in (`build/usb.img`, the FAT32 image that `make usb`
  writes, holding `../out/*.upk`). Another image: `USB=<file>` (it must be inside the workspace).
  The guest writes to the image; `make usb` creates the image from scratch. versatilepb uses the
  same image: do not run both at the same time with `build/usb.img`.
* `USB_DEBUG=1`: the MUSB model writes every USB transaction to `podman logs dsomod-suniv`
  (`USB_DEBUG=2`: NAK retries and CSR0 writes too).
* `USB_BUSY=200`: after every 200 bulk packets the USB devices are sent they take none for 40 ms,
  as a WiFi adapter with full buffers. The MUSB model has the chip's NAK limit for sending (`TXINTERVAL`),
  16 ms for a fast device: the kernel's driver never goes on after it, `dsomod_usbhub` puts that right (its
  parameters `waited`, `again`). It needs a device that shares endpoint 1, as `USB=1` alone; `usb-net` is
  a slow one with an endpoint of its own.
* `RTC=1`: an RTC module on TWI0 at 0x68 (QEMU's `ds1338`, machine property `rtc=on`), with
  the PC's time in UTC. The scope has none; it is for `rtc.c` (docs/CLOCK.md). The
  chip goes back to the PC's time when the guest restarts.
* `USBNET=1`: USB Ethernet (QEMU `usb-net`, CDC ECM in Linux → `cdc_ether`, `usb0`) with
  QEMU's user-mode network behind it (DHCP 10.0.2.15). The guest's port 22 is at
  `127.0.0.1:2223` on the host (`SSH=<port>`), port 80 at `127.0.0.1:8080` (`WEB=<port>`), SCPI 5025 at
  `127.0.0.1:5025` (`SCPI=<port>`). Works only on the network kernel (the stock kernel has no
  TCP/IP). When given together with `USB=`, a `usb-hub` is put in between: stick 1.1, network 1.2.
* `FX2LA=1`: a virtual FX2 USB logic analyzer (`hw/usb/dev-fx2la.c`, `04b4:8613`). It takes
  fx2lafw over vendor request `0xA0`, comes back as "sigrok fx2lafw" and streams a fixed
  pattern (UART, I2C, SPI, two clocks) on endpoint `0x82`; `tools/fx2la_check.py` checks a
  capture against it. `FX2LA=realtime` sends at the real sample rate, so a guest that reads
  too slowly overflows the FIFO, as on real fx2lafw. Alone it is on root port 1 (high
  speed); with `USB=`/`USBNET=` it is behind the hub on port 1.5 (full speed).
  See `docs/LOGIC_ANALYZER.md` in the repository root.
* `KINGSTLA=1`: a virtual Kingst LA1010 (`hw/usb/dev-kingstla.c`, `77a1:01a2`) on the same port as
  `FX2LA`, with the same test pattern on D0..D7. It was written from libsigrok's driver, not from a
  real analyzer. It takes any firmware and FPGA file, so made-up ones do; it refuses a start with
  wrong registers and says why on QEMU's console. `KINGSTLA=0x04` / `0x07`: the other LA1010 versions.
* `SLOGICLA=1`: a virtual Sipeed SLogic8 U2 (`hw/usb/dev-slogicla.c`, `359f:3000`) on the same port, with the same
  test pattern. It was written from Sipeed's protocol notes, not from a real analyzer. `SLOGICLA=realtime` makes the
  samples at the real rate and loses what the guest reads too late, without a word, as the real one does (the
  `lost` property counts them). `SLOGICLA=pid=0x0300`: older firmware; `SLOGICLA=deaf=1`: the first start is ignored.
* `UVCCAM=FILE`: a virtual USB microscope camera (`hw/usb/dev-uvccam.c`, `1d6b:0102`) with the endpoints of a real one
  (Motion-JPEG in isochronous packets of 1024 bytes). It sends the JPEG pictures in FILE one after the other: record a
  camera with `ffmpeg -f v4l2 -input_format mjpeg -video_size 640x480 -i /dev/video0 -c copy -t 5 -f mjpeg FILE`
  (inside the workspace). It must be alone on the port, so not with `USB=`/`USBNET=`. To swap it in while the guest runs, as with
  the scope's one port, use the QEMU monitor: `device_del usbnet0`, then `device_add usb-uvccam,id=uvccam0,port=1,file=FILE`;
  `drop=N` loses every Nth packet, `fifo=BYTES` makes a camera that keeps only so much and loses what is fetched too late,
  `fps=N` one that sends so many pictures whatever it is asked for, `qom-set /machine/peripheral/uvccam0 button true` presses its button.
  See `docs/CAMERA.md` in the repository root.
* `HOSTUSB=<vid:pid>`: passes a real USB device plugged into the PC (e.g. the WiFi dongles `0cf3:9271`
  AR9271, `148f:5370` RT5370) to the scope's USB port with QEMU `usb-host` (libusb). It takes root
  port 1 and cannot be given together with `USB=`/`USBNET=`: QEMU's `usb-hub` is full speed, and the
  dongles work only at high speed. While QEMU runs, the device is gone from the PC (its driver is
  detached and reattaches when QEMU exits). The container is rootless, so the `/dev/bus/usb` node
  must be writable by the user. Install `suniv/70-dsomod-usb.rules` (udev `uaccess`) once as root:
  `sudo cp suniv/70-dsomod-usb.rules /etc/udev/rules.d/ && sudo udevadm control --reload`,
  then unplug and replug the dongle. Only that node is given to the container (`--device`):
  if the dongle is unplugged and replugged, the node number changes and the emulator must be restarted.
* `GEN_TO=1|2|0`: a cable from the signal generator's output to CH1 (the default) or CH2, or
  none. While the generator is on (its output switch), that channel sees its signal, offset
  included, instead of the test signal. It sets `hantek-dso-fpga.gen-to` (`qom` too).
* `DUT_FC=<Hz>`: a device under test on the D models' signal generator, for the Bode plot
  (`docs/BODE.md`). CH1 then sees the generator's sine, and CH2 the same sine through a
  first-order RC low-pass with this corner frequency. It sets `hantek-dso-fpga.dut-fc-hz`,
  which `qom` can also change while the emulator runs (0 = off).
* `DUT_DIODE=<ohms>` (with `DUT_FC=`): a curve tracer's device under test
  (`docs/EXPERIMENTAL.md`). CH2 then sees the voltage across a resistor of that many ohms, in
  series with a silicon diode from the generator to ground (anode on the generator side).
  CH1 still sees the generator. It sets `hantek-dso-fpga.dut-diode-ohm` (`qom` too; 0 = off).
* `GDB=1234`: QEMU gdbstub on `127.0.0.1:1234` (`gdb -ex 'set architecture arm' -ex
  'target remote :1234'`). Breakpoints are set by virtual address and hit in every process.
* `QEMU_EXTRA='...'`: extra arguments for QEMU, e.g. `"-trace usb_msd_* -trace scsi_req_parsed"`.

## Front panel (keypad)

`hantek-dso-kbd` does what the scope's `fpga_i2c_kb.ko` expects:

* Code byte `(point << 1) | released`; a rising edge on PE4 while a code is waiting.
* The driver reads 128 bytes: `[count, code...]`.
* One knob step is 4 codes (A and B contacts).
* A one-byte write sets the LEDs.

The driver reports keys as **EV_KEY 1..36** (1 press / 0 release) and knob steps as **EV_KEY 37..52,
value 0 only**. The `DSO_KEY_*` names in the driver are left over from another product (AFG3050)
and do not match this scope. The names below are **what phoenix does with that code**; they were
found with phoenix's Help screens.

| evdev | Name | Phoenix | VNC |
|---|---|---|---|
| 1 | `menu` | closes the side menu | Esc |
| 2-6 | `f1`..`f5` | side menu buttons (top to bottom) | F1-F5 |
| 7 | `page` | next page in the menu (1/2 → 2/2) | F6 |
| 8 | `trigger` | Trigger | t |
| 9 | `save` | Save/Recall | v |
| 10 | `acquire` | Acquire | q |
| 11 | `display` | Display | d |
| 12 | `horizontal` | Horizontal | h |
| 13 | `decode` | Decode | o |
| 14 | `utility` | Utility | u |
| 15, 16 | `ch1`, `ch2` | CH1, CH2 | 1, 2 |
| 17 | `math` | Math | m |
| 18 | `measure` | Measure | e |
| 19 | `auto` | AutoSet | a |
| 20 | `single` | Single | s |
| 21 | `run` | Run/Stop | r, Space |
| 22 | `force` | Force Trig | f |
| 23 | `wavegen` | "Signal source not supported" on the 2C10 (2D10: AFG) | w |
| 24 | `cursor` | Cursor | c |
| 25 | `key25` | Burst (phoenix's Burst function on this unit, seen in the emulator) | – |
| 26 | `help` | Help | / |
| 27 | `usb` | Save to USB | p |
| 28 | `default` | Default setup | x |
| 29-36 | `ch1pos.push`, `ch2pos.push`, `hpos.push`, `level.push`, `multi.push`, `ch1scale.push`, `ch2scale.push`, `tbase.push` | knob presses (pressing ch1scale/ch2scale does nothing) | `5` = level, Enter = multi |
| 37-52 | `ch1pos±`, `ch2pos±`, `hpos±`, `level±`, `multi±` (V0), `ch1scale±`, `ch2scale±`, `tbase±` | knobs; `+` = clockwise (odd codes: 37, 39 … 45 = `multi+`), `-` = counterclockwise (even codes) | `[ ]`, `, .`, Home/End, Del/Ins, ←↑ / →↓, `- =`, `; '`, PgUp/PgDn |

The `+` direction: `tbase+` 500us → 200us, `ch1scale-` 5V → 10V (clockwise = finer scale).
Hantek's phoenix loses knob steps that come while its screen stands still. dsomod's key hook
(`pkey.c`) hands over every step; the script still sends them 250 ms apart, which also suits a guest
without dsomod.

From a script:

```bash
$X key 'utility f1'                    # keys held 100 ms, 250 ms apart
$X key 'tbase-*3 wait1000 ch1 multi+'  # *N repeats, waitN waits N ms
$X key 'menu:3500 wait3000'            # name:MS = hold for MS ms (the dsomod HOTKEY needs 3 s)
$X leds                                # LED byte written by phoenix (0x54 = RUN+CH1+CH2)
```

Direct QMP: `qom-set /machine/keypad key "<names>"`, `qom-get ... busy`.

**Phoenix grabs the keypad:** after the first key event, `libanolis.so` calls
`EVIOCGRAB`, and from then on no other program can read event0. dsomod works around this with
`/usr/lib/dsomod/nograb.so`: the 60-dsomod install adds two lines to `/dso/app/app` that start
phoenix with `LD_PRELOAD`, and the shim swallows only the `EVIOCGRAB` ioctl. So the HOTKEY
watcher (Menu key, 3 s) opens the menu while phoenix runs too. On old installs without the shim,
`dsomod keytest --stop` stops phoenix for the duration of the test.

Scripted use (run the command inside the container, so the paths are the same as QEMU's):

```bash
suniv/run.sh --headless
X="podman exec dsomod-suniv python3 suniv/sunivctl.py"
$X wait 'spi_fpga_tn652'               # phoenix's modules are loaded
$X sh 'cat /proc/mtd'                  # command in the root shell, returns the exit code
$X screenshot build/suniv/shot.png     # LCD
$X stopapp                             # stop phoenix + dbus (as UPK installers do)
$X push ../build/dsomod/dsomod /tmp/dsomod   # file over the console (below)
$X usb-unplug; $X usb-plug             # unplug / replug the USB stick (if booted with USB=...)
# with USBNET=1: dsomod web http://127.0.0.1:8080/ (WEB=<port>), ssh -p 2223 admin@127.0.0.1 (the web password; with the default, keys only),
#   SCPI TCP 127.0.0.1:5025 (SCPI=<port>)
$X quit
```

**Model.** phoenix reads the model from the `Model=` line of `/cache/system.inf` (the name is not
fixed in the program; `/dso/app/root` → `/cache`). The dump comes from a DSO2C10. To match the
author's DSO2D15, the copy in the emulator was changed to DSO2D15 (the original is
`/cache/system.inf.dso2c10` in the guest). On the D model the bottom bar shows the signal generator
(G, 1 kHz 1.5 Vpp). While it is on, its signal reaches CH1 (`GEN_TO=`, see the options above). `FRESH=1` goes back to the dump; to
change it again:

```sh
$X sh 'sed -i "s/^\(\s*Model=\).*/\1DSO2D15/" /cache/system.inf; sync'   # then restart phoenix
```

`push` sends the file over the console with `uudecode`, in 256 KB chunks. Each chunk is checked
with md5, and a corrupted chunk is sent again. The console has no flow control. While phoenix runs,
it fills both the CPU and the console (gpio135 errors), so run `stopapp` before large files
(3 MB ≈ 75 s).

## Installing UPKs

**As on the scope, from a USB stick:** `make usb` (`../out/*.upk` → `build/usb.img`), then
`USB=1 suniv/run.sh --headless`. phoenix's own Update menu does the install (gpg, tar,
Manifest). The install runs on the real kernel, the real MTD/UBIFS and the real rootfs:

```bash
$X key 'utility wait1500 f3 wait1500 f1'   # Utility → Update → Update Firmware: /mnt/udisk list
$X key 'multi-'                            # V0 knob: multi- down, multi+ up
$X key 'multi.push'                        # select the file → "Start update" on the right
$X key 'f3'                                # Start update; reboots at the end
$X wait 'dsomod-install: Done'
```

The list is alphabetical and opens with the first `.upk` selected (`..` is above it). The install
log and the backups are written to the stick (`build/usb.img`). This is also the USB stick that
kernel packages ask for.

**Without a stick** (without USB=1): `push` + `../guest/usr/bin/emu-update` do the same steps
(gpg → tar → `/dso/var/run/package` → the commands in the Manifest) from the console:

```bash
$X stopapp
$X push ../out/dso3kb_dsomod_0.1.0.upk /tmp/p.upk
$X push guest/usr/bin/emu-update /tmp/emu-update
$X sh 'sh /tmp/emu-update /tmp/p.upk >/dev/null 2>&1' 20   # reboot -f at the end: the timeout is expected
$X wait 'dsomod-install: Done'
```

Kernel packages write their backup to the USB stick and refuse to run without USB. If no stick is
plugged in, you can mount a tmpfs in its place: `$X sh 'mkdir -p /mnt/udisk; mount -t tmpfs -o size=8m usbsim /mnt/udisk'`.

## Testing the network kernel / `dsomod kernel`

Booting it directly:

```bash
FRESH=1 KERNEL=../build/pkg_kernel/package/kernel/uImage suniv/run.sh
```

### With a real scope's backup and its own NAND chip

The partitions of a full backup (`dsomod_backup/<serial>_…_full/`), joined in order, make up the
scope's 128 MiB NAND. New production scopes use GD5F1GQ5UExxG; the model's default is Winbond.
You must choose the chip: Hantek's old kernels and the unpatched network kernel do not boot on this
chip (`docs/NETWORK.md`, "NAND chip matrix").

```bash
cat <backup>/mtd0_boot.bin <backup>/mtd1_cache.bin <backup>/mtd2_dtb.bin \
    <backup>/mtd3_kernel.bin <backup>/mtd4_rootfs.bin <backup>/mtd5_data.bin > build/devnand.bin
NAND=build/devnand.bin EEPROM=<backup>/eeprom.bin \
  QEMU_EXTRA="-global spi-nand.jedec-id=0xc85100 -global spi-nand.oob-size=128" suniv/run.sh --headless
```

The same flow as on the scope: boot with the stock kernel, write with kflash, reboot.

```bash
FRESH=1 suniv/run.sh --headless
$X wait 'spi_fpga_tn652'; $X stopapp
$X push ../build/dsomod/dsomod /tmp/dsomod
$X push ../build/pkg_kernel/package/kernel/uImage /tmp/uImage
$X sh 'chmod +x /tmp/dsomod; mkdir -p /etc/dsomod; /tmp/dsomod kernel flash /tmp/uImage --backup /tmp/kbak.uImage --backup-once /etc/dsomod/kernel_orig.uImage' 300
$X sh 'sync; reboot'
podman logs dsomod-suniv | grep 'Booting kernel'      # which image was loaded
```

## Measurement FPGA (SPI1)

Gowin GW2A(R)-18 (IDCODE `0x0000081B`), two ports on SPI1. There is no documentation; the notes
below come from `spi-fpga-tn652.ko` and from the (stripped) code of phoenix 20250418. Addresses are
phoenix's virtual addresses (file offset + 0x10000).

**Configuration port, CS1** (`hantek-dso-fpga-cfg`). `load_fpga_kb.sh` → `cfg_fpga` → the
`tn652_fpga` driver loads `psram_board_test.fs.bin` (907418 bytes) over Gowin SSPI. Each
command is a separate CS frame, with 1-byte empty "clock" frames between them:

| Command | Model |
|---|---|
| `11` READ ID | the next frame (or bytes 4-7 of the same frame) reads the IDCODE |
| `15` ENABLE CONFIG | CONF_DONE goes low, writing is enabled |
| `3B` WRITE SRAM | the following frames are the bitstream (in 20480-byte pieces); the `FFFF A5C3` sync is searched for |
| `3A` DISABLE CONFIG | if the sync was seen and ≥ 500 bytes arrived, CONF_DONE (PE6) = 1 |

A falling edge on PE5 (nCONFIG) clears the configuration. The driver waits 10 ms for CONF_DONE.
If it does not come, the driver prints "FPGA CONFIGURE timeout" and does not release PE7 (gpio135).
Then every SPI access by phoenix fills the console with sysfs errors. That is why the model accepts
the bitstream; as on the real scope, there is no `gpio135` error.

**Operating port, CS0** (`hantek-dso-fpga`, `/dev/spidev1.0`, 50 MHz). Phoenix does every access
with a single full-duplex `SPI_IOC_MESSAGE` (`c32b8`) and drives PE7 0 → 1 around it:

| tx | Operation | phoenix |
|---|---|---|
| `A8 rr hh ll` | write register `rr` = `hhll` (phoenix keeps a shadow copy) | `bf6a8`, 32 bit: `bf6f8` |
| `A0 rr<<2 x x ...` | read register: rx[2..3] = `rr` (little endian), then `rr+1`... | `bf3f0` (16), `bf43c` (32), `bf4a4` (64) |
| `A4 00 00` | command | `bf3bc` |
| `A9 ...` | bulk write, in 2048-byte pieces | `bf2d4` |
| `op a2 a1 a0 p0 p5 ...` | bulk read from the measurement memory, length n + 16, data from rx[16] | `bf238` |

The bulk read op comes from the mode argument of `bf238`: 0 → `A1`, 1 → `A2`, 5 → `A3`, 3 → `A5`, 4 → `A7`.

Known registers (read and written registers are separate spaces):

| Register | Meaning | phoenix |
|---|---|---|
| read 17 / write 30 | self test: writes `0x5A5A` to 30, reads it back from 17 ("fpga ok") | `9da60` |
| read 10 | FPGA version: if `& 0x7F00` = `0x4000`, the fine gain unit is `0x8000` (Q15) and 0x44/0x46 = 0; otherwise the unit is 1024 (Q10) and 0x44 = zero × (1024 − gain). `& 0x7F00` above `0x3000` changes the offset handling and the calibration lookup (`b7bd4`, `ba908`). Also chooses the form of the 3:2 divider (`b6640`): `& 0x7FFF` above `0x12` (for `0xAxxx`: the low byte) gives 250 MHz / rate, otherwise 125 MHz / rate − 1. The model returns `0x3209`: the bitstream package that comes with phoenix 20250418 is named 3209, so that is most likely what a scope with this phoenix reads (inferred, not read from a scope; `poke 10=0` gives the old forms) | `c0040`, `b7bb8`, `b7bd4`, `bb774` |
| read 13 | status: bit 11 FPGA PLL locked, bit 6 ADC PLL locked; bit 1 **data ready**; bit 0 **triggered** ("TD" / "AUTO" label in Auto); field bits 7-10 = state (1 pre-trigger filling → "ARM1", 2 waiting for trigger → "READY", > 2: scan/roll starts); bits 2-4 are added to the read start (probably the trigger's position inside an 8-byte group); bits 13 and 14 (inverted) are read too, their meaning is unknown | `b6004`, `56994`, `b5f74`/`b5fa4`/`b5fd4`, `5c378`, `b602c` |
| read 14, 15 | normal: address where the capture ended (in 8-byte units); scan/roll: ring write pointer / second pointer (always seen as 0) | `b9ba0` |
| read 13 bit 5 | the compressed view started by A5 + 0x7e is ready (`c061c`) | `b5b74` |
| read 26, 28 (32 bit) | deep memory (above 40K): 28 = where the capture ended, 26 = where it triggered; 24-bit byte addresses that wrap at 8 MiB. phoenix computes raw read addresses from 28 | `b93e4`, `b881c` |
| write 0x00 | bit 2 CH1 on, bit 3 CH2 on; bits 0-1: 2 dual channel, 3 single channel (at slow rates), 0 at fast rates; bit 8: memory above 40K (deep memory) | `b61f8` |
| write 0x01 | decimation from the maximum rate r = maximum / rate, bits 8-15: r = 1 → `0xFF00`, 2 → `0x0200`, 4 → bits 13-15 = 1, 8-15 → 2, 16 and up → 3 (bits 8-12 also depend on the channels). The maximum rate (`b6090`) is 1 GSa/s with one channel and 500 MSa/s with two up to 40K, 250 MSa/s and 125 MSa/s above 40K | `b61f8` |
| write 3:2 | the rate divider: with a new FPGA (read 10) 250 MHz / sample rate (50 MSa/s = 5, 2.5 kSa/s = 100000); with an old one 125 MHz / sample rate − 1 at 125 MSa/s and below (2.5 kSa/s = `0xC34F`), 0 above | `b61f8` |
| write 0x0f:0x0e:0x0d | **pre-trigger** time, in 125 MHz clock (8 ns) units, 48 bit | |
| write 0x12:0x11:0x10 | **post-trigger** time, same unit. With 4K memory the capture is 4080 samples: at D=0, 2048 pre + 2032 post; the horizontal position (D) moves time from one to the other, and the total stays the same (5 µs/div: `0x1400`+`0x13D8`, D=3.7 µs: `0x1231`+`0x15A6`) | |
| write 0x13 / 0x14 | CH1 trigger level, ADC code: (L, L−7) / (L+7, L), 7 codes of hysteresis | |
| write 0x15 / 0x16 | CH2 trigger level, same layout | |
| write 0x1f | bits 2-4 source (0 CH1, 1 CH2, 2 external, 3 Line, 4 and 5 CH3 and CH4 of 4-channel models), bits 5-6 slope (0 rising, 1 falling, 2 both); bit 12 is set when the source channel is off (meaning unknown). The model triggers on CH1 and CH2 only | `bdc7c` |
| write 0x27 / 0x3e | CH1 / CH2 zero: bits 4-15 = 128 + position (ADC code, 25 per division, signed); bit 0 is written too (1) | `b7c90` |
| write 0x40 / 0x41 | CH1 / CH2 fine gain (0x7b / 0x7c get the same value), Q15: from calibration (`cali.dat`), between 0.7 and 1.1, in 1/30 steps; separate tables for single and dual channel; `0x8000` at GND | `bb7ec`, `ba908` |
| write 0x44 / 0x46 (32 bit) | CH1 / CH2 offset term (see read 10) | `bb7ec` |
| write 0x73 / 0x72 | CH1 / CH2 offset DAC (16 bit, `0x8000` is the middle): from the calibration tables and the position; 0x74 / 0x75 for four-channel models | `c0174`, `ba658` |
| write 0x7a | front-end relays and gain, CH1 low byte, CH2 high byte (below) | `c0134`, `c35f4`, `c365c`, `c376c`, `c3860` |
| write 0x2c | bit 0 **Auto** (the FPGA triggers by itself; 0 in Normal and Single), bit 2 **scan** (YT, ≥ 100 ms/div), bit 1 **roll** (Horizontal → Mode → ROLL) | |
| write 0x2f | bit 7: Force Trig pulse (0x80, then 0) | |
| write 0x7f | start the next capture (once per capture; once in Single) | `b5f44` |
| write 0x50 | signal generator: bit 0 = output off (`:DDS:SWITch OFF`) | |
| write 0x54:0x53:0x52 | signal generator phase increment, 48 bit: f = inc × 200 MHz / 2^48 | |
| write 0x56, bulk `A9` | signal generator wave table: 0x56 = 1, then 4 frames `A9 <1 in the first frame, then 0> <2048 bytes>`, then 0x56 = 0. One period, 4096 codes, 12-bit two's complement, little endian (phoenix's buffer at `0x9a00bc`; an ARB slot's sample u becomes (u + 2048) mod 4096). Loaded when the waveform or an ARB slot changes | `bc6ac`, `bc69c`, `bf2d4`, `bc6b8`, `77cc8` |
| write 0x57 | signal generator amplitude; the scale comes from the generator calibration in the EEPROM (244 per Vpp with the emulator's EEPROM: 1.5 Vpp → 366) | |
| write 0x58 / 0x59 | signal generator offset, after calibration | |

The measurement memory holds CH1/CH2 bytes interleaved. Phoenix reads a channel from base + channel
address (normal: CH1 `0x012080`, CH2 `0x012081`), so the address's oddness selects the channel and
address / 2 selects the sample. In normal mode the loop (`5aac8` → `b93e4`) waits for data ready in
13, reads 13, 14 and 15, then fetches 4000 samples per channel (~11 times per second). In scan and
roll it reads only the new part of the `0x14000`-byte ring: from the last pointer up to 14 (`b9a44`).
Phoenix's capture mode (`0x9b96f8 + 48`) is 2 in scan: when 4000 samples are full, it starts a new
capture with 0x7f (`5c594`), the ring fills again from the start, and the screen is redrawn from left
to right. In roll it is 1: the ring is read without stopping, and the trace moves left.
If one read returns more than 4000 samples, phoenix prints "roll get data too much" and trims the
data (`ba178`).

**Front end** (0x7a, CH1 bits; CH2 has the same bits 8 bits higher, except ×2.5). Phoenix converts
the V/div index (2 mV .. 10 V = 2 .. 13) to bits with the table at `0xdaa90` (`bb990`):

| Bit | Meaning |
|---|---|
| 1 | ÷50 attenuator (500 mV/div and up) |
| 2 | coupling: 1 DC, 0 AC |
| 3-5 | gain: 20 mV/div × 1, 2, 2.5, 0.5, 5, 0.25, 10 (codes 0-6); 7 = input grounded (GND) |
| 6 (CH2: 7) | 0 = extra ×2.5 (2 mV/div only) |
| 0 (CH2: 8) | 1 at GND, otherwise a flag from the channel settings (most likely BW 20M; not verified) |
| 14-15 (of the word) | 00 when the trigger source is external, 11 otherwise (`c35b0`). Most likely they switch the D models' generator BNC to the trigger input (inferred; phoenix turns the generator off when external is chosen). The model ignores them |

So 2 mV = (0, 5, ×2.5), 5 mV = (0, 5), 10 mV = (0, 3), 20 mV = (0, 0), 50 mV = (0, 2),
100 mV = (0, 4), 200 mV = (0, 6), 500 mV = (÷50, 3), 1 V = (÷50, 0), 2 V = (÷50, 1),
5 V = (÷50, 4), 10 V = (÷50, 6). An off channel is kept at the 10 V setting. Phoenix corrects the
remaining error with calibration: `/dso/app/root/cali.dat` (2172 bytes, specific to each scope)
holds both ends of the offset DAC and the fine gain for each channel and range. "Fine" V/div is
phoenix's own scaling and writes nothing to the FPGA. With one channel on, the memory holds only
that channel (one sample per byte; phoenix reads 4000 bytes from 14 × 8 − 4032), and at fast time
bases the rate goes up to 1 GSa/s.

In normal mode phoenix computes the read start from 14 (`b9854`): start = 14 × 8 − 8064
(at D=0; 4000 samples, trigger in the middle). So the FPGA ends the capture at 14 when the
post-trigger time runs out, and the trigger sample is 2032 samples (D=0) before that. When a delay
is set, phoenix does not change the read address; it changes only the pre/post-trigger times.

**Model** (with `acquire` on, the default; test signals on the inputs: on CH1 a sine with
amplitude `sine-mv` (1.5 V), on CH2 a square between 0 V and `square-mv` (2 V), at frequency
`freq-millihz` (1 kHz)):

* Sample period: from the rate registers, as the real FPGA must get it: the 3:2 divider when it is
  not 0 (4 ns × divider with the new form), otherwise the maximum rate for the channels and memory
  divided by 0x01's decimation (above). A capture holds (pre + post) / sample period samples, so every
  memory depth (4K, 40K, 400K, 4M, 8M points) has the right length and timing.
* Memory depth (`b61f8`, `b93e4`, `b5c54`): a capture is depth + 64 + 16 samples (more of the 64
  when compressed). Up to 40K it is in the `0x14000`-byte ring (40K × 2 channels fit), read raw with
  A1 from 14 × 8 back. Above 40K (0x00 bit 8) it is in an 8 MiB deep memory: raw reads are A2 at
  byte addresses from 28 (always 0 in the model; 2 bytes a sample with both channels on, 1 with one).
  When the screen holds more than 4000 samples, phoenix shows a compressed view of 4000 points per
  channel: 0x7d = 2 × (samples per point) − 1. Up to 40K it reads the view with A7 at the ring address
  of the first sample; above 40K it sends A5 (no data) with the start address + channel, writes 0x7e
  (the record length / the factor, 16 bits), polls 13 bit 5, and reads A3 at address = channel. The
  model's view is one (min, max) pair, in the order they occur, for each 0x7d + 1 samples: what the
  register suggests; the real FPGA's format is not known. Whole records (Quick Fetch,
  `:WAVeform:DATA:ALL?`) are read raw. The model keeps no memory: every sample is computed from its
  time, so a 4M or 8M record takes no RAM in QEMU.
* At normal time bases the capture runs on the virtual clock: 0x7f → pre-trigger fills (state 1) →
  waiting for trigger (state 2) → post-trigger fills → data ready, bit 0 = whether it was a real
  trigger. Trigger: the first moment the source's test signal crosses the level with hysteresis,
  computed analytically (asin for the sine) and snapped to the sample grid. In Auto, if there is no
  trigger within 100 ms, the model triggers by itself (the trace drifts, "AUTO"). In Normal/Single
  it waits ("READY"). Force triggers at once. The external and Line sources have no signal, so they
  never trigger. Bulk reads are timed relative to the trigger moment. The trigger sample is at
  14 × 8 − 2 × the number of post-trigger samples; this address is locked when the capture ends
  (scrolling works in STOP).
* In scan/roll the ring pointer advances with the virtual clock (from zero when 0x2c or 0x7f is
  written), the field reads "> 2", and there is no trigger. A ring position is converted to the time
  it was taken, so the signal runs without breaks across reads, ring wraps and restarts.
* The front end is assumed calibrated: V/div comes from 0x7a (table above), 0 V is at the channel's
  zero code (0x27/0x3e), one division is 25 codes; codes are clipped to 0-255. AC removes the mean
  (square ±1 V), GND makes the input 0 V. The offset DAC and fine gain (0x72/0x73, 0x40/0x41,
  0x44/0x46) are received but not used: the assumption is that on the real scope, calibration makes
  them correct the analog error fully. Trigger levels are ADC codes, so the trigger works on this
  scale too.
* With one channel on (0x00 bit 2/3), the memory address is the sample directly, with that
  channel's signal.
* With `dut-fc-hz` set (`DUT_FC=`), the test signals follow the signal generator instead: CH1 is a
  sine at the frequency in 0x52–0x54 with the amplitude in 0x57 (`dds-lsb-per-vpp` per Vpp,
  default 244), 0 when 0x50 bit 0 is set; CH2 is the same sine through an RC low-pass with that
  corner (gain 1/√(1 + (f/fc)²), phase −atan(f/fc)). A wave table that is not a sine (Square,
  Ramp, Exp, an ARB slot …: more than 3 codes rms from a fitted sine) is played instead: CH1 is
  the table, interpolated, times the amplitude; CH2 is the table through the RC (each harmonic
  times 1/(1 + j·k·f/fc), worked out again when the frequency or the table changes), and the
  edge trigger fires where the table's codes cross the level. A sine table keeps the analytic
  sine. `$X qom /machine/fpga wave` describes the last table. CH2 has no trigger in this mode.
* With `gen-to` 1 or 2 and `dut-fc-hz` 0, that channel sees the generator while its output is
  on (0x50 bit 0 clear): the table or sine, its amplitude, and its offset from 0x58
  (`dds-lsb-per-v` per volt around 0x400000: 1 V = 1,000,000, inferred from what phoenix
  writes), and the frequency counter and the trigger follow. Off, the channel has its test
  signal again. AM, FM and bursts work as the registers say
  ([FPGA_INTERFACE.md](../../../../docs/FPGA_INTERFACE.md#modulation-and-burst)): the table's
  two halves, a burst by hand (`:DDS:BURSt:TRIGger`) and at the edges of EXT. The trigger on
  such a signal is searched sample by sample, at most 40,000 steps back from now, so it can
  miss an edge that a real scope would see.
* A finished capture stays as it was taken: the V/div, coupling, sample period and signal of
  its moment belong to it. Another V/div in STOP does not change the codes phoenix reads.
* `noise-mlsb`: noise of the converter, in thousandths of a code rms (0: none, an ideal
  8-bit converter).
* `air`: radio stations at CH1, added to what else is there, for the [SDR](../../../../docs/SDR.md). Up to 16, as `KIND:HZ:MILLIVOLTS` with a blank between two;
  `""` turns them off. `fm`: a tone (440 Hz or 1 kHz by turns), the 19 kHz pilot and RDS with a name (`DSO 1`), a radio text and the kind Pop music. `nfm`: 1 kHz at 2.5 kHz of deviation.
  `am`: 800 Hz, 60 %. `usb`, `lsb`: 700 and 1900 Hz. `cw`: dots, ten a second. They go through the converter like any signal: V/div, rate and folding are real.
  `pal`: an analog TV station for the [TV](../../../../docs/TV.md) (PAL B/G; HZ is the picture's carrier, MILLIVOLTS its height at the sync tip): colour bars,
  grey steps, gratings of 1 to 4 MHz and a moving white square; the sound 1 kHz at 30 kHz deviation, 5.5 MHz higher and 14 dB under it. The same station
  as the TV's tests make on a PC (`tests/tv/tvgen.h`). Example: `pal:55.25e6:300`.
  `dab`: a DAB block for the [DAB screen](../../../../docs/DAB.md) (HZ is its middle, MILLIVOLTS rms), one of three made-up ensembles by turns
  (eight, three and five stations); the same transmitter as in the tests (`tests/dab/dabgen.h`). Example: `dab:223.936e6:3 dab:227.36e6:2`.
* With `dut-diode-ohm` set as well (`DUT_DIODE=`), CH2 is the voltage across that resistor in a
  series circuit generator → silicon diode → resistor → ground: the diode is
  Is(e^(Vd/Vt) − 1) with Is = 1e-14 A, n = 1, Vt = 25.85 mV (about 0.655 V at 1 mA and 0.714 V
  at 10 mA), solved by Newton's method for each sample. CH1 is the generator (sine or table).
* (The real counters stand at 0 until W 0x24 is written, and count at each channel's own level in W 0x13 to
  W 0x16; these always count.)
* Frequency counters: R 0x04 (CH1) and R 0x06 (CH2), read as one 32-bit value each, give
  the test signal's periods in the gate of W 0x24 (8 ns cycles; phoenix sets 1 s, so Hz, and
  10 ms in Auto Set), and R 0x20 and R 0x23 (48 bits) its period in 8 ns cycles, when it is
  10 codes high or more at the channel's V/div, and 0 otherwise (in `dut-fc-hz` mode CH2's
  height is the RC's output). phoenix shows them as its frequency measurement
  (`:MEASure:CHANnel<n>:FREQ?`, the on-screen counter) and Auto Set uses them: it finds
  500 µs/div for the 1 kHz sine, 10 ms at 50 Hz, 5 µs at 100 kHz, 100 ns at 4 MHz.
  `counter-off` = 1 makes them read 0, as a scope without them would (`dsomod cal resp` then finds the frequency from
  records).
* Extremes: R 0x08 (CH1) and R 0x09 (CH2) give the test signal's highest (high byte) and
  lowest code, which Trigger → 50%, Auto Set and dsomod's Auto Level read.
  Other registers read 0 (changed with `poke`).

```bash
QEMU_EXTRA="-global hantek-dso-fpga.debug=1" suniv/run.sh --headless   # every frame to podman logs
QEMU_EXTRA="-global hantek-dso-fpga.freq-millihz=700" ...  # 0.7 Hz for slow time bases
$X qom /machine/fpga freq-millihz 50000    # can also change while running (50 Hz)
$X qom /machine/fpga sine-mv 5             # CH1 sine amplitude 5 mV (to try 2 mV/div)
$X qom /machine/fpga counter-off 1         # the frequency counters read 0
$X qom /machine/fpga square-mv 3300        # CH2 square 0 .. 3.3 V
$X qom /machine/fpga dut-fc-hz 5000        # the generator through a 5 kHz RC low-pass to CH2 (0 = off)
$X qom /machine/fpga dut-diode-ohm 100     # CH2: 100 ohms in series with a diode (needs dut-fc-hz; 0 = off)
$X qom /machine/fpga gen-to 0              # no cable from the generator (1: to CH1, 2: to CH2)
$X qom /machine/fpga noise-mlsb 500        # half a code rms of noise
$X qom /machine/fpga log 1                 # every frame to podman logs, with the time in us ("@..."); 0 = off
$X qom /machine/fpga acquire false         # data ready goes low, the trace is not updated ("-global ...acquire=off")
$X qom /machine/fpga status 0x842          # base value of 13
$X qom /machine/fpga poke 26=0x100         # read value of any register
$X qom /machine/fpga poke                  # non-zero ones: "0x0d: rd 0x09c2 wr 0x8000" (rd = what phoenix sees)
GDB=1234 suniv/run.sh --headless; gdb -batch -x suniv/fpga-trace.py   # phoenix's calls
```

`fpga-trace.py` sets gdb breakpoints on the helpers above and writes every call, with its arguments
and caller address, to `build/suniv/fpga-trace.log` (`FT_SECONDS=60`). The addresses are for phoenix
20250418 (installed by the 0.1.0 UPK, md5 `c2a4d091…`). The phoenix in the `FRESH=1` factory dump is
a different version, and the breakpoints do not hit there. If gdb exits without detaching, QEMU keeps
the breakpoints and the VM stays in the "debug" state at the next hit: `gdb -batch -ex 'set architecture arm'
-ex 'target remote 127.0.0.1:1234' -ex detach` clears this (the script does it itself).

## The screens against the signals (`check_screens.py`)

`python3 suniv/check_screens.py INSTANCE [PART ...]` (in `emu/`) puts signals of known
frequency and height on the inputs, opens dsomod's screens and compares what they say:
phoenix's own measurements, FREQ and PERIOD at 50 to 449 MHz and on 4K, 40K and 400K records
with the note about a too slow sample rate (`fast`), the spectrum's marker over 8 decades of
settings and, in Extended mode, up to 449 MHz (`fastspec`), the peak table (Zoom off and on),
Harmonics, a square's lines and channel power, the generator's
waves, AM and FM lines, sweep and burst, a Bode plot of an
RC, the curve of a diode, Segments, and record reads that are cut off or have no record. It shows that the
arithmetic and the use of phoenix's scale and rate are right. It says nothing about the
analog input of a real scope. It changes the instance's settings.

## Verified (2026-12-06)

* **Stock firmware** (DSO2C10 dump):
  * Kernel 5.2 boots. The NAND says "Winbond SPI NAND was found", and 6 MTD partitions show up.
  * UBI attaches with fastmap, UBIFS recovery runs, and the rootfs mounts.
  * The phoenix GUI shows at 800x480 on VNC (Hantek title, grid, CH1/CH2, "Hardware initialize" progress).
  * The login prompt comes in about 7 s. Before the TCON vblank model, DRM hung for 30 s.
* **Network kernel** (`Linux-5.2.0-licheepi-nano+net`, XZ, 2475688 bytes):
  * Boots with the scope's DTB. TCP/UDP are present; UBI/UBIFS and phoenix work the same as on the stock kernel.
  * The stock `.ko` files (spi_fpga_tn652, afg3050_kbd, usbtmc) load without a version mismatch.
* **`dsomod kernel` on the real spinand driver** (not on nandsim):
  * `info` and `check` show the partition correctly (mtd3, 6 MiB, 128 KiB blocks, 0 bad blocks).
  * `flash` erased 24 blocks, wrote them and verified them. The backup came out byte-for-byte
    identical to the platform-tools uImage (the FEL recovery image).
  * On reboot the network kernel booted. After writing back from `kernel_orig.uImage`, the stock
    kernel booted (stock, network, stock: a full round trip).
* `reboot`: clean shutdown, watchdog reset, the kernel is loaded again from NAND.
* A 3.5 MiB uImage is rejected, as U-Boot does; no output reaches the console (it does not boot on the scope either).
* **Front panel**:
  * The stock `fpga_i2c_kb.ko` gets the PE4 interrupt (`sunxi_pio_edge 36 Edge msp430`) and reads every code.
  * Phoenix reacts to the keys: CH1 and Utility menus, language change with F1, Help screens,
    AutoSet, Run/Stop, Single.
  * The knobs work: time/div 500us → 1ms → 2ms → 5ms; V/div 5V → 10V.
  * Phoenix writes the LEDs (0x54).
  * `dsomod menu` can be used with the panel alone: select with the V0 knob, enter with a V0 press, go back with Menu.
  * HOTKEY: while phoenix runs (with nograb.so), holding the Menu key for 3.5 s opens the menu.
    Holding it for 6 s and releasing it does not close the menu either (the menu waits for the keys to be released).
    Exit → "Leaving dsomod..." → reboot → phoenix.
* **SCPI over the network** (nograb.so → `pscpi.c`, `USBNET=1`): phoenix's own parser works without
  USB plugged in. `dsomod scpi '*IDN?'` works, and channel/time base/trigger/acquire/DDS queries and
  settings show on the screen. `:SYSTem:ERRor?` returns the error, and the front panel does not lock.
  `:MEASure:CHANnel1:ITEM? VPP` takes ~1 s (phoenix's own 600 ms wait) and also answers while RUN is
  stopped. The web's `#MEAS` path fetches 32 values for 5 channels in ~0.1–0.2 s, and the values match
  the ITEM? answers. The web page, tested with headless Chrome: Settings, Generator, Measure, SCPI
  console (Tab completion, error reading, binary answers), full screen and `?view&values`. During an
  SCPI bulk query that takes 15 s, the screen keeps streaming (child process).
  TCP 5025 (the QEMU running at that time had no forward, so through an SSH tunnel `-L 15025:127.0.0.1:5025`):
  `*IDN?`, query/setting, a combined query with `;`, two commands + CRLF in the same packet, `:SYSTem:ERRor?`,
  factory command → -113, `:WAVeform:DATA:ALL?` packets + `\n`, a 5000-byte line was dropped,
  30 connect-query-close cycles 30/30, 8 parallel connections, the 9th was refused. When the web
  server stopped, the open connection closed and no child process was left. While the dsomod menu is
  open (no phoenix), the connection closes at once.
* **UPKs** (`push` + `emu-update`, starting from the factory dump):
  * `dso3kb_dsomod_0.1.0.upk`: official 20250418 + 5 mods; `/dso/app/app` is patched, phoenix
    runs with `LD_PRELOAD=nograb.so`, the watcher and dsomod-net run.
  * `dso3kb_dsomod_kernel_net.upk` (USB = tmpfs): backups verified, 24 blocks written and
    verified; the network kernel booted, and the stock `.ko` files, phoenix and the panel work.
  * `dso3kb_dsomod_uninstall.upk`: the mods are gone, `/dso/app/app` has the same md5 as the official
    file; with the network kernel installed, `/etc/dsomod/kernel*` is kept.
  * `dso3kb_dsomod_kernel_stock.upk`: wrote the kernel back from the scope's own backup, `/etc/dsomod`
    was deleted, and the kernel partition is byte-for-byte identical to the factory dump.
* **EEPROM** (`EEPROM=<file>`): `dsomod eeprom-dump` read the 256 bytes through the real sun6i I2C
  driver, and the md5 matches the file; phoenix's startup did not change.
* **USB** (`USB=1`, the stock kernel's own `musb-hdrc` sunxi driver):
  * When `usb_bord_mount.sh` switches to host mode ("Changing dr_mode to 1"), the stick is detected
    as **high-speed**: usb-storage, `sda: sda1`, and mdev mounts it on `/mnt/udisk` (about 2 s).
    The USB icon shows in phoenix's bottom bar.
  * Phoenix's **Utility → Update → Update Firmware** list shows the 5 UPKs on the stick.
    `dso3kb_dsomod_0.1.0.upk` was installed from there: phoenix's own gpg/tar steps, "Updating..."
    progress, 5 mods, reboot; the install log was written to the stick.
  * `dso3kb_dsomod_backup.upk` also ran from the Update menu: a 157 MB backup was written to the stick
    (about 6 min). After the reboot, all 39 files read back from USB match `MD5SUMS`;
    the mtd0-3 and mtd5 copies are byte-for-byte identical to the NAND image on the host.
  * Plug/unplug (`usb-unplug` / `usb-plug`): mdev unmounts and mounts again. Unplugging during a read:
    I/O errors, a clean "USB disconnect", and the kernel and QEMU stay up.
  * `dsomod_menu` trigger file: put into the image while the stick was unplugged; when the stick was
    plugged in, the dsomod menu opened and the file became `dsomod_menu.used`.
  * Hub: without `port=1`, QEMU puts a full-speed `usb-hub` in between by itself. The hub and the
    stick behind it enumerated too (`usb 1-1.1`).
* **USB Ethernet** (`USB=1 USBNET=1`: hub, with the stick and `usb-net` behind it): the 0.1.0 and
  network kernel UPKs were installed from the Update menu. On the network kernel, `cdc_ether` → `usb0`;
  dsomod-net got a DHCP lease (10.0.2.15) and started dropbear. From the host, `ssh -p 2223` logged in
  with a key, and the password was refused. 2 MB went each way (md5 matches, 4 MB in 5.6 s).
  Details: `../docs/NETWORK.md`.
  * This test found a bug in the model, and it was fixed. Interrupt endpoints were processed without
    waiting for RXINTERVAL. The notification endpoint of `usb-net` never returned NAK, so there were
    hundreds of thousands of MUSB interrupts per second (load 9 in the guest, DHCP took 8 min). Now
    there is one transaction per interval: ~32 interrupts/s, and hub + stick + network are detected in ~2 s.
* **Measurement FPGA / traces**: from the factory boot on, phoenix gets past "Hardware initialize"
  and draws the traces of both channels.
  * The time base behaves physically: at 50 µs/div one period of 1 kHz takes 20 divisions
    (the screen is 16 divisions); at 10 ms/div the trace is a compressed band. Run/Stop freezes the trace.
  * 100 ms/div YT = scan: the new sweep writes over the old trace from left to right, with a gap between them.
  * Horizontal → Mode → ROLL: the trace moves left without breaks (0.7 Hz, ~395 px in ~0.8 s), and
    there is no "too much" warning. XY mode is correct too (CH1 sine × CH2 square = two horizontal lines).
* **Trigger** (edge):
  * The trigger point is on the trigger marker on the screen, within 1 px: at 500 µs/div, 5 µs/div (50 MSa/s),
    100 ns/div (500 MSa/s) and 20 ns/div, where phoenix does sin(x)/x interpolation; also at 20 ms/div
    in a normal capture.
  * Source CH1/CH2, slope rising/falling: the crossing is exactly on the level line. Together with the
    front end: 500 mV/div, CH1 zero 40 steps down (code 138), T 300 mV = code 153: the rising crossing is
    1 px from the marker. external: no trigger; "AUTO" and a drifting trace in Auto.
  * In Auto, with the level outside the signal, the trace has a different phase in every frame ("AUTO");
    with the level inside the signal, it is steady, "TD".
  * In Normal, with the level outside the signal: "READY" and a frozen screen; each Force gives one frame;
    Single takes one frame and goes to STOP. In STOP, horizontal scrolling moves the trace together with the marker.
  * Horizontal position: at D = 3.7 µs / 0 / −8.8 µs the trigger point stays with the marker (362/399/487 px),
    and the period does not change.
* **Front end** (measured on the screen, 50 px/division):
  * Default (1 V/div): the CH1 sine is ±1.49 divisions around its marker (+2 divisions), the CH2 square is
    −2.02 .. 0 divisions (0 V at the marker, 2 V two divisions up).
  * V/div: CH1 at 2 V ±0.77; at 500 mV, from −1 division to the top of the screen; CH2 at 500 mV −2 .. +2;
    a 5 mV sine is ±1 division at 5 mV/div and ±2.5 divisions at 2 mV/div (the ×2.5 stage).
  * Position: 20 steps = 20 codes; the marker and the trace move 0.8 divisions together.
  * CH2 AC: the square is ±2 divisions around the marker (500 mV/div); GND: a flat line at the marker.
  * Single channel: CH1 alone at 200 µs and 50 ns/div (1.00 GSa/s, 4 MHz: period 250 px) and CH2 alone
    at 50 ns/div (1 GSa/s) are correct. With two channels, 500 MSa/s. Scan (100 ms/div, 2 Hz) did not change.
* **Memory depth** (2026-12-09; whole records read with `GET /api/wave?fmt=raw`, which runs
  phoenix's `:WAVeform:DATA:ALL?`, and checked with `tests/instruments/rec_check.py`):
  * 40K at 200 µs/div: 12.5 MSa/s in phoenix's header, the sine at 1000 Hz. 40K at 5 µs/div with
    the position at −3.3 µs: 500 MSa/s, no break in the sine.
  * 400K, both channels, 200 µs/div: 125 MSa/s, 3.2 ms, 1000 Hz (read in 44 s).
  * 4M, both channels: 4,000,000 samples per channel at 125 MSa/s, 32 periods, no break (read in
    4 min). 8M, CH1 alone: 8,000,000 samples at 250 MSa/s, 32 periods, no break (4.4 min).
  * The screen at 40K, 400K and 4M (200 µs/div; "12.50MSa/s 40Kpt", "125.00MSa/s 4Mpt"): the 1 kHz
    sine and square as at 4K, phoenix's FREQ 1.00 kHz, "TRIG'D". It is drawn from the compressed
    views (A7 at 40K, A5/0x7e/A3 above).
  * Phoenix writes 3:2 in the new form with the model's version: 5 at 50 MSa/s.
  * Memory depth 400K → 4K → 40K over SCPI, then two record reads, three times: every read ended
    (3 s each) and was right, and SCPI kept answering. The freeze in docs/KNOWN_ISSUES.md (Quick
    Fetch) came from the old model: it never set 13 bit 5, so after the 400K step phoenix's FPGA
    thread waited for the compressed view for ever, holding the lock the record read needs.

* **Real WiFi dongle** (`HOSTUSB=0cf3:9271`, AR9271): high-speed detection, `ath9k_htc` firmware
  load (control transfers), HTC (interrupt + bulk endpoints), `wlan0`, `iw scan` 8 BSS.
  Idle MUSB interrupts ~1.6/s. After the guest loads the firmware, the device's `bcdDevice` becomes
  ff.ff. When QEMU releases the device, the host detects it again under a new number, with "device
  firmware changed". The same happens on a guest reboot (verified), and worse: the PC's ath9k_htc can
  load the firmware again on top of the running firmware and hang, and the next QEMU start then waits
  for it and hangs too (`qemu-system-arm` in D state, `ath9k_hif_usb_disconnect`; recovery: unplug and
  replug the dongle). **Safe shutdown with the AR9271:** run `rmmod ath9k_htc` in the guest before you
  quit QEMU or reboot the guest. When the driver is removed, it sends a reboot command to the firmware,
  and the firmware returns to ROM. QEMU's reset is then a clean reset on the PC with the same number,
  and the PC's driver takes the dongle back without problems (verified). Installing UPKs without the
  dongle is easiest (emu-update does `reboot -f`).
  TR: after `iw reg set TR`, `iw list` shows channels 12-13 enabled at 20 dBm and 14 disabled.
  RT5370 (`HOSTUSB=148f:5370`): `rt2800usb`, `wlan0`, `rt2870.bin` when the interface comes up, `iw scan`
  6 BSS; idle ~42 interrupts/s (rt2x00 link tuning).

## Gaps

* **FPGA**: the measurement path gives test signals only.
  * Edge trigger only: the other types (Type menu), holdoff and 0x0a (`0x007c`, meaning
    unknown) are ignored. The threshold the hysteresis is set from is a guess (not verified on a scope).
    The Auto timeout (100 ms) is a guess.
  * The front end is assumed calibrated: the offset DAC (0x72/0x73) and fine gain (0x40/0x41, 0x44/0x46)
    do not affect the trace, so phoenix's calibration (`cali.dat`) or Self Cal cannot be tested
    here. No bandwidth limit: BW 20M (most likely 0x7a bit 0/8) is ignored, and at fast
    time bases phoenix's sin(x)/x draws ringing at the square's edges. AC coupling removes the mean
    fully (no low-frequency corner, no tilt).
  * The FPGA version (read 10) is inferred: `0x3209`, the name of the bitstream package that comes
    with phoenix 20250418. With it phoenix takes the 250 MHz / rate divider; the old form cannot hold
    phoenix's own rates (50 MSa/s would be 62.5), so the real FPGAs are most likely new ones.
  * If an off channel is the trigger source, the model sees that channel with phoenix's off-channel
    setting (10 V/div), and the level is never reached ("AUTO"); how the real scope behaves is unknown.
  * Deep memory: the format of the compressed views (A7, A3) is a guess, one (min, max) pair per
    0x7d + 1 samples in the order they occur; the real FPGA may order the pair differently or
    average. Read 26 (trigger address) is not set (the reads checked above take their addresses from 28), and bits 2-4 of 13
    (trigger position inside the 8-byte group) read 0: the model's trigger is always at the start of
    a group. Reading a whole 4M or 8M
    record through phoenix's SPI path is slow in QEMU (about 4 minutes for 4M with both channels).
  * When the source changes, phoenix does not write the new source's level registers until the level
    knob is turned. The model follows the registers, so in the meantime it triggers with the old level
    (this may be the same on the real scope; not verified).
  * When booting in roll, the top bar shows "0.00Sa/s" (phoenix does not write 0x0d-0x0f in that case;
    how it looks on a real scope is unknown).
* The **EEPROM** has no contents: phoenix can read calibration from it, so an empty EEPROM was not
  made the default. A real dump is given with `EEPROM=<file> suniv/run.sh` (its copy is
  `build/suniv/eeprom.bin`; `EEPROM=1` reuses that copy). What the guest writes stays in memory until
  QEMU exits and is not written back to the file: QEMU's block layer rounds a 256-byte file up to 512,
  and at24c does not accept that.
* The MSP430 status read through `/dev/msp430` (write `00 80` + read) returns zeros; the real contents are unknown.
* **USB**: host role only. In the device (gadget) role the registers exist, but nothing goes out on
  USB. No DMA (the sunxi driver does not use it either; it uses PIO). Isochronous transfers were not tried.
  QEMU reaches devices behind a hub directly by address; split transactions and the hub address registers
  (TXHUBADDR/PORT) are ignored. A real USB device can be attached with `HOSTUSB=` only to the root port,
  and only alone (a high-speed device cannot sit behind the full-speed `usb-hub`).
* When QEMU is closed, the stick stays mounted: the "FAT-fs: Volume was not properly
  unmounted" warning on the next plug-in is expected.
* **BROM/SPL/U-Boot are not run** (they are emulated, as described above).
* SPI-NAND writes are slow: in emulation a 2.4 MB kernel flash takes about 70 s. This time does not
  reflect the speed on the scope.

## Files

* `qemu/`: new files copied into the QEMU source tree (`hw/arm`, `hw/intc`, `hw/misc`,
  `hw/ssi`, `hw/block`, `hw/display`, `hw/input`, `hw/usb`, `include/hw/...`).
* `patches/`: fixes to QEMU's own files.
  * `0001-usb-storage-short-pad.patch`: when the SCSI answer was shorter than the CBW asked for,
    usb-storage padded the rest of the packet with zeros up to **the whole packet**, not up to the
    CBW's remaining length. EHCI/xHCI give the device room for the remaining URB, so the bug does not
    show there. MUSB, however, gives wMaxPacketSize (512): 512 bytes came back for a 96-byte
    REQUEST SENSE, and Linux got `-EOVERFLOW` and reset the device.
* `apply-overlay.sh <qemu-src>`: copies the files, adds the Kconfig and meson entries
  ("# dsomod: suniv machine" marker; they are refreshed when the additions change), applies
  `patches/*.patch` once, and writes `configs/devices/arm-softmmu/suniv.mak` (usb-storage and usb-hub included).
* `build-qemu.sh`: downloads/unpacks (`../dl/qemu-11.1.4.tar.xz`), applies the overlay, and builds
  `arm-softmmu` with only this machine (`--without-default-devices`).
* `run.sh`, `sunivctl.py`: running and scripted use.
* `tools/perf.py`: captures per second, CPU shares, key latency and a profile, for any firmware
  ([docs/emulator.md](../../../../docs/emulator.md#comparing-speed)). It uses these additions, which
  do nothing until asked:

  | Where | What |
  |---|---|
  | `-global allwinner-sun6i-spi.timed=on` (`mod-clock-hz=`, default 200 MHz) | a transfer takes 8 clocks per byte of the rate in the controller's CCR register; default off: at once |
  | `/machine/fpga` `counters` | read only: guest time, captures started and read, bytes and frames read |
  | `/machine/soc` `pc-sample-us`, `pc-samples` | notes the program counter every N guest microseconds (0: off); reading `pc-samples` gives the list and empties it |
