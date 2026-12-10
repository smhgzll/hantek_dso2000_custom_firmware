# Benchmarks

**No benchmarks have been run on a real scope yet.** This page holds measured numbers
only. Each one says where it was measured and how. Emulator figures say nothing about
the speed of a real scope: the suniv emulator runs the ARM code under QEMU's TCG, on a PC,
at a different speed.

## Real scope

Nothing measured yet. Planned:

* boot time to the first trace;
* phoenix's free RAM and CPU load at idle and with the network on;
* web screen frames per second over WiFi;
* SCPI queries per second, network vs. USB;
* the time each native menu command takes.

## Emulator (suniv, QEMU)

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
`KEY=VALUE` per run. The same command gives the emulator's numbers below and the real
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
