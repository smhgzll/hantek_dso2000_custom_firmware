# Benchmarks

Most numbers come from the emulator; a few are from a real scope ([below](#real-scope)). This page holds measured numbers only. Each one says where it was measured and how. Emulator figures are not a real
scope's: use them to compare one firmware or setting with another, measured the same way.

## Real scope

A first look, with `dsomod top` in the web page's Terminal (DSO2D15, 0.11.0, 2026-12-13, 408 MHz,
WiFi connected, the web page open):

| Up | Whole CPU | phoenix | Memory in use |
|---|---|---|---|
| 27 min | 98.9 % (user 55, system 43) | 78.8 %, 16.1 MB | 27.6 of 55 MB |
| 31 min | 99.4 % (user 63, system 36) | 78.1 %, 16.0 MB | 29.2 of 55 MB |

Each row is one interval of 2 s. phoenix had been started again between the two. At the second
one the listed processes add up to about 88 %; processes that live shorter than the interval
are probably the rest (inferred). There is no figure of Hantek's own firmware on a real scope
to compare with.

Captures, with 0.12.1 (the same scope, 2026-12-17, 408 MHz, CH1 and CH2 on, 10 ns/div, 4K, four
measurements, WiFi; `/tmp/dsomod-pace.stats`, 5 s each):

| The trace placed | Captures a second | CPU time a capture |
|---|---|---|
| phoenix's way (`dsomod trig place stock`) | 25.1 | 31.6 ms |
| between the samples (the default) | 24.9 | 31.8 ms |

At 1 µs/div, with the trace as a wide band of radio noise on both channels: 20 captures a second,
39.6 ms each.

Planned:

* boot time to the first trace;
* phoenix's free RAM and CPU load at idle and with the network on;
* web screen frames per second over WiFi;
* SCPI queries per second, network vs. USB;
* the time each native menu command takes.

### After 0.21.0 against 0.18.0 (a real scope, 2026-12-30)

DSO2D15, 408 MHz, over WiFi, CH1 on at 0.5 V/div with the scope's own generator (sine, 2 Vpp, probe 10X), 4K, two measurements, the theme Amber Phosphor. "Before" is 0.18.0 with the quicker
composite video of 0.19.0. `/tmp/dsomod-pace.stats`, the two versions one after the other:

| Scene | Refresh | Before: captures/s | After 0.21.0 |
|---|---|---|---|
| 1 kHz, 200 µs/div | Stock | 30.0 | 33.1 |
| 10 MHz, 50 ns/div | Stock | 30.8 | 34.2 |
| 1 kHz with the FFT | Stock | 6.1 (150 ms of processor time each) | 17.4 (53.8 ms) |
| 1 kHz, 200 µs/div | Smooth | 24.0 | 26.0 |
| 10 MHz, 50 ns/div | Smooth | 24.1 | 27.3 |
| 1 kHz with the FFT | Smooth | 6.4 | 14.2 |

| | Before | After 0.21.0 |
|---|---|---|
| stopped, phoenix's share of the processor, Stock | 95 % | 94 % (the rest is for Smooth and Economy) |
| the same, Smooth | 81 % | 27 % |
| a step of the time base over SCPI, median of 24 | 173 ms | 173 ms |
| a step of V/div over SCPI | 118 ms | 129 ms |

The shorter wait in a step of the time base ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md)), 20 ms in the emulator, does not show in this number.

### Pictures a second, final state after 0.21.0 (a real scope, 2026-12-31)

The same scope (DSO2D15, 408 MHz, Amber Phosphor, a sine of 2 Vpp from its own generator, WiFi on). With the quicker drawing of the traces, measurements worked out 10 times a second,
and the FFT's graticule kept instead of drawn for every whole picture. "Before" is the state without the layer, one day older:

| | Before (Stock) | Stock | Smooth | Fast |
|---|---|---|---|---|
| CH1, 1 kHz, 200 µs/div | 32.5 | 36.4 | 52.9 | **56 to 58** |
| CH1, 10 MHz, 50 ns/div | 33.4 | 48.9 | 56.9 | **58.2** |
| CH1 with its FFT | 17.1 | 34.1 | 34.1 | **40 to 42** |
| CH1 and CH2 | not measured | | | 45.3 |
| CH1 and CH2 with the FFT of CH1 | not measured | | | 33.6 |

* The LCD itself shows 60 pictures a second, so more than that cannot be seen; with one channel 15 to 30 % of the processor is idle.
* The longest time between two pictures in Fast: 36 to 58 ms, with the FFT 51 to 75 ms. In Stock 0.14 s, because Hantek's own waits stay.
* What keeping the graticule brought (Fast, CH1 with its FFT): 26 to 28 pictures a second before, the longest gap 0.13 to 0.15 s.
* Stopped, the processor is 76 to 78 % idle in Smooth and Fast, and not idle at all in Stock.
* The colours on the LCD were right, with a menu open too (looked at by the owner of the scope).

### The layer (a real scope, 2026-12-31)

The same scope, signal and settings as on the day before, the versions one after the other. "Layer": the traces in a [layer of the display engine](DISPLAY_LAYERS.md).
"Light": the rest of the picture only every 0.1 s. `/tmp/dsomod-pace.stats`, captures a second:

| | Refresh | 1 kHz, 200 µs/div | 10 MHz, 50 ns/div | with the FFT |
|---|---|---|---|---|
| no layer | Stock | 32.5 | 33.4 | 17.1 |
| layer | Stock | 37.1 | 43.8 | 15.5 |
| layer, light | Stock | 33.8 | 43.3 | 17.1 |
| layer, light | Smooth | 36.5 | 37.4 | 14.2 |
| layer, light | Fast (a trial with the same numbers) | 40.6 | 46.3 | not measured |

The quicker drawing of the traces, the quicker clearing and the measurements every 0.1 s came after this; with them: the table above.

### 0.15.0 against 0.14.0 (a real scope, 2026-12-21)

DSO2D15, 408 MHz, over WiFi, CH1 and CH2 on, 4K, two measurements for each channel, the theme Amber Phosphor with its glow. Only `nograb.so` was
exchanged. "Before" is the state of the day before: with the receiver, but with 0.14.0's way to draw. `/tmp/dsomod-pace.stats`, one round of 5 s for each number,
the two versions one after the other at the same input. **Display → Refresh = Stock**, so nothing holds the frames back:

| Scene | Before: captures/s, CPU time for each | 0.15.0 |
|---|---|---|
| nothing at the inputs (coupling GND), 10 ns/div | 20.6, 42.6 ms | 33.1, 27.0 ms |
| the same, 1 µs/div | 15.9, 56.6 ms | 21.2, 34.8 ms |
| the same, 200 µs/div | 15.5, 57.8 ms | 19.9, 35.8 ms |
| a sine of about 100 MHz on both, 2 ns/div, 2 V/div | 17.7, 45.9 ms | 25.1, 35.8 ms |
| the same, 10 ns/div, 0.5 V/div (three times as high as the screen) | 11.7, 75.9 ms | 13.5, 66.4 ms |
| the same, 200 µs/div, 2 V/div (two wide bands) | 15.1, 60.3 ms | 20.4, 45.1 ms |
| the same, 1 µs/div, 0.5 V/div (the whole area is under the traces) | 4.9, 188.8 ms | 14.8, 62.9 ms |

The three choices of Refresh with 0.15.0, the sine on both channels, 2 V/div:

| Refresh | 2 ns/div: captures/s, share of the CPU | 1 µs/div |
|---|---|---|
| Stock | 25.5, 93 % | 16.7, 92 % |
| Smooth | 20.5, 78 % | 13.4, 79 % |
| Economy | 8.8, 40 % | 6.6, 48 % |

dsomod's traces alone, one channel, made-up samples, the same pixels before and after:

| Trace | Before | 0.15.0 |
|---|---|---|
| a sine, 3 periods on the screen | 12.0 ms | 11.1 ms |
| a sine, 40 periods | 76.5 ms | 37.5 ms |
| a sine, 400 periods | 161.7 ms | 41.4 ms |
| noise, 8 steps of the converter high | 11.4 ms | 10.3 ms |
| a square wave, 5 periods | 18.5 ms | 12.7 ms |
| a flat line | 7.3 ms | 7.8 ms |

What was done is in [PERFORMANCE.md](PERFORMANCE.md#what-phoenix-wasted). The stock look (Renderer = Stock) was not measured on the real scope.

### Spectrum analyzer (2026-12-20)

A DSO2D15 with 0.14.0, over WiFi, the signal 100 MHz on CH1. Spectra a second, counted over 8 s with `dsomod spectrum status`: the table in
[SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md#what-a-spectrum-costs).

`dsomod spectrum bench` there, with phoenix running beside it: an FFT with window and power of 1 024 points 4.1 ms, 4 096 points 18 ms, 16 384 points 109 ms, 65 536 points 556 ms; one 770 × 400 screen 99 ms. The emulator needs a
quarter to a twelfth of that for the FFTs and half of it for the screen: **for calculations it is much faster than the scope**, and says nothing about how long they take there.

## Is dsomod slower than Hantek's firmware? (emulator, 2026-12-12)

With its default settings, no: the same captures per second and the same CPU time per
capture as Hantek's own firmware. The themes drawn by dsomod's renderer cost more CPU time.
Work on the renderer the same day took most of that away.

How it was measured: `emu/suniv/tools/perf.py` with instruction-counted time and SPI
transfers that take their time ([below](#how-the-comparison-is-measured)). Nothing of
dsomod is needed in the guest, so Hantek's firmware is measured with the same tool. Model
DSO2D15, CH1 and CH2 on, 200 µs/div, a 1 kHz test signal.

* *Captures*: records phoenix read from the FPGA per second, two rounds of 20 s.
* *CPU per capture*: phoenix's CPU time divided by the captures.
* *Key*: from the press of Utility, Acquire, Display or Save to the first change in the
  menu's area of the LCD, median of 24.
* *time/div*: from the knob's step to the first change in the top bar, median of 8, two rounds.

| Firmware | Captures/s | CPU per capture | phoenix's CPU | CPU idle | Key | time/div |
|---|---|---|---|---|---|---|
| Hantek 2025-04-18 | 31.3 / 30.2 | 16.5 / 16.4 ms | 50 to 52 % | 40 % | 28 ms | 123 / 117 ms |
| dsomod, defaults, Hantek's kernel | 30.8 / 30.5 | 16.5 / 16.6 ms | 50 to 51 % | 39 % | 27 ms | 121 / 104 ms |
| Ocean Blue, Renderer Stock | 37.2 / 37.3 | 23.9 ms | 89 % | 0 | 63 ms | 97 / 115 ms |
| Ocean Blue, Renderer dsomod, before this day's work | 25.9 / 26.0 | 35.3 ms | 91 to 92 % | 0 | 72 ms | (not comparable) |
| Ocean Blue, Renderer dsomod, now | 29.5 / 29.3 | 20.7 / 20.6 ms | 60 to 61 % | 29 to 30 % | 46 ms | 117 / 123 ms |

With all 32 measurements on the screen, phoenix takes the whole CPU in every firmware:

| Firmware | Captures/s | CPU per capture |
|---|---|---|
| Hantek 2025-04-18 | 16.9 | 54.8 ms |
| dsomod, defaults, Hantek's kernel | 16.8 | 54.8 ms |
| Ocean Blue, Renderer Stock | 14.3 | 64.7 ms |
| Ocean Blue, Renderer dsomod, before | 10.7 | 88.0 ms |
| Ocean Blue, Renderer dsomod, now | 13.1 | 71.1 ms |

Captures per second are not a score by themselves: phoenix paces itself when it has time
left, and Ocean Blue with Renderer Stock takes more captures but leaves no CPU time.

Start and memory:

| Firmware | Power-on to 10 captures | MemAvailable | phoenix's VmRSS | Processes |
|---|---|---|---|---|
| Hantek 2021 | 6.1 s | | | |
| Hantek 2025-04-18 | 6.2 to 6.8 s | 36.5 MB | 14.6 MB | 28 |
| dsomod, defaults, Hantek's kernel | 6.9 to 7.2 s | 35.0 to 35.3 MB | 15.0 MB | 34 to 35 |
| dsomod with the optional network kernel | 10.1 to 12.3 s | | | |
| dsomod, Ocean Blue | | 33.4 MB | 17.0 MB | |

The network kernel starts about 3 s later: that time passes before Linux's own clock
starts. The kernel is XZ-compressed to fit U-Boot's 3 MiB limit, and unpacking it is the
likely reason (inferred). dsomod's own processes use about 0.3 % of the CPU while nobody
is connected.

Extra work at the same time (DSO2C10, defaults, network kernel, test signal moving between 900 and
1100 Hz). phoenix keeps its pace; the work takes idle time:

| | Captures/s | CPU per capture | CPU idle | The work itself |
|---|---|---|---|---|
| nobody connected | 30.2 | 16.3 ms | 40 % | |
| the web page's Live screen open, before this day's work | 32.4 | 15.8 ms | 2 % | dsomod 37 % of the CPU, 4.6 pictures a second |
| the web page's Live screen open, now | 28.1 / 29.1 | 16.2 ms | 18 to 20 % | dsomod 24 % of the CPU, 8.1 pictures a second |
| spectrum analyzer on (CH1, spectrum view) | 31.1 / 32.1 | 16.7 / 16.6 ms | 15 to 17 % | dsomod 21 % of the CPU |

### What was slow in the renderer

A profile of Ocean Blue before the work (5000 samples of the program counter): 51 % of the
CPU's time was in nograb.so, 19 % in libanolis. What changed
([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md#faster-traces-and-pictures-2026-12-12)):

* libanolis no longer draws every trace a second time where nobody sees it;
* the traces' spans are worked out in 32-bit arithmetic, with one division per line
  instead of several per pixel column;
* a colour that was just mixed or recoloured is not worked out again for the next pixel;
* the web page's screen encoder takes whole runs of equal pixels at once.

### 0.12.0 against 0.11.0 (emulator, 2026-12-14)

The same tool and the same emulator settings as above, theme Ocean Blue with dsomod's
renderer, CH1 and CH2 on, 200 µs/div, the network on over USB (so the network badge is in
the top bar: each of its changes repainted the whole screen). Both versions ran on the same
installed system, one after the other; only `dsomod` and `nograb.so` were exchanged. Math was
off.

With two measurements on the screen (PKPK and FREQ), a still signal:

| | 0.11.0 | 0.12.0 (Refresh = Smooth) |
|---|---|---|
| Captures/s, three rounds | 18.6 / 18.6 / 18.7 | 30.2 / 30.2 / 30.2 |
| phoenix's CPU time per capture | 49.7 / 49.7 / 49.4 ms | 21.7 / 22.2 / 22.1 ms |
| CPU idle | 0 | 29 % |
| A paint of the window | 44 ms | 5 ms |
| Menu key to the first change on the screen, median of 24 | 43 ms | 31 ms |
| time/div step to the new value in the top bar | 286 ms (218 to 388, n = 8) | 101 ms (78 to 115, n = 16) |

How much is gained depends on the measurements shown. The same scene with a noisy signal (so
that no two captures are the same), with and without them:

| | 0.11.0 | 0.12.0 |
|---|---|---|
| Two measurements shown: captures/s, CPU time for each, CPU idle | 18.2, 51 ms, 0 | 30.1, 23 ms, 26 % |
| None shown: the same | 29 to 35, 20 to 22 ms, 20 to 25 % | 30, 18 ms, 42 % |

So two boxes of text cost 0.11.0 about 29 ms a capture, and 5 ms now. Probably most of it
was clearing their small pictures pixel by pixel (inferred; not measured apart). Without
measurements the old version was quick enough already; what is left there is less work and
more even frames.

The spectrum analyzer on CH1, the noisy signal, no measurements shown; pictures it finished
in 20 s, two rounds each:

| | 0.11.0 | 0.12.0 |
|---|---|---|
| Spectrum | 38 / 48 | 285 / 285 |
| Waterfall | 15 / 13 | 213 / 213 |
| phoenix's share of the CPU meanwhile | 65 to 70 % | 20 % |
| Twenty SCPI questions, one after the other | 20.5 s | 0.38 s |

The questions were timed within 0.12.0, before and after its last change to them, not
with 0.11.0 itself; that part of the code was the same there. The analyzer takes all the CPU
time it can get in both versions (98 % busy now).

Smooth stopped at 30 captures a second on purpose until 0.14.0
([PERFORMANCE.md](PERFORMANCE.md#even-frames)); the idle time is there for the web page, the
Logger and the knobs. What made the difference is in
[PERFORMANCE.md](PERFORMANCE.md#what-phoenix-wasted). Not measured on a real scope yet.

### 0.15.0 against 0.14.0 (emulator, 2026-12-21)

The emulator at its own speed (without the settings below), CH1 and CH2 on, 4K, Refresh = Smooth,
no measurements. Only `nograb.so` was exchanged, the state before the change against the one after
it; `/tmp/dsomod-pace.stats`, one round of 5 s each. The first column of numbers is the commit before, which
has everything else of 0.15.0.

| Scene | Before: captures/s, CPU time for each | After |
|---|---|---|
| 200 µs/div, a square wave, dsomod's renderer (Amber Phosphor) | 28.9, 26.3 ms | 38.4, 20.0 ms |
| 10 ns/div, the same look | 29.8, 17.6 ms | 56.8, 11.4 ms |
| 200 µs/div, stock look | 28.3, 27.4 ms | 41.5, 18.2 ms |
| 50 µs/div, stock look, a band of noise over the whole height | 14.5, 54.7 ms | 40.3, 19.0 ms |
| 200 µs/div, stock look, no trigger (Auto) | 7.6; phoenix takes 78 % of the CPU | 8.1; 30 % |

What was done is in [PERFORMANCE.md](PERFORMANCE.md#what-phoenix-wasted). The emulator models neither
the caches nor the wait for the SPI port; [a real scope](#0150-against-0140-a-real-scope-2026-12-21) gives other numbers.

### How the comparison is measured

```
QEMU_EXTRA='-icount shift=2 -global allwinner-sun6i-spi.timed=on' \
    INSTANCE=n suniv/run.sh --headless
perf.py boot; perf.py reset; perf.py run; perf.py keys; perf.py knob    # in the container
```

* `-icount shift=2`: every ARM instruction takes 4 ns of the guest's time, whatever the PC
  does. The kernel's delay loop then gives 249 BogoMIPS; about 204 is expected of a
  408 MHz ARM926 (arithmetic, not read from a scope). The emulated CPU is about 1.2
  times too fast for that loop.
* `timed=on`: each SPI byte takes 8 clocks of the rate the driver set (50 MHz for
  phoenix), so reading a record takes as long as the bus needs.
* Not modelled: the caches, the DRAM's speed, and the share of it that the LCD's refresh
  takes. On a scope, work that moves much memory (the themes, the web page's screen) will
  probably cost more than these tables say.
* A guest that was stopped three times within its first 45 s starts in dsomod's safe mode,
  without nograb.so: let it run before stopping it, and check `/tmp/dsomod-safeboot`.

On a real scope the same questions need `dsomod bench` (dsomod only) and a stopwatch or a
camera for Hantek's firmware; see
[HARDWARE_TEST_PLAN.md](HARDWARE_TEST_PLAN.md#17-the-display-themes-renderer-and-record-bar).

## Emulator (suniv, QEMU), single measurements

The rows below were measured without instruction-counted time: the guest then runs as fast
as the PC allows, and its CPU looks 100 % busy all the time. They show sizes and rough
shares, not speed.

| What | Result | How |
|---|---|---|
| `dsomod native network 1` | 0.70 s | `time` in the guest console, network already set up (2026-12-07) |
| Web screen frame, compressed | 8 to 17 KB per frame | sizes of `/api/screen` answers while traces were moving (2026-12-06) |
| Logic analyzer, real Saleae Logic clone passed through (`HOSTUSB`) | 200 kHz completed; 500 kHz, 1 MHz, 2 MHz stopped (FIFO) | `dsomod la capture -n 1M` in the guest (2026-12-08). QEMU's usb-host path, not the scope |
| phoenix's window paints, Renderer Stock vs dsomod | 15 to 27 ms vs 28 to 31 ms on average; about 4 paints a second with both | `dsomod bench 30`, 3 rounds, theme Ocean Blue, CH1 and CH2 on (2026-12-10/11). The guest's CPU was always 100 % busy |
| phoenix's CPU time, Renderer Stock vs dsomod | user 16.6 to 18.3 % vs 20.2 to 21.4 %; all of phoenix 78 to 80 % vs 79 to 81 % | the same runs. Most of phoenix's time is system time (58 to 62 %), the emulated hardware |
| phoenix's memory after a fresh start: no nograb.so / nograb.so with Stock / with dsomod | VmRSS 14 644 / 16 332 / 16 524 KB; VmData 39 140 / 48 348 / 48 692 KB; nograb.so's mappings 236 KB resident | `dsomod bench now 20` 30 s after `dsomod phoenix-restart`; no nograb.so through `/tmp/dsomod-safeboot` (2026-12-10) |
| Spectrum analyzer's job, CH1, 4K record | 22.4 % of the CPU, VmRSS 3 028 KB; phoenix's VmRSS +1 380 KB, its paints 34.7 → 44.4 ms | `dsomod bench spectrum 20` with the SPECTRUM feature turned on for the run (2026-12-10) |
| Spectrum analyzer's FFT (BH4 window + power) | 1 024 points 0.34 ms, 4 096 points 4.4 ms, 16 384 points 21 ms, 65 536 points 113 ms; one 770 × 400 screen 55 ms | `dsomod spectrum bench` (2026-12-10) |
| Logic analyzer, highest rate the guest kept up with | 500 kHz in 2 of 2 runs; 1 MHz in 1 of 3; 2 MHz never | `FX2LA=realtime`, `dsomod la capture -n 1M`, analyzer alone on the port (2026-12-08). Says nothing about the real scope's USB host |

## dsomod bench

A shell command (USB console or SSH; it takes about a minute, so it is not a menu item).
It reads `/proc` and the files nograb.so writes every 5 s, and prints one line of
`KEY=VALUE` per run. The same command gives the emulator's numbers above and the real
scope's ([HARDWARE_TEST_PLAN.md](HARDWARE_TEST_PLAN.md#17-the-display-themes-renderer-and-record-bar)).

```
dsomod bench [SECONDS]            Display > Renderer Stock, then dsomod, SECONDS each
                                  (10 to 600, default 20), then the setting as it was
dsomod bench now [SECONDS]        as it is, nothing switched
dsomod bench spectrum [SECONDS]   the spectrum analyzer off, then on (CH1), then off
                                  (needs the SPECTRUM feature; left alone if it already runs)
```

Each run waits 7 s after a switch, so the repaint and a fresh 5 s stats window are over.
Ctrl-C stops it and puts the renderer or the spectrum analyzer back.

| Key | Meaning |
|---|---|
| `phoenix_cpu`, `user`, `sys` | phoenix's share of all CPU time in the run, % |
| `busy` | the whole CPU, % (100: everything that runs shares a saturated CPU) |
| `rss_kb`, `hwm_kb`, `data_kb` | phoenix's VmRSS, VmHWM (peak), VmData |
| `shim_kb`, `heap_kb` | resident KB of the nograb.so mappings and of the heap (`/proc/PID/smaps`) |
| `paints_5s`, `paint_avg_us`, `paint_max_us` | `/tmp/dsomod-ui.stats`: phoenix's window paints in the last 5 s, with dsomod's hooks inside them |
| `trace_fps`, `stock_avg_us`, `engine_avg_us` | `/tmp/dsomod-wave.stats` (Renderer dsomod only) |
| `fx_avg_us` | `/tmp/dsomod-theme.stats`: the trace effects with Renderer Stock |
| `job_cpu`, `job_rss_kb`, `job_hwm_kb` | the spectrum analyzer's job (`dsomod spectrum run`) |

`-` is a value that was not there: a stats file not written during the run (no nograb.so,
or a renderer that does not write it), or no spectrum job.

A renderer switch does not give memory back. For memory, start phoenix fresh with each
setting: `dsomod theme engine stock; dsomod phoenix-restart`, wait 30 s, then
`dsomod bench now`; the same with `dsomod`. For phoenix without nograb.so at all, create
`/tmp/dsomod-safeboot` before the restart (phoenix starts without it, as in safe mode) and
remove it afterwards.

`dsomod spectrum bench [N ...]` times the spectrum analyzer's FFT and its screen alone.

## How to add a result

* Say what was measured, on what (scope model, or emulator and host), the dsomod version,
  the date and the exact command.
* Keep real-scope and emulator results in separate tables.
* Give the raw numbers, not just a verdict.
