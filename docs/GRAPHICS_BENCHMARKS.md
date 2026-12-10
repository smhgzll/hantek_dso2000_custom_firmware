# Costs of dsomod's graphics engine

**Measured in the QEMU emulator only.** The emulator runs the scope's ARM code under
QEMU's TCG on a PC. Its timings show where the time goes and how the parts compare with
each other. They do not show how fast a real scope is. Real-scope numbers go in the
table at the end once they are measured ([BENCHMARKS.md](BENCHMARKS.md)).

## What is measured

nograb.so writes these files while phoenix runs ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)):

| File | Key | Meaning |
|---|---|---|
| `/tmp/dsomod-wave.stats` (every 5 s, Renderer dsomod only) | `frames`, `fps` | wave area frames drawn in the last 5 s, per second |
| | `stock_avg_us`, `stock_max_us` | libanolis drawing the traces into the scratch frame: the stock renderer's cost |
| | `engine_avg_us`, `engine_max_us` | dsomod drawing the same samples on the real frame |
| | `fallback_frames`, `last_fallback` | frames left to libanolis, and why |
| `/tmp/dsomod-ui.stats` (every 5 s, both renderers) | `paints`, `paint_avg_us`, `paint_max_us` | phoenix's paints of its windows (the outermost `anolis_widget_paint`, without the copy to the LCD), with dsomod's cards, badges and traces inside them |
| `/tmp/dsomod-theme.stats` | `restyle_us` | redrawing the wave area's background (grid, gradient) after a theme or grid change |
| | `repaints` | whole-screen invalidates the last Display > Renderer change needed before a fresh picture reached the LCD (50: it never did; [UI_ARCHITECTURE.md](UI_ARCHITECTURE.md#status-bar-layout-and-the-record-bar)) |
| | `fx_avg_us`, `fx_max_us` | the trace effects in the stock renderer (Wave Look with Renderer Stock) |

With Renderer dsomod a frame costs `stock_avg_us` + `engine_avg_us`. libanolis still
draws into the scratch frame, so its bookkeeping stays as it was. The extra cost of
dsomod's look is `engine_avg_us`.

The cards, bars, badges and text (pui.c, ptext.c) are drawn only when phoenix repaints
a widget, not every frame. Their cost is part of phoenix's own repaint, which
`/tmp/dsomod-ui.stats` times. `dsomod bench` reads all three files and phoenix's CPU
time and memory with each renderer ([BENCHMARKS.md](BENCHMARKS.md#dsomod-bench)).

## Emulator results

dsomod 0.9.0 (development), suniv emulator, traces from the emulator's FPGA model.

| Date | Setting | fps | stock avg / max | engine avg / max | Notes |
|---|---|---|---|---|---|
| 2026-12-08 | Candy Scope, Wave Look glow, Effects Balanced, FFT and cursors on | 9.9 | 9.3 / 57.4 ms | 13.6 / 50.0 ms | `/tmp/dsomod-wave.stats`, one 5 s window, guest load average 3.3 |
| 2026-12-08 | Neon Lab and Candy Scope, glow, Balanced, several 5 s windows | about 12 | 7 to 10 ms average | 8 to 13 ms average, up to about 60 ms | read while testing the renderer |
| 2026-12-08 | Candy Scope background redraw (`restyle_us`) | | | 125 ms | once per theme or grid change, not per frame |
| 2026-12-10/11 | Ocean Blue, Renderer dsomod, `dsomod bench 30`, 3 rounds | 6.5 to 6.9 | 3.8 to 5.7 ms | 7.4 to 17.7 ms | the guest's CPU 100 % busy |

Whole paints and phoenix's CPU and memory, from `dsomod bench` (same runs; memory after a
fresh start, see [BENCHMARKS.md](BENCHMARKS.md#emulator-suniv-qemu)):

| | Renderer Stock | Renderer dsomod |
|---|---|---|
| Paints | about 4 a second | about 4 a second |
| Paint, average | 15 to 27 ms | 28 to 31 ms |
| Paint, worst in 5 s | 35 to 60 ms | 49 to 67 ms |
| phoenix's user time | 16.6 to 18.3 % | 20.2 to 21.4 % |
| phoenix's VmRSS | 16 332 KB (14 644 KB without nograb.so) | 16 524 KB |

What this suggests (to be confirmed on a scope):

- A whole paint with Renderer dsomod takes up to about twice as long as with Stock
  (cards, badges, anti-aliased text and traces inside it), and phoenix's user time rises
  by 3 to 4 points of the CPU. nograb.so adds about 1.7 MB to phoenix's resident memory;
  Renderer dsomod about 0.2 MB more.
- In the emulator, dsomod's anti-aliased traces with glow cost about as much as
  libanolis's own trace drawing, or up to 1.5 times as much. A frame then takes about
  twice the stock trace time.
- The worst frames come from both renderers alike. They follow the guest's load (FFT,
  web server, scheduling), not the trace drawing.
- **Effects Fast** (`dsomod theme perf performance`) halves the sub-columns per pixel
  (2 instead of 4) and draws fewer glow rings. Use it if a scope's frame rate drops.

## Rounded boxes

`pdraw.c` draws the cards, badges and pills. `pd_rrect` and `pd_rrect_line` compute
coverage only for the pixels near a corner; the rest of a box is filled as spans, with the
colour's share worked out once per span. `make test-gfx` (in `workspace/custom_fw`, needs
`cc`) compares them with the plain per-pixel versions they replaced: 200,000 random boxes
(radius −2 to 33, clipped, partly off the picture, alpha 0 to 256, on opaque, transparent
and mixed backgrounds) must give the same pixels. It then times a 200 × 38 card,
radius 8, fill and outline, on an opaque picture.

| Date | Where | Plain | Fast path | Ratio |
|---|---|---|---|---|
| 2026-12-10 | PC (x86-64), `cc -O2` | 91.4 µs | 31.9 µs | 2.9 |
| 2026-12-10 | `qemu-arm-static -cpu arm926`, static build with `arm-linux-gnueabi-gcc -O2 -march=armv5te` (the `dsomod-env` image) | 649.0 µs | 154.0 µs | 4.2 |

Both runs found 0 differences. `qemu-arm` times are not a scope's times; the ratio is the
useful part. In the emulator (theme Ocean Blue, Renderer Theme), the status bar's pill and
badges and the channel cards were the same with both versions, pixel for pixel.

## How the engine keeps its costs down

- Integer and fixed-point arithmetic only (Q4, Q8, Q16, 64-bit products for slopes): the
  scope's ARM926EJ-S (ARMv5TEJ) has no FPU.
- Traces: per-column spans when there are more samples than pixels (min to max), so the
  cost follows the plot's width, not the record length.
- Persistence: decays only when new data arrives (the samples' hash changes); a stopped
  scope costs nothing.
- Glyphs: 4-bit coverage in tables, blended with 5-bit alpha into RGB565 (spread
  fields, one multiply per pixel) or 8-bit alpha into the 32-bit window.
- Cards and badges: drawn on repaint only. A window is invalidated as a whole once,
  after a Renderer change. Coverage maths only at the corners of a rounded box; the rest
  are spans ([Rounded boxes](#rounded-boxes)).

## On a real scope (to do)

Nothing has been measured on a scope yet. To measure (shell over SSH or the USB console):

0. `dsomod bench` with CH1 and CH2 on and a moving signal: one line per renderer with
   phoenix's CPU time, memory and paint times. Then the steps below for the details.
1. Display > Renderer = dsomod, a theme with Wave Look glow, CH1 and CH2 on, a moving
   signal.
2. `cat /tmp/dsomod-wave.stats` three times, 5 s apart. Write down fps and the four
   times.
3. Repeat with Effects = Fast and Effects = Quality, and with Wave Look classic.
4. Display > Renderer = Stock. Compare how smooth the screen looks, and phoenix's CPU
   time: `top -b -n 2 -d 5 | grep phoenix` (second sample), with dsomod and
   with Stock.
5. Add a row below: scope model, dsomod version, date, settings, results.

| Date | Scope | Version | Setting | fps | stock avg / max | engine avg / max | phoenix CPU |
|---|---|---|---|---|---|---|---|
| | | | | | | | |
