# USB logic analyzer (Decode → Logic Analyzer)

dsomod 0.6.0 adds 8 digital channels, D0–D7, to the scope. They come from a cheap USB logic
analyzer on the front USB port. You can capture, trigger on an edge, decode UART, I2C and
SPI, and save the capture for sigrok's PulseView. Since 0.8.0 the web page has a Logic tab
for the same analyzer ([below](#web-page)). Since 0.9.0 D0–D7 can also be shown in the
scope's own wave area, under CH1 and CH2 ([below](#d0d7-in-the-scopes-wave-area)).

**Status:** tested in the suniv emulator against a virtual analyzer, and with a real
"Saleae Logic" clone on a PC and passed through to the emulator (below). One user has it running on a real
DSO2D15 with 0.20.0, with an FX2 analyzer and an SLogic8 U2: both work [up to 2 MHz](#results-on-a-real-scope-0200-2026-12-29),
less with the largest buffer. Since 0.12.3 there is also an experimental driver for the
[Kingst LA1010](#kingst-la1010-experimental), which one owner has used so far, and since
0.20.0 one for the [Sipeed SLogic8 U2](#sipeed-slogic8-u2-experimental).

## Supported analyzers

Analyzers built on the Cypress FX2 (CY7C68013A) chip, with sigrok's open firmware fx2lafw.
These analyzers have no firmware of their own. dsomod loads it into the chip each time the
analyzer is plugged in, so the analyzer is not changed.

| USB ID | What it is sold as | Firmware file |
|---|---|---|
| `0925:3881` | "Saleae Logic" clones, "24MHz 8CH" analyzers | `fx2lafw-saleae-logic.fw` |
| `08a9:0014` | "USBee AX" clones | `fx2lafw-cwav-usbeeax.fw` |
| `04b4:8613` | bare FX2 boards without an EEPROM (CY7C68013A "mini board") | `fx2lafw-cypress-fx2.fw` |
| `1d50:608c` | sigrok's own FX2 board | `fx2lafw-sigrok-fx2-8ch.fw` |

Check your board's input levels before connecting it (the FX2 works with 3.3 V logic).
Connect the analyzer's ground to the circuit's ground. The scope's analog channels keep working as before; they are not
synchronised with D0–D7.

## Kingst LA1010 (experimental)

Since 0.12.3 dsomod also drives the Kingst LA1010, a 16-channel USB analyzer, and reads **eight of its
channels, D0–D7**. Everything else on this page works the same with it: the screen, the trigger, the
decoders, the lanes beside CH1 and CH2, the web page, `.sr` files.

**One owner of a real LA1010 has used it so far** (December 2026, dsomod 0.12.6 on a DSO2D15): found at high
speed, 100k samples at 4 MHz with a trigger on D0, I2C on D0 and D7 decoded. Everything else is untried on a
real one: the other rates, long captures, the lanes, the web page, the input threshold. The driver was written
from what sigrok's open `kingst-la2016` driver documents about the device (the code is our own), and tested
against a virtual LA1010 in the emulator that was written from the same source. sigrok itself lists the LA1010 as
[untested](https://sigrok.org/wiki/Kingst_LA_Series) with its driver. If you have one, please
[try it and report](#trying-it-and-reporting).

### Setting it up, once

The LA1010 has no firmware of its own in memory. At every plug-in it needs two files from Kingst: the
firmware for its USB chip and the configuration of its FPGA. They are Kingst's property, so dsomod cannot
include them. They are inside Kingst's own program, and since 0.12.4 the scope takes them out of it; nothing has
to be unpacked, installed or run on a PC. The README has this with every button and message:
[Kingst LA1010, step by step](guides/kingst-la1010.md#kingst-la1010-step-by-step). In short:

1. On any computer, download **KingstVIS for Linux** from [Kingst](http://www.qdkingst.com/download). It has to be
   the Linux one, also if your computer runs Windows.
2. Copy that one file, as it is, to a USB stick (FAT). Its name has to contain `KingstVIS` or `vis_linux`, as
   it does when you download it. The stick needs some room left, because the program in the file is unpacked onto it for a moment; if
   there is too little, the screen says how much it takes.
3. Put the stick in the scope and open **Decode → (any decode type) → Logic Analyzer**. It starts by itself and
   shows how far it is; leave the stick in. At the end it says `The LA1010's files are taken out of KingstVIS. Now
   plug in the Kingst analyzer`.
4. Swap the stick for the LA1010 and press **RUN**.

The files are now in `/etc/dsomod/kingst` on the scope and stay there. From then on, plug the analyzer in and press
RUN. The first capture after each plug-in takes a few seconds longer, because the files are sent to it.

If it does not work:

| It says | Do |
|---|---|
| unpacking it needs N MB free on the stick | make room, or use another stick |
| the download is damaged or not complete | download it again |
| there is no program KingstVIS in it | it is not the Linux download |
| its list of files is not understood, its files are not where its list says, or it has no files for the LA1010 | this version of KingstVIS is built in a way dsomod does not know. 3.6.6 is known to work; please report which one it was |

Tried with the version Kingst offered on 2026-12-19, KingstVIS 3.6.6, in the emulator. Other versions should work as
well: the files are found by the way Qt, the toolkit KingstVIS is made with, stores files in a program
([results](#results-taking-the-files-out-of-kingstvis-2026-12-19)).

It also works with the `.tar` that Safari makes of the download, with the unpacked `KingstVIS` folder or with the
program file `KingstVIS` on the stick, and from a console
with `dsomod la kingst`.

<details>
<summary>The other way: sigrok's script on a PC with Python</summary>

1. Unpack KingstVIS for Linux, and get sigrok's tools: `git clone https://github.com/sigrokproject/sigrok-util` (the
   whole folder; the script uses a file from another folder in it).
2. Run the script on the program file, in an empty folder:

   ```sh
   mkdir kingst && cd kingst
   python3 ../sigrok-util/firmware/kingst-la/sigrok-fwextract-kingst-la2016 ../KingstVIS/KingstVIS
   ```

   sigrok tested the script with several 3.5 versions of KingstVIS.
3. Copy `kingst-la-01a2.fw` and every `kingst-la1010…-fpga.bitstream` (`a0`, `a1` and `a2`: your LA1010 is one of
   three versions) to a USB stick, into its top folder or a folder `kingst`, and open Decode → Logic Analyzer with
   the stick in. It says `N Kingst files copied from the USB stick`.

</details>

### What is different from the FX2 analyzers

| | |
|---|---|
| Channels | D0–D7. The other eight are not read: everything from the trigger to the decoders works on 8 channels |
| Rates | 20k, 25k, 50k, 100k, 200k, 250k, 500k, 1M, 2M, 4M, 8M, 16M: those that divide the analyzer's 800 MHz clock. With 3M, 6M, 12M or 24M set, the next lower one is used, and the screen says so |
| Not 100 MHz | the LA1010 has no memory and sends every sample at once, so the scope's USB port sets the limit, as for the FX2 analyzers ([below](#sample-rate-and-the-usb-host)). Start with 1 MHz |
| Lost samples | fx2lafw stops when the scope reads too slowly, and dsomod reports it. What an LA1010 does then is not known. If a signal looks wrong at a high rate, compare with a lower one |
| Input threshold | 1.4 V; `dsomod la kingst threshold 1.65` changes it (0.4 to 4.0 V). The formula was worked out by sigrok for the LA2016 and may be off on an LA1010 |
| Trigger | in software, as for the FX2 analyzers |
| [EXT sync](#ext-sync-lanes-aligned-with-ch1ch2-one-wire-experimental) | not available: it needs a pin of the FX2 boards |
| Other Kingst models | the LA1016, LA2016, LA5016 and LA5032 are recognised and refused. They have memory of their own and are read in another way |

### Trying it and reporting

It helps to know first whether your LA1010 works with sigrok at all: try it on a PC with PulseView and the
same files (in `~/.local/share/sigrok-firmware/`). `lsusb` should show `77a1:01a2`. Then on the scope:

1. `dsomod la` from a console, Terminal or SSH: is it listed?
2. `dsomod la capture -r 1M -n 1M` with a known signal on D0 that your LA1010's inputs can take, such as a
   1 kHz square wave. The summary counts the edges of each channel: 1 kHz for 1 s is about 2000.
3. Higher rates, until the numbers no longer fit.

Please report what it printed, also when it failed (the message says at which step), and the lines of
`dmesg | grep la:`. There is a risk: a wrong FPGA file or register could in theory put the analyzer in a
state that only unplugging ends. Nothing is written to its permanent memory, so unplugging it returns it to
how it was.

## Sipeed SLogic8 U2 (experimental)

Also sold as "SLogic Combo 8". Since 0.20.0 dsomod drives it with its eight channels, D0–D7. Everything else on this page works the
same with it. **[Step by step](guides/slogic8-u2.md)**: its button and light, the wires, the first capture, every message.

**One user has tried it with a real one** (an SLogic Combo 8, USB ID `359f:0300`), with 0.20.0: [up to 2 MHz](#results-on-a-real-scope-0200-2026-12-29).
The driver was written from what Sipeed documents about the protocol (the code is our own) and tested against a virtual SLogic8 U2 in the
emulator that was written from the same source.

| | |
|---|---|
| USB ID | `359f:3000`; `359f:0300` with older firmware. The other SLogic models (16 U3, 32 U3) use another protocol and are refused by name |
| Files | none. It has its own firmware, so nothing has to be loaded, and there is no extra package |
| Inputs | **0 to 3.6 V** (Sipeed); high above 2 V, low below 0.8 V. The threshold cannot be set |
| Rates | 1, 2, 4, 5, 8, 10, 16 and 20 MHz are its own. Below 1 MHz it runs at 1 MHz and dsomod keeps one sample of 2 to 50. With 3, 6, 12 or 24 MHz set, it takes 2, 5, 10 or 20 MHz, and the screen says so |
| Lost samples | the analyzer loses them without a word when the scope reads too slowly. dsomod compares the number of samples with the time, keeps what surely came before the hole and says `Samples are missing after the first …`. It sees holes from 3 to 5 transfers on (30 to 45 ms up to 1 MHz, 25 to 40 ms at 2 MHz, 3 to 8 ms at 16 MHz), however long the capture is, and any hole that comes from a reserve that was full; a shorter one can go unnoticed. (In 0.20.0 it was 3 transfers plus 1 % of the time that had passed: after 16 seconds a hole of 0.18 s could go unnoticed.) For this even a short capture takes a quarter of a second. `SLOGIC_GAPS=1` in `/etc/dsomod/la.conf` switches the check off |
| Trigger | in software, as for the FX2 analyzers |
| [EXT sync](#ext-sync-lanes-aligned-with-ch1ch2-one-wire-experimental) | not available: it needs a pin of the FX2 boards |

What dsomod sends: vendor request `0xB1` with the rate in MHz (16 bits), 8 channels and pattern 0, once more if nothing has come after a
second. The samples come on bulk endpoint `0x81`, one byte each, without a header. There is no stop command that can be relied on;
the endpoint is read empty before and after a capture, for 0.3 seconds at most. When samples still come then, the command goes out before
the transfers are handed in, and the first two transfers do not count (20 ms at 1 MHz): they may hold samples of the capture before.
(Up to 0.20.0 the command came behind the transfers. In the emulator the old stream filled those first, so a capture straight after another one began with
up to 164 ms of old samples.)

## Opening it

**Decode → (any decode type) → Logic Analyzer**, on the last page of the Decode side menu.
phoenix's Decode menu has one menu file per type (UART, LIN, CAN, SPI, IIC), so the item is
in each of them.

The analyzer has a screen of its own. While it is open, phoenix (the scope application) is
stopped, as with the dsomod menu; **MENU** (or Exit) closes the screen and phoenix starts
again with its settings. `dsomod la screen` opens the same screen from a console.

The screen has all of the analyzer's settings and long captures. For D0–D7 next to CH1
and CH2 while the scope keeps running, use the lanes in the wave area
([below](#d0d7-in-the-scopes-wave-area)). The screen turns the lanes off while it is open
and back on when it closes.

## The screen

Left: the settings. Right: D0–D7 of the last capture, with the decoded bytes under their
channel.

| Control | Does |
|---|---|
| V0 knob | select a setting |
| H-POS knob | change it |
| V0 push | Capture / Save to USB / Exit, or the next value |
| RUN/STOP or SINGLE | capture; while one runs: end it here and keep what there is |
| T/DIV knob | zoom in (clockwise) and out around the middle; push: the whole capture, and back |
| LEVEL knob | move the view by a tenth of it; push: to the trigger |
| F1, F2 | back, forward by half the view; held: goes on, after a while by a whole view at a time |
| F3, F4 | to the last change before the view, the first one after it. With a decoder only its channels count |
| F5 | to the trigger (without one: to the start) |
| F6 | hide the settings and show them again; while they are hidden V0 and H-POS move the view too, V0 push brings them back |
| MENU | cancel a capture, stop decoding or saving; otherwise close the screen |

F1 to F5 are the keys beside the LCD, and the screen names them there. F6 is the key next to them, at the menu's edge.
A USB keyboard's keys stand for the scope's, as everywhere (F1 to F6, arrows, Enter, Esc, PgUp and PgDn for T/DIV;
[USB_INPUT.md](USB_INPUT.md)); it has not been tried on this screen.

### With a mouse

Since 0.14.0 a [USB mouse](USB_INPUT.md#mouse) has a pointer here. With a USB analyzer in the front port both need a hub.

| Do this | To |
|---|---|
| click a line of the settings | select it; on Capture, Save to USB and Exit also do it. A click on Capture while one runs ends it |
| click `<` or `>` beside the value, or the wheel over the line | change it |
| wheel over the traces | zoom by two; the time under the pointer stays there |
| drag the traces | move the view |
| double click the traces | the whole capture, and back |
| click or drag on the bar under the time axis, wheel over it | that place comes to the middle; the wheel moves by a tenth of the view |
| the arrow at the bar's left end | hide the settings and show them again (F6) |
| the five keys at the right edge | F1 to F5; Back and Forward go on while the button is held |
| the **x** at the top right, or the right button | MENU |

The click targets are named while the screen is drawn (`input_spot()`, [OWN_SCREENS.md](OWN_SCREENS.md#the-mouse)).

Under the time axis a bar shows the whole capture: thick where the decoder's channels change (all channels without a
decoder), thin where they are quiet, the trigger in orange, and a frame around the part in view.

| Setting | Values |
|---|---|
| Rate | 20 kHz … 24 MHz (20k, 25k, 50k, 100k, 200k, 250k, 500k, 1M, 2M, 3M, 4M, 6M, 8M, 12M, 16M, 24M) |
| Buffer | samples in one capture: 10k … 20M, or max, as far as free memory allows (phoenix is stopped, so nearly all of it but 10 MB; at most 32M); the time it covers is shown. `SAMPLES` in `la.conf`, 0 for max |
| Trigger | none, or a rising or falling edge on one channel |
| Pre-trigger | 0–90 % of the samples before the trigger |
| Decode | off, UART (RX channel, baud rate), I2C (SCL, SDA), SPI (CLK, MOSI, CS or none, mode 0–3) |
| Zoom, Position | the view |
| If too slow (since 0.21.0) | what to do when samples were lost: stop, or try 2 to 6 times in all. Not with a trigger ([below](#when-samples-go-missing)) |
| Speed Test (since 0.21.0) | V0 push: finds the highest rate that loses nothing with the Buffer that is set, and sets it. The capture on the screen is lost |

The settings are kept in `/etc/dsomod/la.conf`. Changing the decoder decodes the last
capture again; there is no need to capture again.

A capture that fails or is cancelled leaves the last good one on the screen, if there is
memory for both. When the analyzer stopped because the scope read too slowly, the samples before
that are shown. After a new capture the view covers the same time at the same distance from the trigger as before.
With a trigger, the screen first fills the part before it (a trigger in that time does not count)
and then waits for it until you cancel. The dashed
line and "T" on the time axis mark the trigger; times are counted from it.

**Save to USB** writes `dsomod_la_001.sr`, `_002`, … to the USB stick. PulseView opens
these files (File → Open), as does `sigrok-cli -i`.

## D0–D7 in the scope's wave area

**Decode → (any decode type) → D0-D7 = On**, on the last page of the Decode side menu next
to Logic Analyzer (or `dsomod la lanes 1` from a console). phoenix keeps running. Up to 8
lanes are drawn in its wave area, under CH1 and CH2, at phoenix's time base and horizontal
position. They follow the T/DIV and H-POS knobs, and they keep updating while the scope is
stopped.

**The lanes are not time-aligned with CH1/CH2.** The analyzer and the scope share no
clock and no trigger, and the scope cannot see when the analyzer's capture started. So a
lane edge drawn above or below an analog edge says nothing about which came first. The
status line over the lanes says so every time: `D0–D7 · 1 MSa/s · not time-aligned with
CH1/CH2 · D7↓`. What the lanes do share with CH1/CH2 is the time scale (pixels per
second) and the place of the trigger:

* With an analyzer trigger (the Logic Analyzer screen's Trigger setting, or
  `dsomod la lanes set trigger`), the analyzer's trigger sample is drawn at the column of
  phoenix's trigger mark. A small triangle and a dashed line over the lanes mark it.
* Without one, or when the analyzer's trigger does not come within three screen widths
  (at least 0.3 s), a capture is shown anyway and the status line says
  `auto (no D7↓)`. The lanes then show "some recent stretch" of the signals.

Each capture is as long as the wave area is wide (15.4 divisions). The rate is the highest
of the analyzer's rates that fits 1M samples into that time, up to 1 MSa/s by default
(`set rate`). If the analyzer stops twice in a row because the scope read too slowly
(see [below](#sample-rate-and-the-usb-host)), the lanes go one rate lower; after 20 good
captures they try the next rate up again. At slow time bases a capture takes as long as
the screen shows, so the lanes update once per screen; they do not roll.

| Drawn | Meaning |
|---|---|
| `D0` … `D7` at the left | the lane's channel |
| a line at the top or bottom of the lane | high or low; a vertical stroke is an edge, a filled column means more than one level in that column |
| dotted lane | no data for this column (before the capture's first sample, after its last, or no analyzer) |
| boxes under the lanes | the bytes from the Logic Analyzer screen's decoder (UART, I2C, SPI), up to 96 per capture; a box too narrow for its text is drawn without it |
| status line, above the lanes | rate, "not time-aligned", the trigger; or what is wrong, in the theme's warning or error colour |

The colours come from the active theme: the lanes get whichever of the theme's run,
math, accent and text colours is furthest from the CH1 and CH2 colours, the labels the
dim text colour, the guides the grid colour, the status line the accent, error or run
colour. Without a theme, the stock colours are used.

Settings (`/etc/dsomod/la.conf`, shared with the Logic Analyzer screen):

```sh
dsomod la lanes 1                    # on (a background process); 0 = off
dsomod la lanes status               # what it shows: scope time base, rate, captures
dsomod la lanes set mask 0f          # only D0..D3 (bit n = Dn)
dsomod la lanes set height 16        # pixels a lane, 12..50 (default 20)
dsomod la lanes set place top        # top or bottom of the wave area (default bottom)
dsomod la lanes set rate 4M          # the highest rate the lanes may use (default 1M)
dsomod la lanes set trigger 2f,3=1   # as la capture -t; "screen" (default) = the screen's Trigger; "none"
```

A display theme can colour the lanes and set their height: `lane_colors` and `lane_height`
([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md#logic-lanes)). A theme's `lane_height` wins
over `set height`. Without them all lanes take one colour, the theme's colour least like
CH1's and CH2's.

**Sharing the analyzer.** The lanes capture again and again. When the web page's Logic
tab or `dsomod la capture` wants the analyzer, the lanes cancel their capture and step
aside (the status line says "paused"); they start again 3 s after the other capture ends.
The Logic Analyzer screen turns the lanes off while it is open and on again when it
closes. The lanes are off after each boot.

**Not drawn:** in XY mode (the status line says so), in the zoom view's two halves, in
phoenix's safe mode, and with any phoenix other than 20250418 (nograb.so checks the
functions it uses first; [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#d0d7-lanes-plac)).

### EXT sync: lanes aligned with CH1/CH2 (one wire, experimental)

Untested on a real scope; tested in the emulator only ([below](#results-ext-sync-suniv-emulator-2026-12-09)).

The analyzer can trigger the scope. fx2lafw drives the FX2's pin PA1 (its LED) low just
before it starts sampling, and high again at the next tick of its 125 µs timer. With a
wire from PA1 to the scope's EXT trigger input, every capture's first sample is the
scope's trigger:

1. Wire PA1 to the scope's trigger input and connect the grounds. PA1 is on the pin
   headers of the bare CY7C68013A boards; the cased "Saleae" clones usually do not bring
   it out. On the D models the trigger input is the generator's BNC: choosing EXT turns
   the generator off. phoenix calls the input 3.3 V CMOS with less than 10 kΩ input
   impedance; the FX2 is a 3.3 V part.
2. On the scope: Trigger → Edge, Source EXT, Slope Falling, Mode Normal.
3. `dsomod la lanes set sync ext` (`set sync off` goes back).

Each capture is shown only on the frames phoenix builds from the scope capture that PA1
triggered; frames of other captures show the lanes empty. nograb.so notes which capture
each frame was built from when phoenix queues it for the wave area, and which frame is
drawn when phoenix takes it from the queue
([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#ext-sync-phoenixs-frame-queue)). The status line says `EXT sync: aligned ±1 µs + fx2lafw start delay`
(± one sample at the rate used). The start delay is the time from PA1 falling to the
first sample: a few 8051 instructions in fx2lafw, so a few microseconds by our reading of
its code, not measured. To correct it, put CH1 and one D channel on the same edge, measure
the distance between the two edges with the cursors, and enter it in nanoseconds:
`dsomod la lanes set ext_offset 3000` (the lanes move right by that much).

Limits:

* Only the part of the screen right of the trigger has digital samples: move the trigger
  to the left with H-POS.
* A capture is at most 120 ms long. The LED blinks: 125 ms into an acquisition PA1 falls
  again and would trigger the scope a second time.
* The analyzer's own trigger is not used in this mode, and the scope's Auto mode cannot
  be used (it triggers by itself; the status line says so).
* A few captures a second at most: after each frame the lanes wait for phoenix to arm
  again (0.2 s, longer at slow time bases or after a missed trigger).
* nograb.so needs a page of memory at address `0xf000`, just below phoenix's code. Where
  the kernel refuses it (`vm.mmap_min_addr` above 61440; the emulator's kernel has 4096),
  frames are matched by the arm count when they are drawn instead, and a frame of the
  previous capture can then get the lanes when the scope is busy.
  `/tmp/dsomod-lanes.log` says which of the two is used.

What cannot be done, and why:

* **The scope triggering the analyzer:** no trigger output was found. In phoenix's
  code the only pins it drives are the FPGA's chip select and the USB power switch, and
  Pass/Fail's output is only a flag in software (static analysis of phoenix 20250418).
* **A D0–D7 pattern triggering the scope:** fx2lafw has no hardware trigger. The
  analyzer learns of a pattern only when the samples have come over USB, milliseconds
  later; a software Force (`:TRIGger:FORCe`) would come that much too late, with
  milliseconds of jitter.
* **Aligning without the wire:** the analyzer and the scope share no clock, and dsomod
  does not learn when phoenix's capture was triggered to better than milliseconds.

How: a background process (`dsomod la lanes run`, `la_lanes.c`) captures and writes, for
each column of the wave area, which levels each channel had in that column, and the
decoded bytes, to `/tmp/dsomod-lanes` (`lanes.h`). nograb.so (`pla.c`) reads phoenix's
time base and position for it and draws the lanes into phoenix's frame just before
phoenix copies it to the screen, so phoenix's menus stay on top. The menu item is in
60-dsomod's `usr/share/dsomod/menu.d/62-la.menu`; it runs `dsomod la lanes 0|1`.

## Sample rate and the USB host

(This is about the FX2 analyzers. What the others do is in their sections above.)

The analyzer cannot pause. It sends the samples as it takes them, and the scope must read
them as fast. If the scope reads too slowly, the FX2's 2 KB FIFO fills and fx2lafw stops
the acquisition. Nothing after that point arrives, and nothing before it is missing. dsomod
notices the silence and says so: "the analyzer stopped after N samples: the scope read too
slowly (FIFO overflow). Choose a lower sample rate", or, if nothing came at all, "no
samples from the analyzer within 3 s". A capture is therefore either complete or refused;
it never has silent gaps.

How fast the scope can read:

* With the analyzer straight on the front port, the link is USB 2.0 high speed (480 Mbit/s).
  The scope's CPU (ARM9, 408 MHz) and its MUSB controller set the real limit: the CPU copies every byte itself, since the
  controller has no DMA here. One user measured [2 MHz, and less for the longest captures](#results-on-a-real-scope-0200-2026-12-29).
* Behind a full-speed hub (USB 1.1, and the emulator's hub), the link is full speed
  (12 Mbit/s). That carries at most about 1 MB/s, so the highest usable rate is about 1 MHz
  or less. Behind a USB 2.0 hub the analyzer should stay at high speed, sharing it with the
  other devices on the hub; that has not been tried on the scope. The web page and
  `dsomod la` show the link speed.
* In the emulator, 500 kHz always worked, 1 MHz sometimes, 2 MHz and above never. That is
  a limit of QEMU's MUSB model, not a measurement of the scope.

Start at 1 MHz and go up. The screen and `dsomod la capture` say when a rate is too high.

**Take enough samples.** At least 4 to 5 for each period of the fastest signal, better 10. With fewer, a pulse shows up on
one channel and not on the next one, although both are wired to the same signal.

### When samples go missing

(Since 0.21.0. How much it helps on a real scope is not known: it has run in the emulator only.)

An analyzer sends without a pause, and the scope has other things to do as well. Between the two are

1. the analyzer's own memory: 2 KB in an FX2, which is 8 ms at 250 kHz and 1 ms at 2 MHz;
2. **the reserve**: memory that the scope's USB driver fills by itself while dsomod is busy. It holds up to a second (0.20.0: 0.13 to 0.16 seconds), 0.8 s at 2 MHz,
   0.4 s at 4 MHz, 0.2 s at 8 MHz.

The message says which of the two was too small:

| Message on the screen | It means | What to do, in this order |
|---|---|---|
| `The scope was busy too long: a smaller Buffer or a lower Rate helps` | the reserve ran out | 1. a smaller **Buffer**. 2. a lower **Rate**. 3. `KEEP_FREE_MB` 16: the largest Buffer gets smaller, and the scope more room to work. 4. close what else runs: the web page's Scope tab, a stick that is being written |
| `USB is too slow for this Rate: Speed Test finds one that works` | the reserve was hardly used, the samples were lost before it | 1. **Speed Test**. 2. the analyzer straight in the front port, without a hub. 3. **If too slow**: `try 3 times`, when it happens now and then |

On the console the same is said with the numbers: `reserve: 786 ms, at most 467 ms used`.

These settings are for trying things out. They are in `/etc/dsomod/la.conf`, and count from the next capture on, for the screen, the
web page and the console. In the [Terminal](TERMINAL.md) or over SSH:

```sh
dsomod la settings                 # all of them, with their values and what they do
dsomod la set KEEP_FREE_MB 16      # change one
dsomod la set KEEP_FREE_MB default # as it was
dsomod la speed                    # the speed test, with the numbers for each rate
dsomod la speed -n 20M -s 10       # with a buffer of 20M samples, 10 seconds a rate at most
```

| Setting | Normal | What it does, and when to change it |
|---|---|---|
| `AGAIN` | 0 | **If too slow** on the screen: without a trigger, capture again up to 5 times when samples were lost |
| `KEEP_FREE_MB` | 10 | the memory that the largest Buffer leaves free, 6 to 40 MB. Higher when long captures fail at a rate that short ones manage |
| `RESERVE_MS` | 0 | how long the reserve lasts, in ms: 0 is as much as fits, 1000 at most. Lower (200) only if a capture does not start and says `USB transfer refused` |
| `PREPARE` | 1 | 1 takes the memory for the samples before the analyzer starts, 0 during the capture, as 0.20.0 does |
| `PRIORITY` | 1 | 1 reads the analyzer before the scope's other programs get their turn, 0 as 0.20.0 does |
| `SLOGIC_GAPS` | 0 | SLogic8 U2 only: 1 switches the check for missing samples off. The times after a hole are then wrong |

`PREPARE` 0, `PRIORITY` 0 and `RESERVE_MS` 164 together come close to 0.20.0. If a capture works with them and not without,
please [report it](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues).

## Decoders

| Protocol | Reads | Shown |
|---|---|---|
| UART | 8 data bits, no parity, 1 stop bit, idle high, LSB first, each bit in its middle. Needs at least 3 samples per bit. It locks on after a full idle frame or a good stop bit, so it does not decode noise at the start. | each byte in hex; a missing stop bit in red |
| I2C | START and STOP (SDA changing while SCL is high), bits on SCL rising, the 9th bit ACK/NAK, 7-bit addresses | `S`, `@50 W` (address and direction), data bytes, NAK in red, `P` |
| SPI | mode 0–3 (CPOL, CPHA), MSB first, 8-bit words, chip select low (or no CS) | each MOSI byte |

There is no limit to the number of decoded items, on the screen or in `dsomod la decode` (up to 0.13.0 both
stopped at 20,000). With more than 3000 in view the screen draws a band where they are instead of the bytes.

## From a console or SSH

```sh
dsomod la                                  # the analyzers that are plugged in
dsomod la capture -r 4M -n 2M -t 7f -o /mnt/udisk/spi.sr   # D7 falling, 4 MHz, 2M samples
dsomod la capture -r 1M -n 500k --usb      # dsomod_la_NNN.sr on the USB stick
dsomod la capture -r 1M -n 100k -o - > raw.bin   # raw samples to stdout (one byte per sample, D0 = bit 0)
dsomod la decode /mnt/udisk/spi.sr spi:5:6:7:0
dsomod la decode capture.bin -r 1M uart:2:115200
dsomod la decode capture.sr i2c:3:4
dsomod la speed                            # the highest rate that loses nothing (since 0.21.0)
dsomod la settings                         # how the analyzer is read, and "dsomod la set KEY VALUE" (since 0.21.0)
dsomod la kingst                           # Kingst's files: take them from the stick (KingstVIS or ready made), list
dsomod la kingst threshold 1.65            # the LA1010's input threshold, in volts
```

| Option | Meaning |
|---|---|
| `-r RATE` | samples per second, 20k … 24M (a divisor of 48 MHz or 30 MHz); default 1M |
| `-n SAMPLES` | default 1M; `k` and `M` suffixes |
| `-t TRIGGER` | per channel: `r` rise, `f` fall, `e` either edge, `=0` / `=1` level; several conditions must all hold, e.g. `2f,3=1` (D2 falling while D3 is high) |
| `-p PERCENT` | samples before the trigger, default 10 |
| `-w SECONDS` | wait this long for the trigger, default 10; `0` waits until Ctrl-C |
| `-o FILE` | `.sr` (sigrok session), `.vcd`, `.csv` or raw; `-` = raw to stdout |
| `--usb` | the next free `dsomod_la_NNN.sr` on the USB stick |
| `-q` | no summary |

Exit status: 0 done, 1 failed (no analyzer, no trigger in time, read too slowly, …),
2 usage error. One capture runs at a time; while the screen is open, `dsomod la capture`
refuses to start. The D0–D7 lanes step aside for it.

The summary after a capture gives the analyzer, the firmware version, the link speed, the
trigger position and the number of edges per channel.

## Web page

The **Logic** tab of the web page ([NETWORK.md](../workspace/custom_fw/docs/NETWORK.md),
network kernel) captures with the same analyzer and decodes in the browser. The scope
captures into its memory and then sends the capture, run-length coded
([`POST /api/la`](WEB_API.md#logic-analyzer-apila)), so the network does not need to keep
up with the sample rate.

| Control | What it does |
|---|---|
| Rate, Samples | as on the screen; the samples offered stop at what the scope's free memory allows |
| Pre-trigger | 0 to 90 % of the samples before the trigger |
| Wait | how long the scope waits for the trigger: 1 to 60 s |
| Trigger | one choice per channel: rise, fall, either edge, 0 or 1. All the conditions set must hold at once, as with `-t` on the console |
| `Capture` / `Stop` | Stop ends a capture that is still waiting for its trigger |
| `.sr`, `.vcd`, `.bin` | save the capture: a sigrok session for PulseView, a value change dump, or one byte a sample (D0 = bit 0) |

* Mouse wheel over the traces: zoom. Drag: move. Double-click: the whole capture.
  Click: cursor A, Shift+click: cursor B. Times count from the trigger.
* **Decode**: three decoders at once, each UART (RX, baud), I2C (SCL, SDA) or SPI (CLK,
  MOSI, MISO, CS, mode). They work as the screen's decoders do; the web page also decodes
  MISO. The web page also has CAN, LIN, DMX512, 1-Wire, I2S/TDM, Manchester and PWM
  decoders ([WEB_ANALYZER.md](WEB_ANALYZER.md#the-logic-tab-more-decoders)). The bytes
  are drawn under their channel and listed in a table: click a row to zoom to it. The
  table lists the first 1,000; the count above it gives them all.
* **Live**: captures again and again and shows each one, with the capture rate and the
  dead time ([WEB_ANALYZER.md](WEB_ANALYZER.md#the-logic-tab-live-view)).
* **Info**: the analyzer, its USB ID, port and link speed, the rate the scope read at, the
  cursors (A and B from the trigger, Δt, 1/Δt), and for each channel the number of edges
  and the mean frequency over the whole capture.
* The settings and decoders are kept in the browser.

One capture runs at a time on the scope. While the analyzer's screen is open or the
console captures, the page gets "the analyzer is in use" (`409`). The D0–D7 lanes step
aside for the page. The page needs a
network. A WiFi dongle or a wired USB adapter sits on the front port too, so the adapter
and the analyzer share the port through a hub (see the hub note
[above](#sample-rate-and-the-usb-host)). Only a network over the back port (`USB_NET`,
[NETWORK.md](../workspace/custom_fw/docs/NETWORK.md)) leaves the front port to the
analyzer.

## How it works

* **Finding the analyzer:** `/sys/bus/usb/devices`, matching the four USB IDs above.
* **Firmware:** the FX2's built-in loader (vendor request `0xA0`) writes fx2lafw into its
  RAM, holding the CPU in reset (`CPUCS`, `0xE600`). The chip then disconnects and comes
  back as "sigrok fx2lafw". dsomod waits for it (up to 6 s).
* **Capture:** the same commands as libsigrok's fx2lafw driver: `0xB0` firmware version
  (major 1 required), `0xB2` chip revision, `0xB1` start (clock 48 or 30 MHz, divider). The
  samples arrive on bulk endpoint `0x82`. dsomod queues transfers of about 10 ms each (16 KB at most)
  before it sends the start, as libsigrok does: up to 96 of them, which last a second or, from 2 MHz on, 1.5 MB (`la_read.h`;
  up to 0.20.0 it was 4 to 16). If the kernel has no room for all of them, it goes on with fewer.
* **During a capture** (since 0.21.0) dsomod does nothing that takes long: every page of the samples' memory is touched before the start,
  the screen writes only its status line, and the program runs at a higher priority (nice −8).
* **Trigger:** in software, on the samples as they arrive. The pre-trigger samples come
  from a ring buffer, so the trigger is always at `pre %` of the capture. Up to 0.20.0 the ring was put in order as soon as the trigger came,
  while the analyzer was sending; now that is done at the end.
* **No libusb:** everything goes through Linux usbfs (`/dev/bus/usb`). If mdev made no
  node, dsomod makes a temporary one. The scope's own kernel registers usbfs (seen in the
  DSO2D15's boot log), so the network kernel is not needed.
* **Files:** `.sr` is a sigrok session (zip, format version 2: `version`, `metadata`,
  `logic-1-1`), written to `NAME.part` first and renamed when complete.

Source: `workspace/custom_fw/src/dsomod/la.c` (capture, files), `la_decode.c` (decoders), `la_view.c` (going through a
long capture), `la_ui.c` (screen), `la_lanes.c`, `lanes.h` and `pla.c` (the lanes in the wave area); `api_la_get` and `api_la_capture` in `web.c` and the `la` part of
`web_index.html` (web page). The Decode menu items are in 60-dsomod's
`usr/share/dsomod/menu.d/60-dsomod.menu`: they run `dsomod native open-la`, which asks the
dsomod watcher to open the screen, as Utility → System → dsomod Menu does for the dsomod menu.

**Long captures** (`la_view.c`). A capture of 30 million samples cannot be read again for every picture on this CPU. For each block of 256 samples two
bytes are kept: which channels were 1 in it, and which were 0. A channel with both has changed there. The traces, the bar and the jump to the next change look at
these first and read samples only at the edges of a column or in the block where something changes. The decoders skip the blocks in which their
channels are quiet. The decoded bytes are not kept, only where the decoder stood before every 512th of them; the ones in view are decoded again from there.

## fx2lafw licence

The four `.fw` files are from sigrok-firmware-fx2lafw 0.1.7, unchanged. fx2lafw is free
software under the GNU GPL, version 2 or later. The firmware, its licence (`COPYING`) and
the complete source of that version are in
[`workspace/custom_fw/firmware/fx2lafw/`](../workspace/custom_fw/firmware/fx2lafw/README.md),
with download addresses and SHA-256 sums. The dsomod package installs the firmware and
`COPYING` in `/usr/share/dsomod/fx2lafw/`.

## Testing in the emulator

The suniv emulator has a virtual FX2 analyzer, `usb-fx2la`
(`emu/suniv/qemu/hw/usb/dev-fx2la.c`):

```sh
FX2LA=1 NAND=build/nand.bin suniv/run.sh --headless          # on the front port, high speed
FX2LA=1 USB=1 NAND=build/nand.bin suniv/run.sh --headless    # with a USB stick, behind a hub (full speed)
FX2LA=realtime ...                                           # samples come at the real rate
```

It starts as a bare FX2 (`04b4:8613`), takes the firmware over `0xA0`, comes back as
"sigrok fx2lafw" if the image is fx2lafw, and answers `0xB0`, `0xB1` and `0xB2`. It stops
the acquisition the way fx2lafw does: once the host has not read for longer than the FIFO
lasts. With `FX2LA=realtime` the samples come at the set rate, and reading too slowly
overflows the FIFO (`podman logs dsomod-suniv` shows it). Without it, they come as fast as
the guest reads.

The samples are a fixed pattern, computed from the time since the start command: D0 10 kHz,
D1 1 kHz, D2 UART 115200 baud `dsomod fx2la\r\n`, D3/D4 I2C (100 kHz, a write of `00 A5` to
address `0x50` every 1 ms), D5–D7 SPI SCLK/MOSI/CS (1 MHz, `9F 5A` every 500 µs).
`emu/suniv/tools/fx2la_check.py` compares a capture with that pattern sample by sample:

```sh
$X pull /mnt/udisk/dsomod_la_001.sr build/la.sr     # copy a file out of the guest
python3 suniv/tools/fx2la_check.py build/la.sr
python3 suniv/tools/fx2la_check.py capture.bin --rate 1000000
```

The virtual LA1010 (`KINGSTLA=1`, `dev-kingstla.c`) sends the same pattern in the LA1010's layout, after the
same steps as sigrok's driver expects: firmware, FPGA file with its zero filling, registers, start. It takes any
files, so the tests used random bytes, not Kingst's. A start with a wrong register is refused, with the reason on
QEMU's console.

The virtual SLogic8 U2 (`SLOGICLA=1`, `dev-slogicla.c`) sends the same pattern too. It refuses rates and channel numbers
that Sipeed's description does not have. With `SLOGICLA=realtime` it makes the samples at the real rate and loses what the
guest reads too late, silently; its properties `lost` and `lost-at` say how many and from which sample on.

### Results on a real scope (0.20.0, 2026-12-29)

Reported by one user of a DSO2D15, with the analyzers straight in the front port (high speed). Not measured by us.

| Analyzer | Buffer | Result |
|---|---|---|
| Sipeed SLogic Combo 8 (`359f:0300`) | every size but the largest | works up to 2 MHz |
| | the largest (33M samples) | 1 MHz works every time, 2 MHz about every second time. A picture shows 33.2M samples at 2 MHz, 16.6 s, complete |
| Cypress FX2 | 1M samples | works up to 2 MHz |
| | the largest | works at 250 kHz |

Why the longest captures need a lower rate is not proven. Read from the code of 0.20.0: its reserve was short (0.13 to 0.16 s), and
three things in it took long while the analyzer was sending: new memory for the samples, the whole screen drawn four times a second, and the samples before
the trigger put in order. The FX2 has only 2 KB of its own as well, so a longer capture has more chances to meet a pause that is too long.

### Results: the longer reserve (suniv emulator, 2026-12-29)

0.20.0 against 0.21.0, with samples made at the real rate and the program stopped for a while in the middle of the capture.
One run for each line. The emulator's processor is not the scope's, so this shows how long a pause may be, not how long the scope's pauses are.

| Virtual analyzer | Pause | 0.20.0 | 0.21.0 |
|---|---|---|---|
| SLogic8 U2, high speed, 2 MHz, 4M samples | 200 ms | 93 ms missing | |
| | 400 ms | 288 ms missing | complete, the same samples as without a pause |
| | 600 ms | | complete, 680 of 786 ms used |
| | 1300 ms | | 567 ms missing, and it says that the reserve ran out |
| FX2, high speed, 250 kHz, 1M samples | 400 ms | stopped | complete |
| | 800 ms | | complete, 829 of 983 ms used |
| | 1400 ms | | stopped, and it says why |

* A trigger with 90 % before it, 12M samples at 4 MHz: 0.20.0 missed 47 ms, 0.21.0 nothing. At 5 MHz both lost samples.
* Triggered captures with 10, 60, 77 and 90 % before the trigger, on the SLogic8 U2 and the LA1010: 0 samples differ from the pattern.
* The largest buffer on the screen (28.9M samples, 28.9 s at 1 MHz): complete, with 7.3 MB of memory left at the lowest point.
* The virtual FX2 loses samples from 500 kHz on without any pause, in both versions: its 2 KB are too little for the emulator's timing. The reserve cannot help there.
* Speed Test on the screen and on the console, **If too slow**, every setting with right and wrong values, the web interface and the lanes beside CH1 and CH2.
* On a PC, `make test-la`: 2,425 checks of the reserve and of the samples' order, 0 wrong; the check for missing samples also with the longer reserve.

### Results: Sipeed SLogic8 U2 (suniv emulator, 2026-12-28)

None of this says how fast a real scope reads a real SLogic8 U2 ([that is above](#results-on-a-real-scope-0200-2026-12-29)).

* Without losses (the time check off, because the emulator is slower than the samples): 15 rates from 20 kHz to 24 MHz behind a full-speed hub,
  and 1, 4, 8 and 16 MHz at high speed: 0 samples differ from the pattern. 3 MHz gave 2 MHz and 24 MHz gave 20 MHz, and said so.
* With samples made at the real rate and lost silently: at 1 MHz and below, where the emulator keeps up, captures are
  complete and none is refused for nothing. From 2 MHz on, where it does not, every capture is refused. One capture at 100 kHz was called
  whole with a hole of 17 ms: shorter than what the check can see.
* The check itself runs on a PC against a model of the reading loop, 23,000 checks in `make test-la`: late programs, pauses at the
  start, in the middle and at the end, a cable that is too slow, clocks that differ by 500 ppm. Seven versions of the check that were broken on purpose are found.
* Trigger D7 falling with 20 % before it at the right sample; UART, I2C and SPI decoded as with the FX2 model.
* A start command that gets lost is sent again. A silent analyzer, the other functions of its button, the update mode and
  the other SLogic models each give their own message.
* The screen, the lanes beside CH1 and CH2 (they go down to 1 MSa/s by themselves) and the web interface (`/api/la`) captured with it.
* The FX2 and the LA1010 models give the same samples as before with the changed code.
### Results: Kingst LA1010 (suniv emulator, 2026-12-19)

* Captures at 20k, 500k, 1M, 2M and 16M, 200000 samples each, and two over the web (150000): 0 samples differ
  from the pattern. 3M gave 2M and 24M gave 16M, and said so. 4 million samples at 16 MHz: the same file behind a full-speed
  hub and at high speed.
* Versions 0x0a and 0x07; their FPGA files with and without filling. 0x04 without its file: the message names the
  missing file. An LA1016 is refused by name.
* Trigger D7 falling with 10 % before it at the right sample; UART, I2C and SPI decoded as with the FX2 model.
* The screen copied the files from a stick and captured; the lanes ran beside CH1 and CH2; the web page offered
  only the LA1010's rates.
* The speed of the virtual USB port says nothing about the scope's.
* On a PC, `make test-la` checks the stream's unpacking against an independent packer, with transfers cut at any
  byte, and the registers' contents.

### Results: long captures (2026-12-20)

* On a PC, `make test-la`: 22,500 checks on random captures (levels, next and last change, decoded items of any stretch against the plain way),
  0 wrong. The decoders give the same 81,862 items on 600 random captures as before the change.
* In the emulator with the virtual FX2 analyzer at 500 kHz: 20M samples (40 s, 322,546 UART bytes) and max (30.6M, 61 s, 493,504 bytes).
  A capture with a trigger and 30 % before it, ended with RUN/STOP after 37 s: the trigger is at its place, and the saved file of 18.5 MB is a correct `.sr`.
* All keys, also held, the view without the settings, capturing again with the view kept, and phoenix afterwards. With the virtual LA1010 at 4 MHz too, with I2C.
* The mouse, in the emulator with the virtual FX2 analyzer, a USB tablet and the network adapter on one hub: every line of [the table above](#with-a-mouse) but Save to USB
  (there were not enough USB channels for a stick as well).

### Results: taking the files out of KingstVIS (2026-12-19)

* **Kingst's real download**, KingstVIS 3.6.6 (29 MB, a 6 MB program in it): the firmware and all three FPGA files came out.
  Each is the same to the byte as what a separate script found in the program in another way (its zlib streams and Intel
  HEX texts). On the emulated scope, from the menu: 28 s from plugging the stick in, then a capture from the
  virtual LA1010 with them. KingstVIS itself was never started.
* On a PC with made-up files, `make test-la` (3072 checks, 0 wrong): programs with files packed by Qt's own tool `rcc` 6.11.2 in its formats 1, 2
  and 3, with and without symbols; tables made by the test in other orders and 9 MB apart; `.tar.gz` at several levels; half a
  download, other files, a KingstVIS without LA1010 files; 1500 damaged copies. It refused a file or gave the right bytes, and
  never crashed.
* In the emulator, with a made-up 42 MB download (a 36 MB program in it): the stick put in before and after the screen was opened,
  with and without an analyzer; all 4 files the same to the byte, then a capture with them. Also the unpacked folder, and a stick
  with too little room. It took about 2 minutes there, where the stick runs at 12 Mbit/s; most of it is reading and
  writing the stick. The time on a scope has not been measured.

### Results (suniv emulator, 2026-12-08)

* `dsomod la capture`: 1 MHz and 4 MHz, without a trigger and with `7f` and `3=1,4f`,
  saved as `.sr` and raw. Every file matched the pattern sample for sample (0 differ).
  `.vcd` and `.csv` were written. A trigger that never comes ends after `-w`; bad
  options give exit status 2.
* Decoders (on those files): UART `dsomod fx2la\r\n` with no errors; I2C
  `S @50 W ACK 00 ACK A5 ACK P` every 1 ms; SPI `9F 5A` every 500 µs at 4 MHz.
* The screen, opened from Decode → UART (page 2, F5) and Decode → SPI (page 2, F4): UART,
  I2C and SPI decoded on the screen; zoom, move and the trigger mark worked. Save to USB
  with the stick and the analyzer behind the emulator's hub (full speed): the `.sr` file
  matched the pattern (100,000 samples, 0 differ). Cancelling a capture kept the last
  one. `dsomod la capture` was refused while the screen was open. Without an analyzer,
  the screen said so and listed the supported ones. MENU went back to phoenix.
* `FX2LA=realtime`, 1M samples each: 500 kHz completed in 2 of 2 runs, 1 MHz in 1 of 3
  (the other two overflowed after 16,384 and 989,696 samples), 2 MHz and 4 MHz overflowed
  at the start. dsomod's message matched the model every time: "stopped after N samples"
  after an overflow during the capture, "no samples from the analyzer within 3 s" after
  one at the start. The guest kernel logged `musb_host_rx: Rx interrupt with no errors
  or packet!` during these captures, on the emulated controller.
* `make test-native`: all 12 checks passed with the five new Decode items loaded (13
  items in all).

### Results: web page (suniv emulator, 2026-12-08)

The virtual analyzer as a bare FX2 behind the emulator's hub (`FX2LA=1 USBNET=1`, so full
speed, samples as fast as the guest reads), the page in headless Chrome, the API with curl
and the SDK.

* **API:** 100,000 samples at 1 MHz with trigger `0r` came as 27,480 bytes, the trigger
  at sample 10,000; 4M samples at 24 MHz as 68,991 bytes. Both matched the pattern (0
  differ). `400` for a bad rate, sample count, trigger, pre-trigger or wait; `504` when the
  trigger did not come; `409` while another capture ran. Closing the connection during the
  wait for the trigger freed the analyzer 33 ms later.
* **Page:** 1M samples at 1 MHz with `D0 rise` in 1.8 s (274 kB sent). UART decoded
  `dsomod fx2la\r\n`; I2C gave 1,000 starts and stops and 999 addresses (one cut by the
  end of the capture). At 24 MHz with `D7 fall`, SPI gave `9F 5A`. (At 1 MHz the
  pattern's 1 MHz SPI clock is undersampled and nothing decodes, as expected.) Zooming
  from the table, cursors (Δt 198 µs, 5.05 kHz), and Stop while the page waited for
  `5r,7=1` (the analyzer was free again within 1 s) worked.
* **Exports** of the 1 MHz capture: `.sr` and `.bin` matched the pattern (0 differ);
  `.vcd` was written (1.98 MB).
* **SDK** (`dsomod_web.py la capture`): 2M samples at 4 MHz with `7f` saved as `.sr`, and
  100,000 at 1 MHz as `.bin`, matched the pattern; `504` and `400` came back as
  `ScopeError`.
* `make test-web`: the DSOL parser, edges, the UART, I2C and SPI decoders, VCD, CRC-32
  and the `.sr` writer.

### Results: D0–D7 lanes (suniv emulator, 2026-12-09)

Tested in the emulator only. `FX2LA=realtime`, the virtual analyzer on the front port
(high speed), phoenix's default setup (200 µs/div, CH1 sine, CH2 square), the screen's
trigger D7 falling, I2C decoding.

* **Drawing:** all 8 lanes under CH1/CH2 with their labels, the status line, the trigger
  mark at column 385 (the middle, as phoenix's), and the I2C bytes `S 00 A5 P` under the
  lanes (the address box, 22 pixels at this time base, was too narrow for `@50 W` and was
  drawn without text). The pattern's D0 10 kHz, D1 1 kHz, D2 UART bursts and the SPI
  chip select on D7 every 500 µs appeared at the right spacing. The lanes' colour (pink
  in the emulator's theme) differed from CH1 (yellow) and CH2 (teal).
* **Following phoenix** (time base and position set over SCPI): at 5 µs/div with the
  trigger 3.3 µs off centre the trigger mark moved to column 418, at 1 ms/div with
  2 ms to column 285, each where phoenix's own trigger arrow was; the lanes were
  captured again for the new time base. With the scope stopped, the lanes kept updating
  without leftovers in the frame.
* **Rate:** the realtime model overflowed now and then at 1 MSa/s; the lanes went to
  500 kSa/s after two overflows in a row and back to 1 MSa/s later. The lanes process
  used about 11 % of the emulated CPU.
* **Menu:** Decode → LIN, page 2, F4: D0-D7 Off removed the lanes and stopped the
  process; On started it again (`trig_decode_lin_menu.xml / D0-D7 = 0|1: exit 0` in the
  menu log). Re-tested at a host load of about 16: phoenix lost key presses shorter than
  about 400 ms, and the side menu closed when the next key came several seconds later
  (the lost keys were Hantek's, fixed since:
  [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc)).
* **No analyzer** (QMP `device_del`): the status line said "D0–D7: no FX2 analyzer on the
  USB port" in the theme's error colour, with dotted lanes. After `device_add` the lanes
  loaded fx2lafw again and came back by themselves.
* **Sharing:** `dsomod la capture -r 1M -n 20000` while the lanes ran took 0.58 s in all
  and matched the usual summary; the lanes said "paused" and went on afterwards. The
  Logic Analyzer screen turned the lanes off when it opened and on when it closed.

### Results: EXT sync (suniv emulator, 2026-12-09)

Tested in the emulator only. The virtual analyzer with `ext=on,mirror=on`: it reports
PA1's two edges at each start to the FPGA model's EXT input (`ext-fall-ns`,
`ext-rise-ns`), and its D1 copies the square wave on CH2's input (1234.567 Hz,
`freq-millihz`), so D1 and CH2 must line up. 200 µs/div, position 1.2 ms, Trigger EXT,
falling, Normal; `set sync ext`, `set mask 02`, `set rate 4M`.
`tests/la/ext_sync_measure.py` reads a screenshot and gives, for each CH2 edge where D1
has data, the distance to the nearest D1 edge (1 pixel = 4 µs here).

* **Before frames were tagged** (the arm count when a frame was drawn): 1 of 10 shots
  showed an analyzer capture on the wrong scope capture (every edge 22 µs off); a later
  run of 25 shots lined up. A trace of phoenix's FPGA transfers and frame queue showed
  why: the draw task often drew a frame of the earlier capture after the next arm, and
  that frame got the new capture's arm count.
* **With the tags:** 20 shots at low load and 10 more with the build without traces: all
  lined up, largest difference 0.5 px (2 µs, the measuring step). 15 shots with two busy
  loops in the guest: 13 lined up (largest difference 1 px), 2 caught a frame of another
  capture, which showed the lanes empty as it should; none showed the wrong capture.
  The trace showed every frame carrying the arm that followed the capture read for it,
  and the analyzer's data only on frames with the paired arm.
* **`set ext_offset 20000`:** the difference became 4.5–5.5 px (18–22 µs) in 4 shots;
  `set ext_offset 0` brought it back to 0.5 px.
* **Scope stopped** (the RUN/STOP key): "D0–D7: no scope trigger from PA1 (Trigger: EXT,
  falling, Normal)". SCPI `:STOP` did not stop phoenix in the emulator.
* **Trigger Mode Auto:** "D0–D7: the scope triggers without PA1 (Trigger Mode: Normal)".
* `/proc/<phoenix>/maps` showed the veneer page at `0000f000-00010000 r-xp`; phoenix ran
  on with the lanes turned off and on again.

### Results with a real analyzer (2026-12-08)

A "24MHz 8CH" clone with the USB ID `0925:3881` (its EEPROM holds only the ID). Its inputs
were not connected and read high all the time, so these tests show the USB side, not
signals.

* **On a PC** (dsomod built for x86, see below; high-speed port): `dsomod la` found it,
  the first capture loaded fx2lafw, and the analyzer came back as fx2lafw 1.4 at high
  speed. 1, 4, 8, 12, 16 and 24 MHz, 2M samples each: all completed, and the measured
  read rate equalled the sample rate (24.0M samples/s at 24 MHz), so the clock divider
  is right.
* **Too slow a reader:** dsomod was frozen for 1 s (SIGSTOP) during a 24 MHz capture.
  fx2lafw stopped the stream when its FIFO filled, and dsomod ended with "the analyzer
  stopped after 5963776 samples: the scope read too slowly (FIFO overflow)" and exit
  status 1. The next capture started clean and completed at 24 MHz.
* **sigrok-cli 0.7.2** found the analyzer as "fx2lafw … Saleae Logic" with the firmware
  dsomod had loaded, and captured from it. It read dsomod's `.sr` files (one from this
  analyzer, one from the emulator): sample rate, 8 channels and sample count were right.
  Its UART, I2C and SPI decoders gave the same bytes as dsomod's on the emulator file
  (its UART also decoded a broken frame at the start, which dsomod skips).
* **Passed through to the emulator** (`HOSTUSB=0925:3881`): `dsomod la` in the emulated
  scope found it, with fx2lafw already loaded. 200 kHz (1M samples) completed. 500 kHz,
  1 MHz and 2 MHz stopped with the FIFO message, after 56,320, 737,280 and 671,744
  samples. QEMU's path to a real device is slower than the virtual analyzer.

None of this says how fast the real scope's USB host can read.

### On a PC

`dsomod la` builds and runs on a Linux PC, which is the quickest way to try an analyzer.
The firmware path is set at build time; your user needs write access to the analyzer's
`/dev/bus/usb` node (for example sigrok's udev rules).

```sh
cd workspace/custom_fw/src/dsomod
gcc -std=gnu11 -O2 -DDSOMOD_VERSION='"pc"' \
    -DSHARE_DIR="\"$PWD/../../firmware\"" -I ../../build/dsomod \
    -o /tmp/dsomod $(sed -n 's/^SRCS := //p' Makefile)
/tmp/dsomod la
/tmp/dsomod la capture -r 24M -n 2M -o /tmp/la.sr
sigrok-cli -i /tmp/la.sr --show
```

`-I ../../build/dsomod` is for `web.c`, whose page header `make dsomod` generates.

### Decoder test vectors

`make test-la` (in `workspace/custom_fw`; needs `cc` and `node`) checks the decoders
against signals with known contents:

- `tests/la/gen_vectors.py` writes the vectors: raw samples (as `dsomod la capture -o
  x.bin`) and, for each, what it holds (bytes, frames, words, checksums, their verdicts
  and start times). The signals are built from the protocols' definitions, with their
  own CRC and checksum code, not from the decoders: UART with a framing error, I2C with
  a NAK from the slave and from the master, SPI in all four modes, CAN (standard and
  extended IDs, RTR, stuffing, a bad CRC, no ACK), LIN (enhanced and classic checksums),
  DMX512, 1-Wire (Read ROM with its CRC, no presence), I2S, left justified, TDM,
  Manchester (IEEE and Thomas), PWM and SWD.
- `tests/la/check_vectors.py` runs the scope's decoders (`la_decode.c`, built for the PC
  with `tests/la/dec_host.c`) and the web page's (`tests/la/web_dec.js`) on them and
  compares every item in order, its values and verdicts, and its start time.

**Results, 2026-12-10:** all 22 decoder runs agree with the vectors (the scope: UART,
I2C, SPI in 4 modes; the web page: those and CAN, LIN, DMX512, 1-Wire, I2S, left
justified, TDM, Manchester in both conventions, PWM). SWD has no decoder yet. The check
fails when a decoder is broken on purpose (a stop bit not read, the LIN checksum over the
data only, one CAN ID bit dropped). These are generated signals with clean edges: noise,
glitches and slow edges are not in them.

## Not done yet

* D0–D7 time-aligned with CH1/CH2 without the EXT wire ([EXT sync](#ext-sync-lanes-aligned-with-ch1ch2-one-wire-experimental)),
  and triggering the analog channels from D0–D7 or the other way round.
* An SWD decoder (the test vectors have an SWD signal).
* Combined triggers on the screen (the console and the web page have them), protocol
  triggers.
* MISO on the screen and in `dsomod la decode` (the web page decodes it), 16-bit SPI
  words, 10-bit I2C addresses, UART parity and inverted levels.
* A live view (capture again and again) on the analyzer's own screen (the lanes in the
  wave area and the web page have one).
* A live connection for PulseView (sigrok has no network driver for this); the web page
  and the SDK save `.sr` files instead.
* **Kingst LA1010: D8–D15, and more tests on a real one.** The trigger, the decoders, the files and the screens
  hold one byte a sample; 16 channels need all of them changed. The other Kingst models (with memory) are
  read in another way and are not started.
