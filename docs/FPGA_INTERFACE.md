# The measurement FPGA: interfaces

This page describes how the scope's Linux side talks to its FPGA: how the FPGA is loaded at
boot, how the front panel keys and knobs reach Linux, and how phoenix (Hantek's scope
application) reads and writes the FPGA's registers. It is written for dsomod developers and
for anyone who wants to drive the hardware directly.

> [!IMPORTANT]
> Nothing on this page was tested on a real scope. Every fact carries one of these labels:
>
> - **(code)**: read from Hantek's binaries (phoenix 20250418, the kernel modules, the tools
>   in the update packages) or from Hantek's published GPL driver source.
> - **(emulator)**: seen while phoenix ran in the dsomod emulator
>   ([emulator.md](emulator.md)). The emulator's FPGA is a model written from the same code,
>   so it shows what phoenix sends, not what the real FPGA answers.
> - **(log)**: from a stock scope's boot log and strace of an older (2021) firmware.
> - **(inferred)**: a conclusion from the facts above that nothing confirms directly.

Addresses such as `0x5d8b4` are code addresses in phoenix 20250418 unless a kernel module is
named. They help anyone who checks this page against the binaries; dsomod does not depend on
them.

## Architecture

```text
 F1C100s/F1C200s SoC (Linux 5.2)                    Gowin GW2A-18 FPGA
 +--------------------------------+   SPI1 (PE8-PE10)  +----------------------------+
 | phoenix  -> /dev/spidev1.0 ----+---- PE7 = CS ----->| SSPI config port           |
 | cfg_fpga -> /dev/tn652_fpga_cfg|   (GPIO, by hand)  | register / bulk port       |
 |                                |   PE5 RECONFIG_N ->| ADC capture, sample memory |
 |                                |<- PE4 READY / IRQ -| trigger, counters, DDS     |
 |                                |<- PE6 DONE --------| relays, offset DACs, beep  |
 | fpga_i2c_kb -> I2C0 addr 0x37 -+---- PD12/PD0 ----->| key matrix + LED scanner   |
 | tp-adc  <- PA3 (board ID)      |                    | (inferred)                 |
 +--------------------------------+                    +----------------------------+
```

- The FPGA is a Gowin GW2A-18 (code: the bitstream header carries IDCODE `0x0000081B`).
- Both the configuration driver and phoenix use SPI controller 1 (code: device tree, the
  driver and phoenix). The device tree has two devices on it, `spidev@0` (phoenix) and
  `tn652_fpga@1` (the configuration driver), but the controller's own chip select is not
  routed: both drivers drive the real chip select, GPIO 135 (PE7), by hand (code).
- The front panel is read over I2C bus 0 at address `0x37` (code). The device tree calls this
  device `msp430` and the input device is named `afg3050_kbd`; both names come from other
  Hantek products. The keypad logic is most likely inside the FPGA (inferred: its interrupt
  arrives on PE4, the FPGA's READY pin, and the driver may only be loaded after the FPGA is
  configured).

## Boot: loading the bitstream

Source: code, except where marked.

1. phoenix itself loads the FPGA. During start-up (`app_device_init`, `0x5d8b4`) it runs
   `/dso/etc/load_fpga_kb.sh`.
2. The script loads `spi-fpga-tn652.ko`, runs
   `/dso/app/cfg_fpga /dev/tn652_fpga_cfg psram_board_test.fs.bin`, then loads
   `fpga_i2c_kb.ko`. A line that would load `tp-adc.ko` is commented out in every package.
3. Update packages copy the bitstream to `/lib/firmware/psram_board_test.fs.bin`; the kernel
   loads it from there with the firmware loader.

### spi-fpga-tn652.ko

The shipped module matches Hantek's published source (code: strings, constants and timings
agree).

Pins (sunxi GPIO numbers):

| GPIO | Pin | Gowin pin | Use |
|---|---|---|---|
| 133 | PE5 | RECONFIG_N | output; pulsed low at module load |
| 132 | PE4 | READY | input during configuration; later the keypad interrupt |
| 134 | PE6 | DONE | input; high when the FPGA runs |
| 135 | PE7 | SSPI chip select | output; held by the module until configuration succeeds |

When the module loads it sets the SPI device to mode 3, 8 bits, 20 MHz, drives RECONFIG_N
high, low for 100 µs and high again (this clears the FPGA), and creates the misc device
`/dev/tn652_fpga_cfg`. The device has only `open`, `write` and `release`: no `read`, no
`ioctl`, no sysfs files.

Writing a file name to the device starts a configuration:

1. The driver copies 128 bytes from the caller as the file name and asks the firmware
   loader for that file. Files shorter than 500 bytes are refused.
2. It reads the FPGA's ID: command `0x11`, 4 bytes back. The answer is not checked.
3. After 1 ms it sends `0x15` (configuration enable) at 10 kHz.
4. It sends `0x3B` (write SRAM), keeps the chip select low, waits 100 µs and sends the whole
   file unchanged, padding and header included, in 20480-byte pieces at 10 MHz.
5. It sends `0x3A` (configuration disable) and waits 100 µs.
6. It polls DONE every 100 µs, at most 101 times (about 10 ms; the source comment says
   100 ms). On success it releases GPIO 135 and `write()` returns 0. On a timeout it prints
   `FPGA CONFIGURE timeout.`, returns an error and keeps GPIO 135.

Between steps the chip select goes high and one dummy byte is clocked at 10 kHz. The
commands themselves use the device speed (20 MHz) except `0x15`.

Consequences and faults (code, consequences inferred):

- phoenix can only take GPIO 135 through sysfs after a successful configuration. After a
  timeout its chip select writes fail and the FPGA cannot be reached.
- If the firmware file is missing, the driver uses a null pointer and the kernel oopses.
- A configuration takes about 1.1 s (log: the `write()` of the file name returned after
  1.13 s; 907 418 bytes at 10 MHz alone take 0.73 s).

`cfg_fpga` only opens the device given as its first argument and writes the file name
given as its second. It returns -1 if either fails.

## Front panel: keys, knobs and LEDs

Source: code (`fpga_i2c_kb.ko`, compared with Hantek's source).

The driver registers the input device `afg3050_kbd` (bus I2C) and the misc device
`/dev/msp430`. phoenix reads the keys from the input device (log: it opens
`/dev/input/event0` and checks its name).

**Reading keys.** On each rising edge of GPIO 132 the driver reads 128 bytes from I2C address
`0x37` (a plain read, no register byte). Byte 0 is the number of codes that follow, bytes 1 to
n are the codes. In each code, bit 0 is 1 for "released" and 0 for "pressed", and bits 1 to 6
give the key-matrix point.

Matrix points and the key codes the driver reports:

| Point | Code | Key | Point | Code | Key |
|---|---|---|---|---|---|
| 0x11 | 1 | F0 (menu key 1) | 0x22 | 16 | CH2 |
| 0x13 | 2 | F1 | 0x2a | 17 | MATH |
| 0x1b | 3 | F2 | 0x0b | 18 | MEASURE |
| 0x2b | 4 | F3 | 0x01 | 19 | AUTOSET |
| 0x03 | 5 | F4 | 0x00 | 20 | SINGLE |
| 0x28 | 6 | F5 | 0x18 | 21 | RUN/STOP |
| 0x29 | 7 | F6 | 0x31 | 22 | trigger 50 % |
| 0x30 | 8 | TRIG | 0x33 | 23 | FORCE |
| 0x08 | 9 | SAVE/RECALL | 0x0a | 24 | CURSOR |
| 0x09 | 10 | ACQUIRE | 0x3b | 25 | PROBE CHECK |
| 0x02 | 11 | DISPLAY | 0x21 | 26 | HELP |
| 0x20 | 12 | HORIZONTAL | 0x1a | 27 | DEFAULT |
| 0x23 | 13 | PRINT | 0x10 | 28 | F7 |
| 0x12 | 14 | UTILITY | | | |
| 0x19 | 15 | CH1 | | | |

Knob pushes: CH1 vertical `0x15` → 29, CH2 vertical `0x3d` → 30, horizontal `0x35` → 31,
trigger level `0x25` → 32, multi-purpose `0x1d` → 33, CH1 volt base `0x2d` → 34, CH2 volt
base `0x05` → 35, time base `0x0d` → 36. Key and knob names are the driver source's names;
which physical control each code belongs to on a DSO2000 has not been checked against
phoenix's key handler yet.

**Knobs.** Each of the 8 knobs has two phase points:

| Knob | Points | Code right | Code left |
|---|---|---|---|
| CH1 vertical | 0x14, 0x16 | 37 | 38 |
| CH2 vertical | 0x3c, 0x3e | 39 | 40 |
| horizontal | 0x34, 0x36 | 41 | 42 |
| trigger level | 0x24, 0x26 | 43 | 44 |
| multi-purpose | 0x1c, 0x1e | 45 | 46 |
| CH1 volt base | 0x2c, 0x2e | 47 | 48 |
| CH2 volt base | 0x04, 0x06 | 49 | 50 |
| time base | 0x0c, 0x0e | 51 | 52 |

The driver decodes the two phases as a quadrature sequence and reports one event per detent
after four valid steps. A knob detent reaches user space as a key event with value 0 (the
driver sets the key's state bit first so that the input core passes the 0 on).

**LEDs.** Writing an `EV_LED` event to the input device sets the panel LEDs. The driver packs
LEDs 1 to 8 into one byte (bit 0 LED 1 ... bit 7 LED 8; the source names them V0, AUTOSET,
RUN, STOP, CH1, MATH, CH2, SINGLE) and sends it as a one-byte I2C write to `0x37`. Writes are
queued, sent 10 ms apart, and delayed by 50 ms when LED changes come faster than that.

**Other paths.**

- An `EV_FF` event written to the input device comes back out as a key event with the same
  code. This lets a program inject front-panel keys through the event device.
- `EV_SND` (click, bell) is accepted and ignored; the beeper is an FPGA register.
- `/dev/msp430`: `write()` sends up to 256 raw bytes to `0x37`; `read()` sends `0x00 0x80` and
  reads back the requested length (up to 256). A successful read returns 0, not the length.
  phoenix does not use this device.
- The driver can also poll the keys from a kernel thread instead of the interrupt, but that
  path is switched off in every build.

## Board ID ADC

Source: code.

`tp-adc.ko` uses the SoC's touch-panel ADC (registers at `0x01c24800`, pin PA3) as a plain
12-bit ADC and offers the last sample as a 4-byte `read()` on `/dev/tp_adc`. Hantek used it
to tell two board revisions apart:

- The 2021-06-30 "auto update" package ran `adc_test`, which reads the value and installs
  bitstream `SCOPE_TOP_V3202.bin` for readings from 3973 to 4095 and `SCOPE_TOP_V3002.bin`
  otherwise.
- phoenix's SCPI command `:PRIVate:HARDWare:INFO?` (`0x8afb0`) reads the same value and
  answers `PCB:<value>,FPGA:0x<version>`.

No stock script loads `tp-adc.ko` (the line is commented out), so on a stock scope this
command may find no device (inferred).

## Versions

Source: code (sha256 prefixes of the files in Hantek's update packages).

| File | Version (sha256 prefix) | Packages | Changes |
|---|---|---|---|
| `fpga_i2c_kb.ko` | 97151efc5e | 2020-11-18 to 2020-12-21 | prints every key and every interrupt to the kernel log |
| `fpga_i2c_kb.ko` | a61da9b398 | 2021-01-05 | interrupt message removed |
| `fpga_i2c_kb.ko` | 5a65238b82 | 2021-02-23 to 2025-04-18 | key messages removed |
| `spi-fpga-tn652.ko` | c7768fea71 | 2021-02-23 to 2025-04-18 | unchanged since it first appeared |
| `cfg_fpga` | f4ced042aa | all packages that carry it | unchanged |
| `tp-adc.ko` | 64dc5dd3ed | 2021-06-30 to 2025-04-18 | unchanged |

Packages before 2021-02-23 contain neither the configuration module nor the load script;
how those firmwares loaded the FPGA is not visible in the packages.

The FPGA reports its own version in read register 10 (see below). The bitstream files map to
these versions (code: the packages' names and phoenix's display of the value; the values
themselves were not read from a scope):

| FPGA version | Bitstream sha256 prefix | Packages |
|---|---|---|
| 0x3209 | 513e2fa2d7 | 2024-03-26, 2025-04-18 |
| 0x3208 | 20331043c1 | 2024-02-02 |
| 0x3205 | a5721f45c7 | 2022-08-19 to 2023-08-31 |
| 0x3203 | bc6c1bf9bf | 2022-01-18 to 2022-02-18 |
| 0x3202 | 0ff384e974 | 2021-05-10, 2021-08-14 to 2022-01-05 |
| 0x3102 (file name says V3002) | a4e6940614 | 2021-06-01 to 2021-07-14, 2022-05-17 |
| 0x3000 | b035e9193c | 2020-12-21, 2021-01-05 |

Four older bitstreams carry no version in their package name. A scope on the 2025-04-18
firmware most likely runs 0x3209 (inferred).

## The register port

Source: code; the strace facts are marked (log).

phoenix opens `/dev/spidev1.0` once (`fpga_spi_open`, `0xbbb54`) and sets SPI mode 3, 8 bits
per word and 50 MHz. Every access is one `SPI_IOC_MESSAGE(1)` under a mutex, framed by
GPIO 135 low before and high after. phoenix sets the GPIO through sysfs each time (export,
direction, value: nine system calls on each side of the transfer), so each register access
costs far more than its few bytes on the wire (log: the 2021 strace shows this pattern around
every transfer).

| Frame | Bytes sent | Answer |
|---|---|---|
| write register | `A8 reg hi lo` | none |
| read register | `A0 reg<<2 x x` | 16-bit value in bytes 2 (low) and 3 (high) |
| bulk read | `op a2 a1 a0 p0 p5` then dummy bytes | data from byte 16 on |
| bulk write | `A9 ...` | none (DDS wave table) |

Read and write registers are separate address spaces: write register 0x10 and read
register 0x10 are unrelated. Wider values are two or four 16-bit registers in a row, low part
first. phoenix keeps a copy of every value it wrote (the FPGA's write registers cannot be read
back).

Bulk reads come in pieces of 4000 data bytes (4016 with the header). This fits spidev's
default 4096-byte buffer (inferred; log: the 2021 strace shows 4016-byte transfers). The bulk
opcodes are `A1` (normal memory), `A2` (deep memory), `A3` (compressed result), `A5` (start
compression) and `A7` (display record).

The register map follows in the next revision of this page.
