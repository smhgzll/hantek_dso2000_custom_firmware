# The measurement FPGA: interfaces

This page describes how the scope's Linux side talks to its FPGA: how the FPGA is loaded at
boot, how the front panel keys and knobs reach Linux, and how phoenix (Hantek's scope
application) reads and writes the FPGA's registers, with a map of every register phoenix uses.
It ends with what is known about the bitstream and what dsomod relies on. It is written for
dsomod developers and for anyone who wants to drive the hardware directly.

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

- The FPGA is a Gowin GW2A-18 or GW2AR-18 (code: the bitstream header carries IDCODE
  `0x0000081B`); which one, and which chip on the board it is, see
  [Which chip is which](#which-chip-is-which-inferred).
- Both the configuration driver and phoenix use SPI controller 1 (code: device tree, the
  driver and phoenix). The device tree has two devices on it, `spidev@0` (phoenix) and
  `tn652_fpga@1` (the configuration driver), but the controller's own chip select is not
  routed: both drivers drive the real chip select, GPIO 135 (PE7), by hand (code).
- The front panel is read over I2C bus 0 at address `0x37` (code). The device tree calls this
  device `msp430` and the input device is named `afg3050_kbd`; both names come from other
  Hantek products. The keypad logic is most likely inside the FPGA (inferred: its interrupt
  arrives on PE4, the FPGA's READY pin, and the driver may only be loaded after the FPGA is
  configured). The bitstream fits: logic drives READY, and two pins look like an I2C device
  ([Decoded with Project Apicula](#decoded-with-project-apicula-2026-12-11)).

### Which chip is which (inferred)

A teardown of a DSO2D10 shows two large chips: one marked `LEMONTREE 2090`, a name with no
public data, and one with its marking ground off
([STOCK_ISSUES.md](STOCK_ISSUES.md#hardware-notes)). Nobody has read a real part number off
either. What the evidence points to, as of 2026-12-11:

**`LEMONTREE 2090` is the FPGA, most likely a Gowin GW2AR-18 with 64 Mbit of PSRAM inside
the package** (inferred):

- The bitstream's IDCODE `0x0000081B` is listed as "GW2A(R)-18(C)" in openFPGALoader's device
  table ([gowin.cpp](https://github.com/trabucayre/openFPGALoader/blob/master/src/gowin.cpp)):
  the GW2A-18 and the GW2AR-18 share it. The GW2AR-18 is the same FPGA with memory in the
  package: 64 Mbit of PSRAM in the packages whose name ends in P, or 64/128 Mbit of SDRAM
  ([Gowin's Arora II page](https://www.gowinsemi.com/en/product/arora-ii-fpga/)).
- The bitstream is called `psram_board_test.fs.bin`, in every Hantek package from 2021-01-05
  to 2025-04-18 (code: the packages).
- The longest record is 8M one-byte samples (one channel on), which is 64 Mbit; deeper than
  40 000 points phoenix sets a "deep memory" bit (W 0x00 bit 8). 40K points of two channels
  fit in the FPGA's own 828 Kbit of block RAM, 8M points do not (inferred). Owners who
  photographed the board named no memory chip
  ([EEVblog](https://www.eevblog.com/forum/testgear/new-hantek-dso2x1x-models/msg3515726/)).
- On EEVblog, one owner found the package and the layout of the printing a very close match
  to a Gowin chip, and an owner who traced part of the board numbered pins of this chip as
  high as 118, so it is not the 88-pin package; 144 pins fit
  ([EEVblog](https://www.eevblog.com/forum/testgear/new-hantek-dso2x1x-models/msg3553009/),
  [schematics thread](https://www.eevblog.com/forum/testgear/hantek-dso2xxx-schematics/msg4250503/)).
  Gowin lists the GW2AR-18 with 64 Mbit PSRAM in a 144-pin package (EQ144P).
- The bitstream itself, decoded with Project Apicula on 2026-12-11, uses 26 I/O sites that
  have no pin in the 144-pin package, as two groups of serialized bidirectional lines with a
  clock each: the shape of a memory inside the package. It also uses an I/O at pin 35 that
  only the GW2AR-18's 144-pin package has
  ([Decoded with Project Apicula](#decoded-with-project-apicula-2026-12-11)).

**The chip with the ground-off marking (U38) is the ADC, most likely a Mxtronics MXT2002: a
copy of TI's ADC08D500, two 8-bit converters of 500 MSa/s, in a 144-lead LQFP** (inferred;
nobody has read its marking). The FPGA programs it as an ADC08D500, interleaving included, but
it has 144 leads and the ADC08D500 has 128. The MXT2002, from a maker in Beijing, is the
ADC08D500's pinout spread over 144 leads, and fits everything below. The evidence, as of
2026-12-11:

- **Where it sits.** In the owners' photos the input amplifiers lead straight into it.
- **Its pin count.** In a photo of a DSO2D10 board published with the review in
  [STOCK_ISSUES.md](STOCK_ISSUES.md#sources), both chips have 36 leads on each side at the
  same pitch (counted from the brightness along each row of leads): two 144-pin QFPs of the
  same size. Next to `LEMONTREE 2090` the board has test points marked TDO, TDI, TCK and TMS,
  a JTAG port, which an FPGA has. The MXT2002 and TI's ADC08DL502 come in 144-lead LQFPs;
  the ADC08D500 has 128 leads.
- **Its outputs.** The bitstream receives 32 differential data lines at two bits per clock
  plus one differential data clock: four 8-bit ports, the output of a dual 8-bit ADC with
  1:2 demultiplexed LVDS outputs in double-data-rate mode
  ([Decoded with Project Apicula](#decoded-with-project-apicula-2026-12-11)). The
  ADC08DL502 has exactly these four ports (DI, DId, DQ, DQd), one data clock (DCLK) and one
  out-of-range output (OR); in its double-data-rate mode DCLK runs at a quarter of the
  sampling clock, 125 MHz at 500 MSa/s, and 64 bits per DCLK is 2 × 500 MSa/s.
- **Its serial port: the FPGA sends TI's frame.** A third-party schematic traced from a
  DSO2D15 board (V1.7, 2021-01-14;
  [pecostm32/Hantek_DSO2000](https://github.com/pecostm32/Hantek_DSO2000)) wires the FPGA's
  pins 142, 143 and 144 (MODE1, MODE2, MODE0) to U38's SDATA, SCLK and SCS. In the decoded
  bitstream, pin 143 is clocked from a small counter, pin 144 comes from a flip-flop, and pin
  142 from a LUT that selects one bit by a 5-bit counter. Evaluated for the counter's 32
  positions in order, pin 142 sends 11 zeros, a one, 13 bits from registers and seven ones.
  That is the serial frame of TI's ADC08D500 family (the ADC08DL502 data sheet, SNAS582B):
  32 bits, the fixed header `0000 0000 0001`, a 4-bit register address, 16 data bits; and in
  every register of the ADC08DL502 the lowest seven data bits must be 1 (its default words:
  Calibration 0x7FFF, Configuration 0xB2FF, the offsets 0x007F, the full-scale registers 0x807F, Extended
  Configuration 0x03FF, the clock phase registers 0x00FF and 0x007F). The AT84AD004's 3-wire
  port takes 19-bit words and the HMCAD1511 24-bit words; neither fits.
- **Its registers: the FPGA writes the ADC08D500's set, interleaving included.** The FPGA
  programs the ADC itself, from its own logic and four of phoenix's registers; simulated from
  the decoded bitstream ([What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc)),
  it writes exactly the registers the ADC08D500 data sheet (SNAS274F) lists as writable:
  Configuration, the I and Q offsets, the I and Q full-scale adjusts, DES Enable, DES Coarse
  Adjust and DES Fine Adjust. DES, dual edge sampling, makes both converters sample one input
  on alternate clock edges, at twice the rate. The FPGA turns it on whenever only one channel
  is on, points both converters at that channel's input, and gives both that channel's
  full-scale value. It never writes the ADC08DL502's Calibration (0h) or Extended
  Configuration (9h). On the ADC08DL502 and the ADC08DL500 (also 144 leads, the same
  registers) Dh is reserved and Eh sets the sampling clock's phase, and their data sheets
  describe no DES; the FPGA's words make sense only for an ADC08D500-style part.
- **Its calibration.** phoenix's gain calibration stores factors from 0x0000 to 0xFFFF for
  measured gains of 0.8 to 1.2 of target, and the FPGA sends them to the ADC as its
  full-scale adjust. That is exactly the ADC08D500's adjust range, 700 mV ± 20 %, with 0x8000
  at 700 mV: the calibration was written for that register
  ([The gain calibration is the ADC's full scale](#the-gain-calibration-is-the-adcs-full-scale)).
- **Its pinout.** The same schematic draws U38 with the ADC08D500's 128-pin library symbol
  (its author's guess, like the forum's), so its ADC pin numbers are not evidence, but its FPGA side matches the decoded bitstream pin
  for pin: the data pairs, the data clock on 50/51, `ADC_OR` on 52/54 and `ADC_CLK` out on
  105/106. Placed on the MXT2002's 144-pin layout (the ADC08DL502 has these signals on the
  same pins), each group of signals leaves U38 on the
  side nearest the FPGA pins it goes to: DId (pins 118–139) toward FPGA pins 3–30, DI
  (93–117), DCLK and OR (89–92) toward 32–54, DQ (64–88) toward 56–71 and DQd (42–63)
  toward 76–102; the analog inputs (12/13, 24/25) and the clock input (20/21) are on the side
  toward the input amplifiers.
- **Its supply.** The schematic feeds U38 from 1.9 V rails, `D1V9` and `A1V9`; the
  MXT2002, the ADC08D500 and the ADC08DL502 each run from a single 1.9 V supply.
- **A part with both: the MXT2002.** Mxtronics, a maker in Beijing, describes it in a
  two-page brief from 2013 ([archived copy](http://web.archive.org/web/20240712141522/http://www.mxtronics.com/n107/n123/c882/attr/2737.pdf); the maker's site did not answer on
  2026-12-11) as a dual 8-bit 500 MSPS A/D converter: a single 1.9 V ± 0.1 V supply, 1.4 W
  typical, an output clock of single or double data rate, twice the sample rate in a
  time-interleaved mode, a serial interface with a user mode, an adjustable input range and
  digital self-calibration. Each converter feeds a 1:2 demultiplexer and 16 LVDS lines (DI
  and DId, DQ and DQd), with DCLK, OR and CalRun beside them. The brief's overview also calls
  it radiation-hardened and gives up to 800 MSPS per channel; its title says 500. Its LQFP144
  pinout is the ADC08D500's 128 pins, names and order unchanged, with two unconnected (NC)
  pins added at each end of each side: an MXT2002 pin is the ADC08D500 pin + 2 on the first
  side, + 6 on the second, + 10 on the third and + 14 on the fourth, with NC at 1, 2, 35–38,
  71–74, 107–110, 143 and 144. That puts every signal of the pinout bullet above on the pin
  named there, and the serial port on 5 (SCLK), 6 (SDATA) and 141 (SCS). The brief gives no
  register map; a copy of the ADC08D500 would have the ADC08D500's (inferred). An owner of an
  OWON SDS7102, a scope built with a TI ADC08D500, found its board laid out for "a chinese
  clone of the ADC08D500 called MXT2000 which has a few extra unused pins but which is
  otherwise compatible" ([notes on the SDS7102](https://github.com/wingel/wingel.github.io/blob/master/_posts/2016-05-27-another-look-at-sds7102-hardware.md)); the data sheet those notes link is this
  MXT2002 brief.

| Candidate | Package (its data sheet) | 1 GSa/s on one channel | Fits |
|---|---|---|---|
| Mxtronics MXT2002 | LQFP144: the ADC08D500's 128 pins plus 16 NC (its brief) | yes: a time-interleaved mode at twice the rate | yes: 144 leads with each signal on the pin the board uses, two converters with 1:2 demultiplexed LVDS outputs, single or double data rate, serial interface, 1.9 V supply; its registers are not in its brief (the ADC08D500's, if it is a copy) |
| Mxtronics MXT2001 | LQFP144, in search results (its data sheet could not be loaded) | said to follow TI's ADC08D1000, 1 GSa/s per converter | not checked: its pinout and registers are not known to us |
| TI ADC08D500, the guess on EEVblog | 128-lead HLQFP, 20 × 20 mm, 32 leads a side | yes: DES, the two converters interleaved on one input | yes: serial frame, outputs, 1.9 V supply, and the registers the FPGA writes, DES included; no: 128 leads |
| TI ADC08DL502 | 144-lead LQFP, 20 × 20 mm | no: dual 500 MSa/s, one clock input for both converters, no interleaved mode in its data sheet | yes: pins, outputs, serial frame, 1.9 V supply; no: the FPGA's DES words, and it never gets its Calibration or Extended Configuration writes |
| TI ADC08DL500 | 144-lead LQFP | no, as the ADC08DL502 (the same registers) | as the ADC08DL502 |
| e2v (Teledyne) AT84AD004 | LQFP-144, 20 × 20 mm, 0.5 mm pitch | yes, "interlaced" 1 Gsps | no: its serial port takes 19-bit words |
| Analog Devices HMCAD1511 | 48-pin QFN, 7 × 7 mm | yes, four cores interleaved | no: 48 pins, eight serial lanes, 24-bit words |

So U38 takes TI's serial frame, has 144 leads with its signals where the MXT2002 has them,
and is driven as an ADC08D500 with DES. The MXT2002 fits all of it and no TI part does, so
U38 is most likely an MXT2002 (inferred); a relative of it, such as the MXT2001, cannot be
ruled out from outside the chip. The FPGA also has a strap for an ADC that cannot interleave
(pin 72); on the boards in the third-party schematic and the photo it allows interleaving.
Only the marking would settle the part (a ground-off marking can sometimes be read under light
from the side); the test on the real scope below checks the consequence that matters.

**What this means for 1 GSa/s** (inferred). The FPGA is built for real interleaving: with one
channel on, it asks the ADC to sample that channel's input with both converters on alternate
clock edges (in the third-party schematic CH1's amplifier drives the I input and CH2's the Q
input). If U38 does what it is asked, the 1 GSa/s that phoenix shows with one channel on
(Hantek's data sheet: 1 GSa/s and 8M points with one channel, 500 MSa/s and 4M with two) is
measured: 500 MSa/s from each converter, interleaved. The FPGA leaves the converters' relative
timing alone (automatic clock phase off, coarse and fine adjust zero), so a gain or timing
mismatch between the two converters would show as an image at fs/2 − f in a spectrum, and an
offset mismatch as a tone at fs/2. Only if U38 were a part without DES after all, such as the
ADC08DL502, would one sample in two not belong to that channel. The real scope can show which,
and how well the two converters match: a record saved with Quick Save goes to
`workspace/tools/dsomod_rate.py`, which tells measured samples from copies, from pairs taken at
one moment and from samples computed out of their neighbours (any fixed interpolation of up to
16 taps). For measured samples it then fits a sine to the even and one to the odd samples and
gives their offset, gain and timing mismatch, with the image and the fs/2 tone they make in
dBc. Its checks on made-up records, with known mismatches, are `make test-rate`. The steps
are in [HARDWARE_TEST_PLAN.md](HARDWARE_TEST_PLAN.md#15-native-items-that-only-read) ("Is
1 GSa/s real?"). In the emulator, whose test signals carry no noise, it answers "too little
noise to tell", as it should.

**phoenix carries a driver for a different ADC, the HMCAD1511, but does not use it.** The
words built by `0xc3114`, `0xc31a4`, `0xc31e8`, `0xc28a8`, `0xc2c60`, `0xc2cec` and `0xc2d80`
match the HMCAD1511 data sheet (v04.1015) bit for bit (code and data sheet):

| Word | phoenix | HMCAD1511 |
|---|---|---|
| frame | 24 bits: register in bits 23-16, 16 data bits | 24-bit words, A7–A0 then D15–D0 |
| 0x25 | bits 4, 5, 6 for modes 2, 3, 1 | `single_custom_pat`, `dual_custom_pat`, `en_ramp` |
| 0x26, 0x27 | an 8-bit value in bits 15-8; the self test uses 0x55 and 0xAA with mode 3 | `bits_custom1`, `bits_custom2`: the two codes the output toggles between |
| 0x2B bits 11-8 | a code from a table of 13 (0–12) or 14 (0–13) | `cgain1_ch1`, coarse gain in one-channel mode: 13 steps of 1 dB, or 14 x-steps (1 to 50) |
| 0x33 bit 0 | set before the 14-step table is used | `cgain_cfg`: 1 selects the x-steps |
| 0x34–0x37 | eight 7-bit values, two per register at bits 6-0 and 14-8 | `fgain_branch1` to `fgain_branch8`, the fine gain of the eight interleaved branches |

Every one of these words goes to `frontend_write_relay_word` (`0xc3580`) with the channel
number 0 or 1, and that function sends only for number 3 (W 0x7a, the front-end word): none
of them reaches the FPGA. The gain functions have no caller, and the pattern functions are
called only by the self test, which has none either (code). The driver most likely comes
from another Hantek scope built on the HMCAD1511, with which phoenix shares its code
(inferred; its four-channel code paths point the same way).

So on this scope phoenix sends nothing to the ADC itself. The FPGA does, through its pins
142–144, from its own logic and from four of phoenix's registers (W 0x00 bits 2-3, W 0x7a
bits 6-7, W 0x7b and W 0x7c): [What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc).

Neither chip is a custom ASIC as far as can be seen: the FPGA is loaded from a file at every
boot, and U38 takes the serial frames of a stock TI ADC (inferred). Grinding the marking off
hides the part number only.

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

The FPGA reports its own version in R 0x0a (see [Register map](#register-map)). The
bitstream files map to these versions (code: the packages' names and phoenix's display of the
value; the values themselves were not read from a scope):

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
register 0x10 are unrelated. Wider write values take two or three 16-bit registers in a row,
low part first; wide reads are described under [Conventions](#conventions). phoenix keeps a
copy of every value it wrote (the FPGA's write registers cannot be read back).

Bulk reads come in pieces of 4000 data bytes (4016 with the header). This fits spidev's
default 4096-byte buffer (inferred; log: the 2021 strace shows 4016-byte transfers). The bulk
opcodes are `A1` (normal memory), `A2` (deep memory), `A3` (compressed result), `A5` (start
compression) and `A7` (display record).

### The first bits of a register read

Measured on a DSO2D15 (2026-12-17, dsomod's kernel, 50 MHz, mode 3) with 1000 (0x3e8) in the frequency counter: 5 to 8 % of the reads of R 0x04 and
R 0x06 gave 808 or 936, that is bits 7 and 6, or bit 6 alone, of the low byte as 0. They are the first bits after the address. At 25 and 12 MHz
bit 7 was still lost in 3 to 5 % of them. Sent as two transfers of one message, the two bytes of the address and then the rest,
with no delay between them: no wrong one in 1000 reads. So the FPGA has the answer ready a little too late when the clock goes
on without a pause (inferred).

phoenix reads every register this way, also the status, the extremes that Auto Set uses and the trigger's place in the record. Bulk reads have 10 bytes
between the address and the data. dsomod sends each register read in two parts (`pgpio.c`); it costs no measurable
time (17.6 and 17.5 captures a second). Whether Hantek's own kernel driver leaves a pause there is not known.

## Register map

Source: code (phoenix 20250418), unless a line says otherwise. The function addresses let
anyone check a fact against the binary; the names in the text are dsomod's descriptions, not
Hantek's.

### Conventions

- **W 0x2c** is write register 0x2c, **R 0x0d** is read register 0x0d (code).
- Write registers are 16 bits wide. "W 0x24, 32 bits" means W 0x24 holds the low half and
  W 0x25 the high half; 48-bit values take three registers the same way (code).
- phoenix reads 16, 32 or 48 bits from one read address in one transfer of 4, 6 or 8 bytes,
  low byte first (code: `0xbf3f0`, `0xbf43c`, `0xbf4a4`). In the FPGA a wide read continues
  into the next registers: the read address counts up every 16 bits (simulated,
  [The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12)).
  phoenix's values from R 0x10 to R 0x19 (32, 48, 32 and 48 bits) fill ten addresses back
  to back, which fits. Its 32-bit reads of both R 0x04 and R 0x05 do not fit:
  they would share R 0x05 (inferred; the simulation returns 0 for the second word of a read
  from R 0x05, for a reason not known).
- phoenix keeps the last value written to each register in a table at `0x9bffac`, two bytes
  per register, and changes fields with a read-modify-write helper (`0xbf650`): new value =
  (old value with the mask bits cleared) OR the new bits. The new bits are not masked, so a
  setter whose mask does not cover its own bits leaves stale bits behind (code; the cases are
  listed under [Defects](#defects-in-phoenixs-fpga-layer)).
- The FPGA clock is 125 MHz (code: `0xc32ac` returns 125 000 000). "Cycles" on this page are
  8 ns. phoenix holds times in picoseconds and converts them with this clock (code).
- Samples are 8-bit codes with 0x80 at the screen centre; phoenix writes levels and offsets as
  value + 0x80 (code).
- The library is written for four channels; the DSO2000 has two. CH3 and CH4 registers are only
  written with defaults or by functions that nothing calls (code). Some 4-channel read
  addresses coincide with 2-channel ones (see the read table).

### Status: R 0x0d

| Bit | Meaning | Read by | Source |
|---|---|---|---|
| 0 | triggered | `0xb5f50`: `:TRIGger:STATus?`, the run-state badge, the capture loop | code |
| 1 | capture complete, data ready | `0xb6004`: polled by the capture loop after each start | code |
| 2-4 | position of the trigger inside an 8-sample word; phoenix adds it to the read start | `0xb602c` | code |
| 5 | compression done | `0xc061c`, polled after W 0x7e | code |
| 6 | shown as "adc pll ok" by a self test; a constant 1 in the bitstream | `0xc0060` | code; constant simulated |
| 7-10 | capture state: 1, 2 or more than 2; bit 10 is a constant 0 in the bitstream | `0xb5f74`, `0xb5fa4`, `0xb5fd4` | code; bit 10 simulated |
| 7-10 | 1 = filling the pre-trigger part, 2 = waiting for the trigger, more = after the trigger | | inferred from how phoenix uses the values |
| 11 | shown as "fpga pll ok" by a self test; a constant 1 in the bitstream | `0xc00a8` | code; constant simulated |
| 13 | FPGA pin 52, the ADC's out-of-range output (`ADC_OR`); phoenix reads it inverted into every frame (`0xb7d74`) | | code; pin simulated |
| 14 | FPGA pin 72: 0 = the board samples at up to 1 GSa/s, 1 = at up to 500 MSa/s | `0xb6054`: maximum rate, calibration, offsets | code; pin simulated; meaning inferred from the rate rule |
| 15 | read by `0xc00f0`, which nothing calls | | code |

The capture loop itself (start, poll, read, pacing) is described in
[ACQUISITION.md](ACQUISITION.md).

### Other read registers

| Address | Bits | Meaning | Function | Source |
|---|---|---|---|---|
| R 0x00 | 64 | 8 bytes, stored with every record as 8 samples (byte − 0x80) | `0xb7bf0` | code |
| R 0x00 | | the 8 samples around the trigger; the signal crosses the level between the 4th and the 5th. phoenix uses them to place the trace between two samples ([TRIGGER.md](TRIGGER.md#horizontal-jitter)) | `0x5655c` | code, real scope |
| R 0x04, R 0x06 | 32 | frequency counters of CH1, CH2: periods in the gate of W 0x24 (R 0x08, R 0x0a for CH3, CH4). With phoenix's usual gate of 1 s the value is in Hz. They stand at 0 until W 0x24 has been written, and each counts the crossings of its own channel's level and band in W 0x13 to W 0x16, also when the trigger uses the other channel (real scope) | `0xbfa10`: `:MEASure:CHANnel<n>:FREQ?`, the on-screen counter, the DVM. Auto Set (`0x7afc8`, whose log names it `autoset_timebase_do`) sets a gate of 10 ms and multiplies by 100; below 20 counts (2 kHz) it takes the period (R 0x20) instead; it calls a value of 0 or above 249 999 999 an error | code; the gate inferred from the × 100 |
| R 0x05, R 0x07 | 32 | the value of `:MEASure:COUNter?` for CH1, CH2 (R 0x09, R 0x0b for CH3, CH4) | `0xbfaac` | code |
| R 0x08, R 0x09 | 16 | CH1, CH2 extremes: maximum in the high byte, minimum in the low byte | `0xb79a8`: Trigger → Edge → 50%, Auto Set, the generator's self test | code |
| R 0x0a | 16 | FPGA version (see [Versions](#versions)); in the bitstream 0x3209, with bit 15 read from pin 72 | `0xc0040` | code; bits simulated |
| R 0x0e, R 0x0f | 16 | positions in the small capture ring, in units of 8 samples; phoenix computes the record's start from them | `0xb93e4`, `0xb50dc` | code |
| R 0x0e, R 0x1c | | in roll mode both run on while the FPGA writes, also at 1 to 3 MSa/s, far above phoenix's roll rates. The ring can be read behind R 0x0e without a gap ([SDR.md](SDR.md#gapless-the-ring-in-roll-mode)). Only the small ring (80 KB) is written in roll mode: the long memory read behind R 0x1c, which runs twice as fast, gave old data that repeated itself, also with bit 8 of W 0x00 set | | real scope |
| R 0x0e | | **one late**: a read gives the place where the writer was when the port was used last, not where it is now. Read three times 20 µs apart after a pause, the first said where it was before the pause, the second where it was at the first read, the third at the second. For the place now, read twice (`writer_now()` in `proll.c`) | | seen on the scope in roll mode at 10.4 MSa/s, 2026-12-26 |
| R 0x10, R 0x15 | 32 | CH1, CH2 sum: mean code = value ÷ 16 777 728 | `0xb7da8`, `0xb7e20`: DVM, self calibration | code |
| R 0x12, R 0x17 | 48 | CH1, CH2 sum of squares: RMS code = √(value ÷ 8 388 864) | `0xb7ddc`, `0xb7e54`: DVM | code |
| R 0x10 to R 0x17 | | the divisors are the number of samples summed | | inferred |
| R 0x11 | 16 | phoenix expects what was written to W 0x1e (a self test writes 0x5a5a and expects it back: "fpga ok"). In the bitstream it is the high word of the CH1 sum at R 0x10 ([The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12)) | `0xc0010`, `0xb4e60` | code; bitstream simulated |
| R 0x1a | 32 | trigger address in the deep memory (24 bits used) | `0xb881c`, `0xb93e4` | code |
| R 0x1c | 32 | end address in the deep memory (24 bits used); the deep memory is an 8 MiB ring | `0xb881c`, `0xb93e4`, `0xba47c` | code |
| R 0x1e | 16 | running count of decoded bus events (at most 0x1fff); phoenix reads each new event as 8 bytes with bulk `A2` | `0xb82b0` | code |
| R 0x20, R 0x23 | 48 | CH1, CH2: phoenix shows 10⁹ ÷ (8 × value) Hz in the DVM; Auto Set uses it below 2 kHz | `0xb7ce4` | code |
| R 0x20, R 0x23 | | a signal period in 8 ns cycles | | inferred |
| R 0x32 to R 0x35 | 16 | one per channel (CH2 0x32, CH1 0x33, CH3 0x34, CH4 0x35), read by `0xc0208`, which nothing calls | | code |

The 4-channel readers of R 0x08 and R 0x0a (counters of CH3 and CH4) collide with the extremes
and the version; on a two-channel scope phoenix never asks for them (inferred). Bulk read
formats and the read paths per memory depth are in [The register port](#the-register-port) and
[ACQUISITION.md](ACQUISITION.md).

### Reading while the FPGA writes

Seen on a real DSO2D15 (2026-12-21), at 1 to 50 MSa/s, with dsomod's own reads between phoenix's:

* **R 0x1c is the writer's place** in the long memory. It runs on during a capture at exactly the sample rate, also past the end of the 8 MiB ring. Every W 0x7f starts it at 0 again. **R 0x1a** goes with it until the trigger comes, then it stands still at the trigger's place.
* **R 0x0d** reads 0xa8fc before the trigger, 0xa9f9 after it and 0xaa7b when the capture is ready.
* **The long memory (bulk `A2`) cannot be read while a capture runs.** At 32 places, looked at 31 times, there was old or other data; after "ready" all of it was the new record. So a long record cannot be fetched while it is being taken.
* **The small ring (bulk `A1`) can.** The FPGA writes it at the same time as the long memory, and what was read from it during a normal capture was the same as in the long memory afterwards: 19 of 19 pieces of 4,000 bytes that could be compared.
* **One transfer can be long.** With the DMA controller 27,328 bytes in one go took 2.24 ms at 100 MHz, 12.2 MB a second. At 100 MHz the first two bytes come wrong, so dsomod reads the first eight again by hand. The memory behind it must lie in one row of pages.
* **Many short reads in a row work too** (2026-12-22). A read of 1,000 bytes costs the wire about 4 µs more than its bytes at 100 MHz: 1.9 µs for the seven bytes more at its start, the rest for the chip select, the command and the interrupt that starts the next one. 19,500 reads of 512 bytes a second went through without a loss ([how](SDR.md#fm-radio-short-holes)). A read does not go round at the ring's end: it must not cross byte 81,920.
* **200 MHz is too fast for the FPGA** (2026-12-22, reads only, the owner agreed to the test). It is the only step above 100 MHz without changing the processor's bus clock. The bits themselves come right. But the FPGA sees the end of a byte as a pulse of one SPI clock, 5 ns, and seems to look for it about every 10 ns (inferred): one read is right from its first to its last byte, the next one is wrong altogether; 18 to 37 % were right.
  With the port's wait states between the bytes (register WCR) every read gives the same bytes at 15.4 MB a second, but the bits come two clocks late and one bit of every sample is lost. Shifting the sampling point did not help. So 100 MHz stays. 120 to 166 MHz were not tried: the same pulse would be missed now and then, and the flash hangs on the clock that would have to change.
* **Roll mode works far above the wire's rate.** The ring was written at every rate that was tried, up to 27.8 MSa/s, and runs of 13 KB could be read out of it while the writer went on. phoenix writes the same rate class into W 0x01 for every rate up to 62.5 MSa/s, so the divider alone has to change (the class: from its code).
* **In roll mode phoenix writes its divider late.** About a second after it went to roll mode it writes W 0x02 and W 0x03 for the time base on the screen, without arming anew, and the FPGA takes the new rate at once. Whoever streams at a rate of their own has to put it back or keep phoenix's from getting there.

### Acquisition: write registers

All are written by `dso_acq_control` (`0xb61f8`) unless another function is named.

| Register | Bits | Meaning | Source |
|---|---|---|---|
| W 0x00 | 0-1 | 0, 1, 2, 3 for 8, 4, 2, 1 samples per 125 MHz clock over all channels on: rate × channels ÷ 125 MSa/s | code |
| W 0x00 | 0-1 | the number of ADC lanes in use | inferred |
| W 0x00 | 2, 3 | CH1 on, CH2 on | code |
| W 0x00 | 2, 3 | the FPGA also decodes these two bits on its own and sets the ADC's interleaving from them ([What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc)) | decoded bitstream |
| W 0x00 | 6 | written only with deep memory: 1 when one channel is on and the rate is not 250 MSa/s, else 0; meaning unknown | code |
| W 0x00 | 7 | Utility → Sound on (`0xba4e4`) | code |
| W 0x00 | 8 | deep memory: 1 when the depth is more than 40 000 points | code |
| W 0x00 | 11 | set and cleared by autoset (`0xba500`) | code |
| W 0x00 | 12 | generator output on (`0x78464`) | code |
| W 0x01 | 0-7 | four 2-bit fields, one per ADC lane group; each channel sets the fields of its groups (`0xb752c`): 0 = Normal or Average, 1 = Peak, 2 = High Res; phoenix also writes 2 when the channel's volts/div index reads 0 (which setting that is was not checked) | code |
| W 0x01 | 0-7 | 1 = peak detection and 2 = a smoothing filter in the FPGA | inferred |
| W 0x01 | 8-15 | three fields (bits 8-9, 10-12, 13-15) chosen from the ratio of the maximum rate to the rate (thresholds 2, 4, 8, 16), the channels on and R 0x0d bit 14 | code |
| W 0x01 | 13-15 | 7 below ratio 2, then 0, 1, 2, 3 for ratios 2-4, 4-8, 8-16, 16 and more: the decimation stage | inferred |
| W 0x02 | 32 bits | rate divider: 250 MHz ÷ rate, truncated (0 at 500 MSa/s and 1 GSa/s); the FPGA versions in all known packages get this form. Older versions (low byte up to 0x12) get 125 MHz ÷ rate − 1. Any whole number works, not only phoenix's 1-2-5 steps: 7, 8, 15, 19 and 21 gave FM stations at their frequency to 1 kHz ([SDR.md](SDR.md#which-rate)) | code; the whole numbers: real scope |
| W 0x0d | 48 bits | pre-trigger time in cycles: (samples before the trigger + 16) × 125 MHz ÷ rate | code |
| W 0x10 | 48 bits | post-trigger time in cycles: samples after the trigger × 125 MHz ÷ rate | code |
| W 0x0d, W 0x10 | | phoenix splits the record at its middle and moves the split by the horizontal position; roll mode writes neither | code |
| W 0x2c | 0 | 1 for sweep Auto, 0 for Normal and Single (`0xb4eb8`) | code |
| W 0x2c | 1-2 | 1 = roll, 2 = scan, 0 = normal capture | code |
| W 0x2c | 3 | bus decode on (`0xbda24`) | code |
| W 0x2c | 4 | bus event list on, together with W 0x3b bit 0 (`0xbda44`, `0xb7f58`) | code |
| W 0x2c | 5-15 | decode type (`0xbeb1c`) | code |
| W 0x2e | 16 | a self test writes R 0x0e − 16 here before a bulk read (`0xb7850`); meaning unknown | code |
| W 0x7d | 16 | compression window: 2k − 1, where k = (samples in the screen window) ÷ 4000; written only when the window holds more than 4000 samples (`0xb4ea8`) | code |
| W 0x7e | 16 | written before each compressed read: window length ÷ the read's ratio (`0xc060c`) | code |
| W 0x7f | 16 | start a capture; phoenix sends its stored copy of the register, which nothing else changes (`0xb5f44`) | code |
| W 0x7f | | in roll mode phoenix arms once, when it enters it. A new divider in W 0x02, W 0x03 followed by phoenix's own arm word again starts it anew at that rate, and phoenix goes on with it (`pdeep_rearm()` in [`pdeep.c`](../workspace/custom_fw/src/dsomod/pdeep.c)) | real scope |

#### Short records at a given time

Used by [DAB's sound](DAB.md#the-sound) (`cuts()` in [proll.c](../workspace/custom_fw/src/dsomod/proll.c)); seen on a real DSO2D15.

* With phoenix stopped, five writes are enough for a record: the divider (0x02), the samples before the trigger (0x0d) and after it (0x10), 0x80 in the low byte of 0x2f (Force), and the start (0x7f). It triggers at once, status bit 1 of R 0x0d says that it is complete, and the long memory has it from address 0 on.
* After that the start alone (0x7f) makes the next record. 42 a second, each read before the next one, went on for minutes. The first one after the change is not the one that was asked for.
* The start counts from the last clock of the write. Between two readings of the processor's clock around it are 5 to 12 µs; in about 1 of 200 an interrupt came in between, and then it is not known when the record began.
* For another kind of divider phoenix writes more than the divider. So it has to take one record at the wanted rate first.

### Trigger

**Common registers.**

| Register | Bits | Meaning | Source |
|---|---|---|---|
| W 0x2f | 0-7 | trigger type (`0xbda80`): 0 edge, 1 pulse, 2 video, 3 slope, 4 timeout, 5 window, 6 pattern, 7 interval, 8 runt, 9 UART, 10 LIN, 11 CAN, 12 SPI, 13 I²C | code |
| W 0x2f | 0-7 | 0x80 for Force (phoenix's type 14) | code |
| W 0x1f | 2-4 | trigger source (`0xbdc7c`): 0 CH1, 1 CH2, 2 EXT, 3 AC line, 4 CH3, 5 CH4 | code |
| W 0x1f | 5-6 | edge slope (`0xbdd68`): 0 rising, 1 falling, 2 either | code |
| W 0x1f | 5 | polarity or slope of the pulse, interval and other types (`0xbda10`, `0xbe0f4`, `0xbe178`) | code |
| W 0x1f | 7-9 | second source, the data line of two-wire buses (`0xbea08`) | code |
| W 0x1f | 8-9 | three setters write 0, 1 or 2 here; nothing calls them (`0xbfb6c`, `0xbfb88`, `0xbfba4`) | code |
| W 0x1f | 12 | 1 when the source is CH1 or CH2 and that channel is off; meaning unknown (`0x49cac`) | code |
| W 0x1f | 13-15 | decode source (`0xbeaf4`) and decode polarity (bits 14-15, `0xbeb08`) | code |
| W 0x0a | 32 bits | holdoff in cycles, minus 1 (`0xbdbfc`) | code |
| W 0x13, W 0x14 | 16 each | CH1 level (`0xbe6fc`): with L = level + 0x80 and hysteresis h, W 0x13 = (L − h) + L × 256 and W 0x14 = L + (L + h) × 256, each byte limited to 0..255 | code |
| W 0x15, W 0x16 | 16 each | the same for CH2. On an inverted channel the FPGA's codes are the screen's, negated | code, real scope |
| W 0x13 to W 0x16 | | h comes from a table at `0xc9d3c` by the channel's volts/div step: 25, 23, 25, 15, 15, 15, 15, 7, 15 codes for steps 0 to 8, and 7 above, when the level is written; Auto Set writes 10 (or 25). A later V/div change does not write it again (emulator; [TRIGGER.md](TRIGGER.md#the-hysteresis)) | code |
| W 0x13 to W 0x16 | | the two-level setter (`0xbdcb8`, used by the window trigger and other two-level types) takes levels A and B: W 0x14 = A + (A + h) × 256 and W 0x13 = (B − h) + B × 256 | code |
| W 0x13 to W 0x16 | | A is the upper level and B the lower one | inferred |

There is no level register for EXT and AC line: the EXT input is a 0 to 3.3 V logic input
(code: phoenix's message about it). Choosing EXT also switches bits 14-15 of the front-end
word W 0x7a to 00 (11 for every other source); on generator models phoenix turns the generator
off first. The EXT input and the generator most likely share one connector (inferred). There is
no trigger output register and no pass/fail output: `:MASK:OUTPut` only sets a flag in phoenix
(code).

**Pulse, timeout and interval.** W 0x04 (32 bits) = the time in ns; W 0x06 (32 bits) = the time
× 1.05; W 0x08 (32 bits) = the time × 0.95 (code: `0xbd7e8`). W 0x1d bits 0-1 = the condition
(`0xbd9b0`); the SCPI choices are equal, not equal, greater and less (code), and the order of the
codes most likely follows them (inferred).

**Video.** W 0x0c (`0xbde00`, `0xbdde0`), code:

- bits 0-10: the line, converted by phoenix from the line number to the FPGA's own count for
  each standard (525 or 625 lines); fixed values for the field modes.
- bits 11-13: mode, 0 all lines, 1 one line, 2 field 1, 3 field 2, 4 all fields (the SCPI
  order).
- bit 14: polarity. See [Defects](#defects-in-phoenixs-fpga-layer).

**Pattern.** W 0x1c bits 0-11: a 3-bit code per channel, CH1 in bits 0-2 (`0xbe228`); bit 12: a
mode flag (`0xbe208`) (code). phoenix's menu offers two codes per channel, but its SCPI command
takes six (code, see `workspace/custom_fw/src/dsomod/trig.c`); whether the FPGA acts on the edge
codes is unknown.

**UART** (code):

| Register | Meaning |
|---|---|
| W 0x20, 32 bits | bit time: 125 MHz ÷ baud − 1 (`0xbd8f0`) |
| W 0x22 | always 0x8442, written with the baud rate and the data width; meaning unknown |
| W 0x23 | data value, 9 bits (`0xbe388`) |
| W 0x26 bits 0-3 | data bits − 1, or data bits when a parity bit follows (`0xbe2dc`) |
| W 0x26 bits 4-7 | data bits − 1 |
| W 0x26 bits 8-9 | parity: 0, 1 or 2 (`0xbe29c`) |
| W 0x26 bits 10-11 | data comparison: 0, 3, 1 or 2 for phoenix's choices 0 to 3 (`0xbe388`) |
| W 0x26 bits 12-15 | condition: 0 to 3, 5 to 7, 8 (`0xbe420`) |

**LIN** (code): W 0x28 bits 0-5 = ID, bits 6-9 = condition 0 to 5 (`0xbe788`, `0xbe7a4`);
W 0x20 = bit time as for UART; W 0x32 (32 bits) = 13 bit times in cycles (125 MHz × 13 ÷ baud,
`0xbe734`). 13 bits is the length of a LIN break (inferred).

**CAN** (code): W 0x2a (32 bits) = ID; W 0x29 bits 0-3 = data length, bits 4-7 = condition 0 to
5 or 8 (`0xbe5ac`, `0xbe5c4`, `0xbe5e4`); W 0x20 = bit time; W 0x32 (32 bits) = 11 bit times in
cycles, minus 1 (`0xbe54c`).

**SPI** (code): W 0x30 (32 bits) = data; W 0x37 (32 bits) = mask; W 0x36 bits 0-4 = width − 1
for widths 4, 8, 16, 32 (`0xbe93c`); W 0x32 (32 bits) = timeout in cycles (`0xbe9d4`). A setter
that nothing calls writes W 0x30 and a byte mask to W 0x34 (`0xbd930`).

**I²C** (code): W 0x35 bits 0-6 = address, bits 7-9 = condition 0 to 5 (`0xbea48`, `0xbea64`).

**Bus decode** (code): W 0x3c (32 bits) = bit time, 125 MHz ÷ baud − 1 (`0xbeb30`); W 0x2c
bits 3-15 as above; W 0x3b bit 0 = event list (`0xbda44`, `0xba47c`).

### Front end

The relays and gain switches are set through one FPGA register (code); the FPGA most likely
drives them from its pins (inferred).

**W 0x7a, the front-end word** (code: `0xc3580` and the setters after it):

| Bits (CH1 / CH2) | Meaning |
|---|---|
| 0 / 8 | bandwidth limit on |
| 1 / 9 | input attenuator: on for the five least sensitive volts/div steps, and for GND coupling |
| (all) | a channel that is off gets the settings of the least sensitive step |
| 2 / 10 | coupling: 1 = DC, 0 = AC |
| 3-5 / 11-13 | gain code from a table of 14 volts/div steps at `0xdaa90`; 7 for GND coupling |
| 6 / 7 | 0 only for volts/div index 2, else 1; 2 is the lowest index phoenix sets, so most likely the most sensitive step (inferred). While it is 0, the FPGA sets the full scale of the ADC converters sampling that channel to its minimum ([What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc); decoded bitstream) |
| 14-15 | 00 when the trigger source is EXT, 11 otherwise and when the generator is switched on |

phoenix waits 5 ms after each gain change (code). dsomod waits only when the word changed ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-inputs-waits-pinputc)).

**Offsets and calibration** (code):

| Register | Meaning |
|---|---|
| W 0x73, W 0x72, W 0x74, W 0x75 | offset DAC of CH1, CH2, CH3, CH4, 16 bits (`0xc0174`); phoenix waits 5 ms after each write |
| W 0x27, W 0x3e | CH1, CH2: bits 4-15 = the channel's position + 0x80 (`0xb7c90`, on every offset change); bit 0 = 0 when the DVM type is 1, else 1 (`0xb7c30`) |
| W 0x40 to W 0x43 | gain of CH1 to CH4. In normal use phoenix writes W 0x40 and W 0x41 with the same value as W 0x7b and W 0x7c (`0xbb7ec`); its ADC self test resets all four to 0x400, or to 0x8000 when the FPGA version is 0x40xx (`0xbb774`). They do not reach the ADC; what the FPGA does with them is not known (simulated, [The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12)) |
| W 0x44, W 0x46, W 0x48, W 0x4a | 32 bits each, CH1 to CH4: an offset term, gain × offset correction, stored as a 25-bit two's complement number |
| W 0x7b, W 0x7c | the CH1, CH2 gain calibration factor of the current V/div step ([CALIBRATION.md](CALIBRATION.md#how-the-gains-are-applied)): 0x8000 when the step has none, 0x400 at V/div index 2 (`0xba908`); phoenix writes the same value to W 0x40 and W 0x41 (`0xbb7ec`); also set by `:PRIVate:TEST:CH<n>_FACTOR` (`0xbbafc`, `0xbbb0c`). The FPGA sends bits 15-7 to the ADC as the full-scale adjust of the converters that sample that channel: 0x8000 is the ADC's default, 700 mV full scale, 0 its minimum (560 mV), 0xFF80 its maximum (840 mV) ([What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc); decoded bitstream and the ADC08D500 data sheet). The amplitude calibration's factors span exactly that range ([below](#the-gain-calibration-is-the-adcs-full-scale)) |
| W 0x3f | 0x8000 when the DVM starts (`0x6d514`); calibration and test routines write other values (`0xb7cd8`, 15 callers); meaning unknown |
| W 0x24, 32 bits | the gate of the frequency counters (R 0x04, R 0x06) in 8 ns cycles: 1000 ms → 125 000 000 in normal use, 10 ms during Auto Set (`0xbf9a0`, `0x7a82c`). Not written at phoenix's start, only by the DVM and Auto Set; until then the counters do not count (real scope). dsomod writes 1000 ms |
| W 0x1b | 0 when the DVM starts (`0xbf9dc`); meaning unknown |

### Signal generator (DDS)

Written by `dds_hw_apply` (`0x78464`) and `dds_hw_load_wave` (`0x77bbc`) on generator models
(code):

| Register | Meaning |
|---|---|
| W 0x00 bit 12 | output on |
| W 0x50 bits 0-1 | 0 when the output is on; off writes 1 and then 3 (`0xbc640`) |
| W 0x51 bits 0-2 | run mode (`0x75a48`): 5 continuous; 6 AM, 7 FM; burst of N periods at a rising (2) or falling (3) edge of EXT, or by hand (4); gated by EXT, high (1) or low (0); endless burst 5 with W 0x4f at its largest |
| W 0x51 bits 3-5 | where the modulation comes from (`0xbc750`); phoenix always writes 4, the second half of the wave table |
| W 0x51 bit 6 | set, then cleared 50 µs later, by the generator menu and `:DDS:BURSt:TRIGger` (`0xbc8e8`); a manual burst trigger (inferred) |
| W 0x52, 48 bits | frequency word: frequency in Hz × 1 407 374 (`0xbc6d0`) |
| W 0x4c, 48 bits | the modulation's frequency word, same scale (`0x75b7c`) |
| W 0x4f | burst count − 1 (`0xbc8dc`); 0xffff gives 65,536 periods (real scope) |
| W 0x56 | 1 before a wave table is sent, 0 after it (`0xbc6ac`, `0xbc6b8`) |
| W 0x57 | amplitude: (Vpp ÷ 2) ÷ 3.5 V × 2048 × a calibration factor; 0 for wave type 5 (`0x759b8`) |
| W 0x58, 32 bits | offset: offset ÷ 3.5 V × 2048 × a calibration factor, plus a calibration term (`0x75914`) |
| W 0x5a, and W 0x5b with 32 bits | how much modulation (`0x75be8`), [below](#modulation-and-burst) |
| W 0x5d, 32 bits, and W 0x5f | table length or step values for arbitrary waves (`0xbc8b4`, `0xbc8a8`) |
| bulk `A9` | wave table, 4096 points per transfer (`0x77bbc`); with modulation on, every second point of the wave and then 2048 points of the modulation's shape |

1 407 374 is 2⁴⁸ ÷ 200 MHz rounded down: a 48-bit phase accumulator clocked at 200 MHz
(inferred). The wave table points are 12-bit values (inferred: phoenix computes them in the
range ±2047).

#### The table while it plays

Seen on a real DSO2D15 (2026-12-22/23), in the generator's crosstalk at an open CH2 and with the
sound of the radio receiver ([SDR.md](SDR.md#sound-out-of-the-generator)):

* The table may be written while the output runs, in quarters of 1024 points: each an `A9` frame
  of its own, `A9`, a byte that is 1 for the first quarter and 0 for the three after it, then
  2048 bytes, each point 12 bits in two's complement, low byte first. The four go one after the
  other; other traffic, also reading the ring, may come between them. W 0x56 stays 1 meanwhile.
* A burst by hand (W 0x51 bit 6) starts at the table's first point. A trigger while a burst runs
  does nothing. No register that was looked at tells where in the table the output is.
* phoenix carries out the `:DDS:` commands some time after it has answered them: the table first,
  then the burst's mode and the output, in either order. While the radio receiver's stream runs, the
  burst's mode came 1.4 to 2 s after the last command, and the output 1 s before it (real scope,
  measured twice). Who writes registers after it has to wait for both.
* `A9` frames every 27 ms keep the FPGA from ever ending its
  [small picture of a long record](#the-small-picture-of-a-long-record).

#### The small picture of a long record

With more samples in the screen window than fit, phoenix lets the FPGA make 4000 values of them:
`A5` with the address, then W 0x7e starts it, R 0x0d bit 5 tells that it is done, `A3` reads the
result (code: `0xb5b74`, `0xb5c54`). For 8M points that takes 55 to 65 ms (real scope).

phoenix has no way out when the bit does not come: `0xb5c54` answers −5, the capture loop asks
again without a pause, and neither a new capture nor a command that changes the time base, the
depth or Run gets through. That happened on the real scope with the table being written every
27 ms, in about one of seven changes of the radio receiver from its stream to long records: bit 5 stayed 0, also after the start was
repeated, until the writing paused; then the same start was done after 65 ms. Which part of the
frames stops it was not found out. dsomod leaves the picture out while the radio receiver has the
screen, and starts it again when it is not done after five seconds (`picture()` in `pdeep.c`). Not sooner: on a stopped scope
8M points take a second and more, and while it is started again and again, what is read of the record is scrambled.

**Frequency limits** (code: `0x75140`, called by `dds_set_freq` and `dds_set_wave_type`;
2026-12-12). phoenix keeps the frequency inside a range for each wave type. The ranges are the
ones in the user manual's generator table. The wave type numbers follow the order of
`:DDS:TYPE`'s choices (code: the name table at `0xcc238`):

| Wave type | Range |
|---|---|
| 0 SINE | 0.1 Hz to 25 MHz |
| 1 SQUAre | 0.1 Hz to 10 MHz |
| 2 RAMP | 0.1 Hz to 1 MHz |
| 3 EXP | 0.1 Hz to 5 MHz |
| 4 NOISe, 5 DC, 6 to 9 ARB1 to ARB4 | 1 µHz to 25 MHz |

The frequency word is not what stops a higher frequency: at 200 MHz its 48 bits reach 100 MHz
(inferred). What would limit a sine above 25 MHz:

- few samples per period: 8 at 25 MHz, if the DAC gets 200 MSa/s (inferred);
- the image at 200 MHz − f, and the DAC's sinc roll-off: −0.2 dB at 25 MHz, −0.9 dB at 50 MHz
  (inferred, at 200 MSa/s);
- the filter and amplifier after the DAC, which nobody has traced.

The manual gives the generator's amplitude accuracy as ±3 dB. TI rates the DAC902 at
165 MSPS. How fast the FPGA clocks it is not known, because the netlist does not name its
clocks. The DAC's clock does not change with the output frequency, so a higher frequency would
not run the DAC faster (inferred). dsomod does not lift these limits.

#### Modulation and burst

phoenix's numbers (code: `0x75be8`) make sense in one way only: the FPGA multiplies by
g = (W 0x5b + W 0x5a × m) ÷ 2²², where m is the modulation's table value, −2047 to 2047
(inferred).

* **AM**, depth d: W 0x5a = d × 1023, W 0x5b = (1 − d ÷ 2) × 2²². So g = 1 − d/2 + d/2 × m,
  and g is the carrier's height. At the modulation's top the output is as high as the
  amplitude that was set, without modulation it would be 1 − d/2 of it.
* **FM**, deviation D, carrier f: W 0x5a = D × 2048 ÷ (0.99942 × f), cut to a whole number, W
  0x5b = 2²². So g = 1 + D/f × m, and g is the factor on the phase step.

With that, the emulator's generator gives the spectrum that the settings promise: AM 50 % has
lines of 0.75 and 2 × 0.125 of the amplitude, FM with D = f_mod the Bessel lines, each
within 0.1 dB (`check_screens.py generator`).

**FM has steps** (inferred): W 0x5a is a whole number, so the deviation is a multiple of
1/2049 of the carrier. At a 10 MHz carrier that is 4.9 kHz: a deviation of 5 kHz is right by
chance, and one of 2 kHz is none at all. Not seen on a real scope yet.

phoenix's limits (code): modulation 1 Hz to 50 kHz, AM depth up to 120 %, deviation at
most the carrier and carrier + deviation at most the wave's highest frequency + 1 kHz, 1
to 1024 periods in a burst. The generator's output is the EXT input's connector, so it is
not clear what the EXT burst modes can be used for.

### Beeper

The frame `A4 00 00` (3 bytes, no register) beeps once (code: `0xbf3bc`). phoenix sends it when a
USB stick comes or goes, for Pass/Fail and in the hardware test, not for the keys (emulator). W 0x00 bit 7 follows the Sound setting (code); whether the FPGA
gates the beeper with it is unknown.

### Self test

A routine at `0x9da60` (no caller found, code) runs: the echo test (W 0x1e = 0x5a5a, then
R 0x11, "fpga ok"), R 0x0d bit 6 ("adc pll ok"), R 0x0d bit 11 ("fpga pll ok"), then an ADC
test (`0xb7850`): it writes test patterns 0x55 and 0xaa for the ADC, resets W 0x40 to W 0x4b,
starts a capture, waits up to 10 s for data, and expects the extremes near 0xaa and 0x55. The
pattern writes go to a routine that only acts on device number 3 and are sent with 0 and 1, so
they reach nothing (code); on a real scope this test would most likely fail (inferred). The
words are an HMCAD1511's "dual custom pattern" set-up, not this scope's ADC
([Which chip is which](#which-chip-is-which-inferred)). With this bitstream the first three
checks would not mean much either: R 0x11 is the CH1 sum's high word, not an echo, and bits 6
and 11 of R 0x0d are constants (simulated, [The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12)).

### Defects in phoenix's FPGA layer

All from the code; their effect on a real scope is unknown.

- **Video polarity** (`0xbdde0`) writes bit 14 of W 0x0c with the mask of bits 11-13: it clears
  the mode field, and bit 14, once set, is never cleared.
- **Decode source and polarity** (`0xbeaf4`, `0xbeb08`) overlap in W 0x1f (bits 13-15 and
  14-15), and each clears only its lowest bit before setting the field.
- **Pattern** (`0xbe228`) writes 12 bits with an 11-bit mask: CH4's top bit is never cleared
  (no effect on two channels).
- **Burst** (`0x75a48`) writes 1 999 999 999 as the burst count; W 0x4f is 16 bits, so 0x93ff
  is sent.
- **ADC set-up** (`0xc3114`, `0xc31a4`, `0xc31e8`, and the gain words `0xc2c60` to `0xc2d80`)
  sends nothing (see Self test); the words are for an HMCAD1511.
- **Configuration driver**: a missing bitstream file makes the kernel use a null pointer (see
  [spi-fpga-tn652.ko](#spi-fpga-tn652ko)).

### GPIO

phoenix drives GPIO 135 (the FPGA chip select) and reads GPIO 139 (PE11) in its USB device mode
check (`0x94738`) (code). It does both through sysfs and from nothing each time: `gpio_output`
(`0xc0658`) opens and closes `export`, `direction` and `value` for every edge, 18 system calls
around each transfer, and `gpio_input` (`0xc0840`), five times a second, takes the pin out of
sysfs again, for which the kernel starts `/sbin/mdev` ten times a second (code, and counted in
the emulator). dsomod replaces both since 0.12.0, and since 0.15.0 it writes the pin's port itself ([PERFORMANCE.md](PERFORMANCE.md#what-phoenix-wasted)). GPIO 0 (USB board power) is set by the shell script
`usb_bord_mount.sh`, not by phoenix (code). A function that nothing calls (`0xbc9ec`) writes
GPIOs 0xc05, 0xc07 and 0xc09, which do not exist on this SoC (code); it comes from another
product (inferred).

### Unused registers

No function that Ghidra finds in phoenix 20250418 writes 0x17 to 0x1a, 0x2d, 0x39, 0x3a, 0x55
or 0x60 to 0x71 (code: a scan of every register access). W 0x76 to W 0x79 (one per channel) are
written only by a function that nothing calls (`0xc04b0`). Read registers that phoenix never
reads cannot be found from the code.

## The bitstream

What the header of `psram_board_test.fs.bin` (2025-04-18 package) says (code: read with a
small script that prints only the header's commands; nothing was changed or copied):

- The device is a Gowin GW2A-18 or GW2AR-18: the header's IDCODE is `0x0000081B`, which
  these share ([Which chip is which](#which-chip-is-which-inferred)).
- The configuration options word is 0, so the file is not compressed and carries no encryption
  flag (inferred from the public descriptions of the Gowin format), and the compression key
  command is unused.
- The file holds no version, date or design name. The version phoenix shows comes from R 0x0a
  (see [Versions](#versions)).

### Decoded with Project Apicula (2026-12-11)

The 2025-04-18 bitstream was unpacked with Project Apicula 0.36 (`gowin_unpack`, MIT licence)
in a container with no network, from a read-only copy. The netlist and the scripts stay in the
git-ignored `workspace/extracted/fpga_apicula/`; nothing from them is in this repository,
and neither is the bitstream. dsomod never changes it: the main package carries Hantek's official
update unchanged, with the bitstream in it. Below is what the netlist shows, in our
words (code: the netlist, unless marked).

How far it can be trusted:

- The file converts cleanly into Apicula's text form: the header, 2110 frames of 430 bytes and
  the footer, and the CRC of every frame matches. The GW2A-18 and GW2A-18C databases give the
  same pins.
- Apicula's GW2A support is incomplete. It does not decode the long-wire and local clock and
  reset networks, the ports of the PLLs and of the clock divider, or the I/O standard (every pin
  reads the same value). Where two clock routes fit the fuses its choice changes from run to
  run (inferred). Two fixes were needed for this file: flip-flops that power up at 1 and have no
  reset line (644) are missing from its table, and a flip-flop of unknown type stopped it with
  an error. Pin directions, double-data-rate and serializer cells, pull settings, block RAM
  contents and the routes in the table below come straight from the fuses.
- Two more gaps, found while tracing the ADC logic: Apicula's netlist ignores the inverters
  on a slice's reset line and on its clock enable. 1264 flip-flops have their set or reset
  inverted (a reset tied to "1" in the netlist is in fact never active) and 56 their clock
  enable; the fuses that say so (`LSR_MUX_LSR`, `CEMUX_CE`) were dumped and applied by hand.
  And in the slices used as LUT-RAM (163 of them, mostly shift registers that Gowin's
  synthesis packs into 16 × 4 RAMs) it leaves out the flip-flops after the RAM; the first fix
  above brings them back.
- Three more, found while simulating the ADC logic:
  - Apicula writes the ALU slices it calls `hadder` (916 in this file) as adders of their B and
    D inputs. Their 16 LUT bits (0xF000) give P = C · D, so each one is an incrementer of D, and
    B is not used.
  - A LUT input with no routing fuse set gets a default source in Apicula's netlist, an output
    of the same slice. These inputs are unrouted. Read as real connections they can make loops
    that cannot exist, and with Apicula's adder model of the `hadder` slices they did.
  - The C inputs of the ALU slices come from X04/X08 wires whose fuses match no source in
    Apicula's database (565 such wires, most of them into C inputs of ALU slices). The slices'
    LUT bits only add or count with C = 1, so they were taken as 1 (inferred).

  The simulation in [What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc)
  computes every ALU slice from its own LUT bits (P = LUT4 of A, B, C, D; G = LUT2 of A, B
  from the low four bits; the rule in Apicula's ALU notes).
- More, found while simulating the SPI port: the long-wire branches and the chip-wide long
  wires have no driver in Apicula's netlist, the DSP blocks are missing from it, and clocks
  have to be named at the cell; see [The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12).

**The package and the memory.** 26 I/O sites that have no pin in the 144-pin package are in
use: 13 on the left edge and 13 on the right, rows 3 to 15. On each edge one is a clock
output and most of the others are bidirectional lines written through 4:1 serializers; one
select line, from a single flip-flop, goes to both groups. Driving lines that leave no pin
only makes sense for a second die inside the package: this fits a GW2AR-18 with two 8-bit
PSRAM channels inside (inferred). The pair 34/35 points the same way: Apicula's map of the
GW2A-18's 144-pin package has no I/O at pin 35, its map of the GW2AR-18's 144-pin package
does, and the design uses that I/O as one leg of a differential pair (inferred).

**What the pins do** (pin numbers of the GW2AR-18 144-pin package; the roles are inferred
unless the cell is named):

| Pins | What the netlist shows | Meaning |
|---|---|---|
| 32 pairs: 3/4, 6/7, 9/10, 11/12, 23/24, 25/26, 27/28, 29/30, 32/33, 34/35 (left), 38/39, 40/41, 42/43, 44/45, 46/47, 48/49, 56/57, 58/59, 60/61, 62/63, 64/65, 66/67, 68/69, 70/71 (bottom), 78/76, 80/79, 84/83, 94/93, 96/95, 98/97, 100/99, 102/101 (right) | the first pin of each pair feeds a double-data-rate input register (IDDRC); the second is set as an input with no pull and drives nothing. Gowin's tools set the negative leg of an emulated LVDS input this way (Apicula's packer: pull on the positive leg, none on the negative) | the ADC's data: 32 differential lines, two bits per clock each |
| 50/51 | a differential input without a register; it drives global clock 5 in all four quadrants, which clocks at least 23 of the 32 input registers and about 9000 cells | the ADC's data clock |
| 52/54 | a differential input into one LUT | the ADC's out-of-range flag: `ADC_OR` in the third-party schematic ([Which chip is which](#which-chip-is-which-inferred)); phoenix reads it as R 0x0d bit 13 (simulated) |
| 105/106 | outputs in a 1.8 V bank, set to 16 mA; 106 comes from a double-data-rate output register with the constants 1 and 0, clocked from the top-right PLL, so it repeats the clock; 105 is its partner | the ADC's sampling clock, differential: `ADC_CLK` in the third-party schematic |
| 87, 90, 88, 15 | the configuration pins SSPI_CS_N, SI, SO and SCLK, taken over by the design: 87 and 90 go into logic, logic drives 88, and 15 drives global clock 6 | the SPI port phoenix talks to. This fits the boot facts: phoenix and the configuration driver share SPI controller 1 and one chip select ([Boot](#boot-loading-the-bitstream)). Besides the main receiver, a second small one near the ADC logic reads the same frames for four registers ([What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc)) |
| 117, 118 | 117 is an input; 118 is bidirectional, its enable from a flip-flop | the front panel's I2C device at `0x37` ([Front panel](#front-panel-keys-knobs-and-leds)) |
| 22 (READY) | driven by logic | the interrupt on PE4 |
| 142, 143, 144 (MODE1, MODE2, MODE0) | driven by logic: 143 from a small counter, 144 from a flip-flop, 142 from a LUT that picks one of 32 bits by a 5-bit counter, with constant bits in the places of TI's frame header | the ADC's serial port: SDATA, SCLK and SCS (the third-party schematic; [Which chip is which](#which-chip-is-which-inferred)) |
| 21 (DONE) | driven by logic | unknown |
| 129–140, 141 | 12 double-data-rate output registers on one clock, each sending two different bits per clock; a 13th on pin 141 whose second bit is a constant 1 | a 12-bit parallel DAC: the generator. A teardown names a DAC902E, a 12-bit DAC ([STOCK_ISSUES.md](STOCK_ISSUES.md#hardware-notes)); pin 141 fits its clock |
| 110–115, 119–122, 124, 125 | plain outputs from flip-flops and LUTs; several shift out words held in LUT-RAMs that the SPI side writes, others follow counters | front-end controls: relays, offset DACs |
| 123 (GCLKT_0) | an input onto a long-wire clock line | a reference clock |
| 72 | an input into 71 LUTs; while it is high, the ADC's DES Enable bit stays 0, and much of the capture path depends on it | a board option: "this ADC does not interleave" (inferred). In the third-party schematic pin 72 goes through R84 (10 kΩ) to ground, and a photo of a DSO2D10 board shows R84 (code 01C, 10 kΩ) next to the FPGA: low, interleaving allowed ([What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc)). phoenix reads the pin as R 0x0d bit 14, its "500 MSa/s board" bit, and as R 0x0a bit 15 (simulated, [The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12)) |

**Constant data.** The bitstream carries initial contents for three block RAMs: 768 rows
follow the 1342 rows of the fabric, and 256 of them are not zero. They belong to the block
RAMs at row 10, columns 11, 14 and 17. Read as 4096 × 4 bits each and put side by side
(column 11 the top four bits, column 17 the middle, column 14 the bottom), they hold one
period of a sine: 4096 points of 12-bit two's complement, peak ±2047. That is the generator's
DDS table (inferred). The 163 LUT-RAMs start at zero. There is no other table: no list of
words for the ADC or the front end.

**The generator's path** (netlist, 2026-12-12; the roles are inferred). The three block RAMs
that hold the sine are written through their port A, from logic that the SPI receiver reaches
within four stages (phoenix's `A9` wave-table writes), and read through port B. Port B's
address comes from flip-flops in rows 2 to 9, behind a selector of three mode flip-flops
(R4C17, R4C18, R4C19). The RAMs' output is registered (rows 9 and 11) and then runs into the
input wires of a DSP block in row 37, columns 41 to 44, which the netlist does not contain.
From that row's outputs (columns 38 and 43) a pipeline of flip-flops in rows 2 to 11 leads to
the 13 output registers on the top edge (row 1, columns 2 to 17): pins 129 to 141, the DAC. Each data
pin's two bits per clock come from two separate pipelines, each starting at its own
flip-flop. Pin 141's second bit is a constant 1; its first bit comes from a flip-flop loaded
from a LUT-RAM bit (R5C21). So a 0 there gives a clock on pin 141 and a 1 holds the pin high
(inferred: a way to stop the DAC's clock).
So every generator sample passes through a DSP block, most likely where the amplitude
(W 0x57) and the offset (W 0x58) are applied. The 48-bit phase accumulator is not among the
adder cells near the table; it may sit in a DSP block too (not checked).

**The ADC's set-up.** No ADC set-up words are in the bitstream's data, and none are in
phoenix's register map (phoenix's HMCAD1511 words never reach the FPGA, see
[Which chip is which](#which-chip-is-which-inferred)). The FPGA builds them in logic, from
four of phoenix's registers. A first simulation in Icarus Verilog (yosys's Gowin cell models,
power-up with the SPI port idle) gave nothing usable, because Apicula leaves 4524 reset inputs
and about 1200 LUT inputs of the netlist without a driver. A smaller simulation, of just the
ADC set-up logic with the netlist's errors corrected, gives the words:
[What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc).

**What the interface says about the ADC.** Four groups of 8 lines, each line two bits per
clock on one data clock, carry 64 bits, eight 8-bit samples, per clock. At 125 MHz that is
1 GSa/s, which matches phoenix's "8 samples per 125 MHz clock" in W 0x00 and its four lane
groups in W 0x01 ([Acquisition: write registers](#acquisition-write-registers)) (inferred). This is the output of a dual 8-bit
500 MSa/s ADC with 1:2 demultiplexed LVDS outputs, as in TI's ADC08D500 family. The HMCAD1511's
serial LVDS output (eight lanes plus a frame clock and a bit clock) does not match it
(inferred).

**How it was done**, so it can be repeated (scripts in the git-ignored folder):

1. Convert the binary file to Apicula's text form: the preamble and sync, the header commands
   (8 or 4 bytes each, up to the frame count), 2110 frames of 430 bytes, the footer.
2. Run `gowin_unpack` with the GW2A-18C database, the GW2AR-18's 144-pin package map and the
   two fixes above.
3. Read each pin's fuses with Apicula's own functions, and walk the netlist as a graph: from
   each pin to the cells it reaches, back from each output to its driver, from the clock pins
   into the global spines.
4. Decode the block RAM rows by inverting Apicula's own layout code.

### What the FPGA writes into the ADC

The FPGA programs the ADC on its own, over pins 142–144, from its logic and four of phoenix's
registers. phoenix sends the ADC nothing itself.

**How this was found.** A simulation, written in Python for this, of the logic behind pins
142–144 and everything it depends on: 272 flip-flops and 8 LUT-RAMs in rows 2–12, columns
18–30 of the decoded netlist. It runs on two clocks: the SPI clock, and the system clock at
8 ns per cycle (125 MHz). It is fed phoenix-style SPI frames (`A8 reg hi lo`). Four
corrections to Apicula's netlist were applied: the inverted resets and clock enables, the
ALU slices taken from their own LUT bits, and their C inputs at 1
([How far it can be trusted](#decoded-with-project-apicula-2026-12-11)). This is a simulation
of a decoded netlist, not a measurement on a scope.

**The frames.** Each pass sends eight 32-bit frames in TI's format, always in this order: the
header `0000 0000 0001`, the register address A3–A0, then the data D15–D0. One bit goes out
per 8 system clocks (15.6 MHz at 125 MHz), and SCS stays low for 2.06 µs per frame. The
frames are 2.76 µs apart, so a pass takes 22 µs.

| # | Register (ADC08D500 names) | Word | Meaning in the ADC08D500 data sheet (SNAS274F) |
|---|---|---|---|
| 1 | 1h Configuration | 0xA0FF | its fixed bits as required (D15 = 1, D14 = 0, D13 = 1, D7–D0 = 1); duty-cycle stabiliser off, DDR clock phase 0°, double-data-rate output, reduced LVDS swing (510 mV) |
| 2 | 2h I offset | 0x007F | no offset |
| 3 | 3h I full scale | full-scale value of the channel the I converter samples (below), then 0x7F | full-scale adjust of the I converter |
| 4 | Ah Q offset | 0x007F | no offset |
| 5 | Bh Q full scale | the same for the Q converter | full-scale adjust of the Q converter |
| 6 | Dh DES Enable | 0x3FFF, or 0xBFFF with DEN | DEN = 1: dual edge sampling, both converters on one input at twice the rate. Automatic clock phase control (ACP, bit 14) off |
| 7 | Eh DES Coarse Adjust | 0x07FF, or 0x87FF with IS | IS: 0 = both converters sample the I input, 1 = the Q input; no coarse delay (CAM = 0) |
| 8 | Fh DES Fine Adjust | 0x007F | no fine delay (FAM = 0) |

The Calibration (0h) and Extended Configuration (9h) registers of the ADC08DL502 and ADC08DL500
are never written.

**What changes the words.** A small decoder of its own, beside the main SPI receiver, reads
phoenix's frames for four registers. It compares 7 address bits and takes a write
(`A8 …`) only:

- W 0x00 bits 2 and 3 (CH1 on, CH2 on) set DEN and IS and decide which full-scale value each
  converter gets:

  | Channels on | DEN | IS | I converter (3h) gets | Q converter (Bh) gets |
  |---|---|---|---|---|
  | CH1 only | 1 | 0 | CH1's full scale | CH1's full scale |
  | CH2 only | 1 | 1 | CH2's | CH2's |
  | both | 0 | 1 | CH1's | CH2's |
  | neither | 1 | 0 | CH1's | CH2's |

  With one channel on, both converters sample that channel's input: CH1 is on the I input,
  CH2 on the Q input.
- A channel's full-scale value is bits 15–7 of W 0x7b (CH1) or W 0x7c (CH2), or 0 (560 mV,
  the minimum) while that channel's W 0x7a bit is 0 (bit 6 for CH1, bit 7 for CH2). phoenix
  clears that bit only at V/div index 2, the most sensitive step.
- FPGA pin 72 high holds DEN at 0. Each converter then keeps its own channel's full scale
  (I: CH1, Q: CH2), and IS still follows CH2. On the boards pin 72 is low, through R84
  (10 kΩ) to ground ([the pin table](#decoded-with-project-apicula-2026-12-11)). phoenix
  reads the same pin as R 0x0d bit 14 and then caps the rate at 500 MSa/s (simulated,
  [The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12)).

**When it sends.** After power-up the pass runs twice. In the simulation both channels
count as on at power-up, the full-scale values as 0, and IS as 1. After that, a pass starts
within a microsecond of the end of a phoenix frame that changes one of the words. A write
that changes none of them sends nothing, for example W 0x7a's bits while both full-scale
registers hold 0, or any other register.

Simulated examples: with W 0x7b = 0xA580 and W 0x7c = 0x5A00 and both channels on, the words
are 3h = 0xA5FF and Bh = 0x5A7F. Switching CH2 off then sends 3h = Bh = 0xA5FF and Dh =
0xBFFF; switching CH1 off and CH2 on sends 3h = Bh = 0x5A7F, Dh = 0xBFFF and Eh = 0x87FF.

**What the words say about the ADC** (inferred):

- Every word carries the fixed bits that the ADC08D500 data sheet requires in that register:
  101 at the top of Configuration, and all ones in D6–D0, D13–D0 of DES Enable and D10–D0 of
  DES Coarse Adjust. In the ADC08DL502 and ADC08DL500 the same addresses are a reserved
  register (Dh) and the sampling clock's phase (Eh, Fh), and neither data sheet describes
  DES. The words fit only an ADC08D500-style part with dual edge sampling.
- Nothing corrects the timing between the two converters: ACP is off and both manual delays
  are 0. TI recommends ACP over the manual settings. Any skew between the converters'
  sampling edges therefore stays, and in one-channel mode a sine at f also shows an image at
  fs/2 − f ([SPECTRUM_KNOWN_LIMITATIONS.md](SPECTRUM_KNOWN_LIMITATIONS.md)).
- Every pass begins with Configuration, including a pass that starts while DES is on (one
  channel on, then a V/div change: simulated). The ADC08D500 data sheet says not to write
  Configuration while DES Enable is 1, because it "can cause the internal DES clock
  generation circuitry to stop". Single-channel mode works on the stock scope, so the part
  most likely tolerates it, but that is not known.

#### The gain calibration is the ADC's full scale

phoenix's per-V/div gain factors are what goes into the full-scale registers (code):

- The amplitude calibration (`do_cal_amp`, `0x7fbc8`) measures a channel's amplitude and takes
  r, the measured amplitude divided by its target (150 codes). It accepts 0.8 < r < 1.2 and
  stores 0x8000 + (r − 1) × 163 840, per mode, channel and V/div step (`0xba9f4`). The getter
  (`0xba908`) reads that table, and `0xbb7ec` writes the value to W 0x7b/W 0x7c (and W 0x40/
  W 0x41).
- So r from 0.8 to 1.2 covers the whole 16-bit range, 0x0000 to about 0xFFFF, centred on
  0x8000. The ADC08D500's full-scale
  adjust covers 560 to 840 mV, 700 mV ± 20 %, with 0x8000 at 700 mV. A signal measured too
  large gives a larger full scale, so fewer codes: the correction goes the right way.
- Hantek's gain calibration therefore trims the ADC's analog full scale, per V/div step,
  through the FPGA (inferred): the samples are already scaled when the ADC makes them.
  Whether the FPGA also multiplies the samples by W 0x40/W 0x41 is not known. The design
  does use DSP blocks, which Apicula does not decode, so a multiplier there would not show in
  the netlist ([The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12)).
- At V/div index 2 the FPGA forces the minimum full scale (560 mV, 25 % more gain than
  700 mV) whatever W 0x7b holds. phoenix's default factor there, 0x400, is near the minimum
  too.

### The SPI port inside the FPGA (simulated, 2026-12-12)

A second simulation follows phoenix's frames through the decoded netlist. The flip-flops up to
three stages from the SPI pins run on their two clocks (five stages for the write tests); every
other flip-flop and input pin is a named unknown. Each answer bit then comes out as a constant,
as one named source, or as a function of several. This is a simulation of a decoded netlist,
not a measurement on a scope.

Gaps in Apicula's netlist that had to be filled first:

- **Long-wire branches.** Apicula leaves the long-wire branches of every cell (LB01 to LB71)
  without a driver. 1358 of them are in use, as clock enables, resets and LUT inputs. Apicula's
  own table of the GW2A-18's segments (`chipdb.create_segments`) gives their layout: a branch
  is fed by a vertical segment in a nearby column, and the segment by a tap in the top or
  bottom row of its row band, which takes one of that cell's LUT input wires. 958 branches
  resolve this way to a flip-flop or LUT output.
- **Chip-wide long wires.** The other 400 branches start at taps (`SS00`, `SS40`) in rows 1,
  19, 37 and 55, which carry the chip-wide long wires. Apicula skips that network (its code
  says so), but its database shows the centre: eight lines for the top half (LWT0–7) and eight
  for the bottom half (LWB0–7), each picked from a list of sources that Apicula does not name.
  This bitstream drives LWT0 from the clock pin 123 (GCLKT_0), LWT1–7 from seven unnamed
  sources, and LWB1, LWB3 and LWB6 from the same sources as LWT1, LWT3 and LWT6.
  - Which line a tap carries follows Apicula's segment numbering: in column c, `SS00` carries
    line 3, 2, 1, 0 for (c − 1) mod 4 = 0, 1, 2, 3, and `SS40` that number + 4 (inferred).
    Check: the taps in use in the bottom half then carry only lines 1, 3 and 6, the three
    bottom lines the bitstream drives.
  - Where the sources are: Apicula's database lets logic into the clock network through the
    clock wires (CLK0–2) of a few fixed cells. Seven such wires in this netlist are driven by
    logic and feed no cell: CLK2 of R1C26, R1C31, R19C30, R26C56, R28C27, R37C30 and R55C26.
    Seven unnamed sources in use, seven unused gate wires: these are most likely the sources
    (inferred). Which one feeds which line the database does not say.
  - What the lines do, by their loads: line 0 clocks 42 flip-flops; lines 1, 2, 4, 5 and 7
    reset or clear 40 to 577 flip-flops each; lines 3 and 6 are clock enables (line 6 also
    resets 50 flip-flops). Line 3 enables 208 flip-flops, among them the SPI port's
    read-back latches and the latch of a frame's first word. One of the seven gate wires
    (R37C30) is a one-cycle pulse from the SPI receiver's state machine at the end of a
    frame's first 16 bits: that fits line 3 (inferred), and the simulation drives line 3
    from it.
- **DSP blocks.** The netlist has no DSP cells, yet 523 output wires of the two DSP rows (19
  and 37) feed logic with no driver. The design uses DSP blocks that Apicula does not decode
  (inferred). The DVM sums come out of them: the register behind R 0x11 takes all its
  resolved bits from one DSP block in row 19, columns 42 to 45 (R 0x11 below).
- **Clock names.** A flip-flop's clock has to be named at its cell (GB00 to GB70). Traced
  further back, through the column taps, every route ends at a tap name (GT10) that stands for
  different clocks in different columns.
- **Chip select.** The FPGA filters the chip select over 16 cycles of the receiver's clock
  (about 130 ns at 125 MHz) before it releases the bit counter. phoenix sets the chip select
  through sysfs, microseconds before each transfer (code), so on the scope the filter has long
  settled when the first clock edge comes; the simulation has to wait as long.

**What the receiver does** (simulated):

- It runs on two clocks: the SPI clock (pin 15, global clock 6) and global clock 5, the ADC's
  data clock. Reading the FPGA therefore needs the ADC's clock (inferred).
- A 4-bit counter counts the SPI clock edges after the chip select falls. In the first 16 bits
  it takes the address from bits 7 to 2 of the second byte: a 6-bit read address, so reads
  reach R 0x00 to R 0x3f. phoenix's read frame `A0 reg<<2 …` fits this.
- After those 16 bits the address counts up by one every 16 bits. A 32-bit read of R 0x04
  returns R 0x04, then R 0x05; the same holds from R 0x06, R 0x07, R 0x09 and R 0x10. One case
  does not fit: a 32-bit read from R 0x05 returns 0 in its second word, at phoenix's SPI rate
  and at a quarter of it. Why is not known.
- The answer goes out on SO in bytes 2 and 3, most significant bit first. Byte 2 is the low
  byte, as phoenix reads it.
- A write frame goes through the same shift register. At the end of each 16-bit word the word
  is copied out in parallel and passed to the ADC's clock; the first word (command and
  address) is latched at line 3's pulse, and a counter of words hands the later words on. The
  path that loads after the first data word belongs to the bulk reads: two flags taken from
  the two low bits of the command byte gate it (`A1`, `A2` and `A3` set them, `A0` and `A8`
  do not), and it ends in a counter that addresses block RAM, the read pointer into the
  sample memory (inferred).

**Check.** R 0x0a reads 0x3209, the version that goes with this bitstream
([Versions](#versions)), in 13 of its 16 bits. Bit 5 depends on an unrouted mux select (it
reads 0, as in 0x3209, when that select is 0), bit 12 on a loop in the decoded netlist (it is
1 in 0x3209), and bit 15 is pin 72. Bits 5 and 12 stay open in every simulated read, whatever
the register.

**R 0x0d** (simulated):

| Bit | Source in the netlist | phoenix's use ([Status: R 0x0d](#status-r-0x0d)) |
|---|---|---|
| 0–4, 7–9, 15 | flip-flops of the trigger and capture logic; bits 1 and 9 come from the same one | triggered, data ready, trigger position, capture state; bit 15 unused |
| 5, 12 | not resolved (see the check above) | compression done; none |
| 6 | constant 1 | "adc pll ok" |
| 10 | constant 0 | top bit of the capture state |
| 11 | constant 1 | "fpga pll ok" |
| 13 | pin 52: the ADC's out-of-range output (`ADC_OR`), as it is when the answer is loaded | read with every frame (`0xb7d74`) |
| 14 | pin 72 | 1 = a board that samples at up to 500 MSa/s |

So the two "pll ok" bits of the self test are fixed in the logic and say nothing about a PLL.
Bit 14 and the ADC set-up read the same pin: while pin 72 is high the FPGA keeps the ADC's
dual-edge sampling off ([What the FPGA writes into the ADC](#what-the-fpga-writes-into-the-adc))
and tells phoenix through bit 14, and phoenix then caps the rate at 500 MSa/s. On the boards
pin 72 is low (R84 to ground), so bit 14 is 0 and the scope runs at 1 GSa/s. A board fitted
with an ADC that cannot interleave would only need pin 72 pulled high (inferred).

**R 0x11 is not an echo here** (simulated). phoenix's self test writes 0x5a5a to W 0x1e and
expects it back from R 0x11 (code). In the netlist the flip-flops behind R 0x11's 14
resolved bits are, but for one, also the second word of a 32-bit R 0x10 read. They load at
line 3's pulse
from a holding register; that register loads when a 24-bit counter reaches its end, and its
data comes from the DSP rows. No path leads from the SPI write data to them within four
stages. So R 0x10 and R 0x11 together are the CH1 sum, summed over a window of about 2^24
samples, which fits phoenix's divisor of 16 777 728 (inferred), and the self test would read
the sum's high word instead of 0x5a5a (inferred).

**W 0x40 to W 0x43: no register found** (simulated). With five stages of flip-flops from the
SPI pins running (1719 of them) and line 3 driven as above, a write of 0xFFFF to W 0x40
reaches 158 flip-flops. Every one of them returns to 0 when W 0x41 = 0x0000 is written next:
they are the receiver's general word latches and the shift register of the ADC decoder, not a
register of W 0x40's own. The register that keeps W 0x40 lies further from the pins than the
simulation reaches, or in parts it cannot run: LUT-RAM contents are not simulated, and DSP
blocks are not in the netlist. What is settled: the ADC decoder takes W 0x00, W 0x7a, W 0x7b
and W 0x7c only, so W 0x40 to W 0x43 never reach the ADC's full-scale registers; the
full-scale trim comes from W 0x7b and W 0x7c alone
([The gain calibration is the ADC's full scale](#the-gain-calibration-is-the-adcs-full-scale)).
Whether W 0x40 scales the samples digitally, in a DSP block or elsewhere, stays open.

## What dsomod uses

dsomod does not talk to the FPGA itself: no dsomod program opens `/dev/spidev1.0`,
`/dev/tn652_fpga_cfg`, `/dev/msp430` or `/dev/tp_adc` (code: the dsomod sources). It works
through phoenix and the kernel drivers:

| dsomod feature | What it relies on |
|---|---|
| Quick Fetch, the web analyzer's records, Segments | phoenix's record reads (bulk `A1`/`A2` from a stopped capture), through phoenix's SCPI and record files |
| Pattern codes (`dsomod trig pattern`) | phoenix's SCPI, which writes W 0x1c |
| AWG, Bode plot | phoenix's generator commands, which write the DDS registers above |
| Logger, Harmonics, measurements | phoenix's measurements, partly from the FPGA's counters and DVM sums |
| panel keys, boot key, web keys | the keypad driver's input device (`fpga_i2c_kb.ko`) |
| logic analyzer | an external USB analyzer; no FPGA path |

The facts on this page matter to dsomod mainly as limits: what phoenix reads per frame, what
the FPGA can and cannot report, and which settings exist in hardware but not in phoenix's
menus.

## Unknown

- The meaning of R 0x0d bit 15, W 0x00 bit 6, W 0x01 bits 8-12, W 0x1b, W 0x1f bit 12,
  W 0x22 (0x8442), W 0x2e and W 0x3f.
- The byte order inside a compressed result (`A3`): one minimum and one maximum per window
  fits the sizes, but phoenix draws the bytes in any order (inferred).
- The fields `p0` and `p5` of the bulk read header.
- Whether the pattern trigger acts on the edge codes, and whether the beeper depends on W 0x00
  bit 7.
- Everything the FPGA offers beyond what phoenix uses: phoenix is the only source. The bitstream
  is decoded down to its pins and its constant data, for the ADC set-up down to its
  registers, and for the SPI port down to its read side and the first stages of its write
  side, not further
  ([Decoded with Project Apicula](#decoded-with-project-apicula-2026-12-11)).
- Which ADC it is: most likely a Mxtronics MXT2002, a copy of the ADC08D500 in 144 leads;
  nobody has read its marking ([Which chip is which](#which-chip-is-which-inferred)). Also
  open: the
  third input that restarts the ADC set-up (a bit from the main register file, held at 0 in
  the simulation), whether the ADC minds Configuration being written while DES is on, and
  what the FPGA does with W 0x40 to W 0x43.
- From the SPI simulation ([The SPI port inside the FPGA](#the-spi-port-inside-the-fpga-simulated-2026-12-12)): where the register writes (`A8`) are decoded and kept, why
  a 32-bit read from R 0x05 returns 0 in its second word, which of the seven gate wires
  drives which chip-wide long wire, and what the DSP blocks compute besides the DVM sums.
