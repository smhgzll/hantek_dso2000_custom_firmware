# Graphics engine research

This page helps choose the graphics stack for dsomod's native graphics engine replacement.
It compares graphics and font libraries with the renderer dsomod already has
(`pwave.c`, `ptext.c`, `pdraw.c`, `pui.c`, `ptheme.c` in
[`workspace/custom_fw/src/dsomod/`](../workspace/custom_fw/src/dsomod/)), and with how
dsomod reaches the screen today ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md),
[NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md)).

It is research only: nothing in the firmware was changed for it. The facts were checked on
2026-12-08. The timings are **QEMU user-mode timings on a PC, not scope timings** (see
[Benchmark](#benchmark-qemu-user-mode)).

## Summary and recommendation

**Use a hybrid.** No single library is better than dsomod's own renderer for everything, and
none of the general-purpose ones fits phoenix's process well.

| Part of the screen | Recommendation |
|---|---|
| Traces (wave area, RGB565) | **Keep `pwave.c`.** It drew an 800-point, 2-pixel trace 9 times faster than LVGL in the same test, with sub-pixel precision that LVGL's software line renderer does not have. |
| Text inside phoenix | **Keep `ptext.c` and the build-time atlases** (`scripts/mkfont.py`). It drew a 28-character string faster than LVGL. If other scripts (for example Chinese) are wanted later, rasterize them at run time with the FreeType that phoenix already loads (`libfreetype.so.6.13.0`, FreeType 2.7.1) into a glyph cache in the same 4-bit format. Don't bundle a second font rasterizer. |
| Cards, badges, readouts inside phoenix (`pui.c`) | **Keep `pdraw.c`.** `pd_rrect` and `pd_rrect_line` now have a fast path for the inner spans: the same pixels, 2.9 times faster on a PC and 4.2 times in `qemu-arm` with an ARM926 CPU ([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md#rounded-boxes)). LVGL had drawn the same card 3.6 times faster than the old path, which showed what was possible. It is not a reason to put about 215 KB of LVGL into phoenix's process. |
| dsomod's own full screens (separate processes: the dsomod menu `ui.c`, the logic analyzer `la_ui.c`, future full-screen tools) | **Try LVGL 9.6 on one screen.** MIT licence, no floating point with `LV_USE_FLOAT=0`, RGB565 and ARGB8888, framebuffer and evdev drivers, dirty areas, widgets, keypad navigation, themes. These screens use an 8 × 16 bitmap font and full-frame copies today. |
| Not recommended | AGG, Cairo, Pixman, Blend2D, ThorVG, PlutoVG, NanoVG, SDL2_gfx (floating point on a CPU without an FPU, C++ or OpenGL, large, or premultiplied pixels); U8g2 (1-bit displays only); stb_truetype on the scope (10 times slower than FreeType here); OpenOSC's code (GPL-3.0: ideas only). |

Why a hybrid:

* The trace is the expensive, per-frame part, and it is where dsomod's code is strongest. In
  QEMU, `pwave.c` drew the test trace in 0.99 ms (1.46 ms with glow). LVGL took 9.2 ms
  (13.5 ms with round caps), drew whole-pixel endpoints only, and drew each segment
  separately, so the anti-aliased edges overlap at the joins.
* The cards and badges are drawn only when phoenix repaints a widget, not every frame. Their
  speed matters less, and a 3 KB `pdraw.c` can be made faster without a library.
* LVGL's strengths (widget tree, layouts, invalidation, input groups, themes) matter where
  dsomod owns the whole screen, not where it restyles phoenix's widgets one call at a time.
* Every candidate that draws general vector paths uses `float` or `double` for geometry. The
  ARM926EJ-S has no FPU, so each such operation is a library call
  ([Constraints](#constraints)).

## Constraints

### Hardware

| What | Value | Where from |
|---|---|---|
| SoC | Allwinner F1C100s/F1C200s ("suniv"): ARM926EJ-S, ARMv5TE(J), **no FPU** (soft-float: every `float`/`double` operation is a call into libgcc), no hardware integer divide | project notes, [emulator.md](emulator.md) |
| CPU clock | 408 MHz stock (overclock up to 648 MHz is considered safe) | [README](../README.md) |
| RAM | 64 MiB in the emulator model of the F1C200s; DDR clock 156 MHz stock | [emulator.md](emulator.md), [README](../README.md) |
| Free RAM while phoenix runs | **not measured yet** ([BENCHMARKS.md](BENCHMARKS.md) lists it as planned) | |
| Display | 800 × 480 RGB565, `/dev/fb0` through `sun4i-drm`'s fbdev emulation | kernel config `hantek.config` (`CONFIG_DRM_SUN4I=y`, `CONFIG_DRM_FBDEV_EMULATION=y`) |
| Framebuffer pages | one: `CONFIG_DRM_FBDEV_OVERALLOC=100` gives no second page to pan to | same |
| Display engine | 4 hardware layers in the backend (1 primary + 3 overlay DRM planes); at most 1 layer with alpha | `sun4i_backend.h` (`SUN4I_BACKEND_NUM_LAYERS 4`), `sun4i_backend.c` (`num_alpha_planes_max = 1`) in Hantek's kernel source |

### Software

* glibc 2.23. `nograb.so` must not use a glibc symbol newer than 2.23, must not call `dlsym`,
  and is built `-march=armv5te -marm -mfloat-abi=soft -fPIC`
  ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md)).
* The hooks run on phoenix's UI thread. Time spent there delays phoenix.
* phoenix and libanolis already load these shared libraries (`readelf -d` of the 20250418
  files): `libstdc++.so.6`, `libfreetype.so.6`, `libpng16.so.16`, `libz.so.1`,
  `libexpat.so.1`, `libsqlite3.so.0`, `libdbus-1`, `libsigc-2.0`, `libgooglepinyin`. The
  rootfs dumps hold `libfreetype.so.6.13.0`, which is FreeType 2.7.1. libanolis exports
  `anolis_font_freetype_create`. No `.ttf` files were found in the rootfs dumps.

### Pixel paths dsomod draws into

| Surface | Format | Who draws it |
|---|---|---|
| The window picture (800 × 480) | 32-bit `0xAARRGGBB`, the framebuffer's channel order (`phook_fb()` converts panel colours to it), **straight (not premultiplied) alpha** | libanolis widgets; `pui.c`, `ptext.c` through `anolis_canvas_draw_picture`, `anolis_canvas_draw_rect`, `anolis_canvas_draw_string_ex` hooks. libanolis converts it to RGB565 with `anolis_picture_copy_to_data_rgb565` |
| The wave area frame (`plot + 0xac`) | RGB565 | libanolis's `anolis_wave_plot_waves`; `pwave.c` (traces), `povl.c` (overlay), `ptheme.c` (background, effects), `ptext.c` (FFT labels) |
| The plot canvas (`plot + 0xb4`) | 8 bits per pixel | libanolis; does not reach the screen |

A library that only works with premultiplied ARGB32 (Pixman, Cairo, ThorVG by default,
PlutoVG) needs a conversion for the window picture's transparent panels. LVGL's
`ARGB8888` is straight alpha with the same byte order, and AGG has "plain" (straight) pixel
formats.

### Licence

The repository's `LICENSE` is the GPL-2.0 text and the README says "GPL-2.0". dsomod's own
code is **GPL-2.0-or-later**; the kernel patches are GPL-2.0 (only), like Linux.

* Code under GPL-2.0, GPL-2.0-or-later, LGPL-2.1, MIT, BSD, zlib, ISC or public domain can be
  used.
* **GPL-3.0-only code cannot go into GPL-2.0-only code.** dsomod's own files are "or later",
  so mixing GPL-3.0 code into `nograb.so` or `dsomod` would be possible only by distributing
  those binaries under GPL-3.0. That changes the project's stated licence, so this page
  treats GPL-3.0 code (OpenOSC, OpenHantek6022, Scopy, Slint's GPL option) as **ideas only**.
* Apache-2.0 is compatible with GPL-3.0 but not with GPL-2.0, so it is treated the same way.
* The FreeType Licence (FTL) has an advertising clause. FreeType's own `LICENSE.TXT` says it
  is "compatible to the GNU General Public License version 3, but not version 2". FreeType
  itself is also offered under GPL-2.0-or-later, so dsomod would use that option. Code that
  was copied out of FreeType and carries **only** the FTL header (ThorVG's `tvgSwRle.cpp`,
  PlutoVG's `plutovg-ft-*.c`) does not have that option as shipped.
* Fonts: Inter and JetBrains Mono (already used), Montserrat (LVGL's built-in fonts),
  Liberation Sans and Noto are all SIL OFL 1.1, which allows bundling them with software.

This is a technical reading of the licence texts, not legal advice.

## What dsomod has now

| File | What it does | Size (ARMv5TE, `-O2 -marm -fPIC`) | Floating point |
|---|---|---|---|
| `pwave.c` | Traces: for each 1/4 (or 1/2) pixel sub-column, the span of the line between samples (y in 1/256 pixel), widened by a round brush of any width (0.5–4 px), turned into exact pixel coverage; glow halo; per-channel 8-bit hit map for phosphor/persistence with decay and colour lookup tables; disc dots. Draws into a scratch frame with libanolis first and keeps libanolis's own mapping. | 13.0 KB code, 80 KB static arrays; a 1-byte-per-pixel hit map per channel while persistence or the phosphor look is on (320 KB per channel for an 800 × 400 plot) | `double` only once per segment of samples (mapping), none per pixel |
| `ptext.c` | Text: replaces `anolis_canvas_draw_string_ex` and `anolis_canvas_get_extent` for phoenix's default fonts; 4-bit anti-aliased glyphs, Latin plus about 20 scope symbols; draws into 32-bit pictures or the RGB565 frame; falls back to libanolis for other characters | 64.3 KB, of which 57.6 KB is glyph data for 7 faces (`dfonts.h`) | none |
| `pdraw.c` | Anti-aliased rounded rectangles (fill with vertical gradient, 1-pixel outline) and polylines on 32-bit pictures, straight-alpha blending | 3.4 KB | none |
| `pui.c` | The presentation layer: channel and generator cards, status bar, state badges, measurement and cursor readouts, drawn in place of phoenix's pictures when phoenix repaints | (not measured separately) | none |
| `ptheme.c` | Themes: colours, the skin XML, pictures, the wave background and graticule, trace effects | (not measured separately) | none |
| `scripts/mkfont.py` | Build time: rasterizes Inter and JetBrains Mono with Pillow (FreeType) into `dfonts.h` | not on the scope | n/a |
| `fb.c`, `ui.c`, `la_ui.c` | dsomod's own screens (separate process, phoenix stopped): XRGB back buffer, 8 × 16 bitmap font, full-frame copy to `/dev/fb0` | | none |

What the benchmark showed about them:

* `pwave.c` is fast and precise for long traces. No candidate came close.
* `ptext.c` is fast. Its atlas costs 57.6 KB for seven faces of about 116 glyphs each.
* `pd_rrect` computed coverage and blended every pixel of the rectangle, also the inside.
  That made it about 3.6 times slower than LVGL for a 200 × 38 card. It now computes
  coverage only near the corners and fills the rest as spans (rows between the corners, the
  middle of the corner rows); `pd_rrect_line` touches only the pixels of its outline.
  `make test-gfx` checks that both give the same pixels as before
  ([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md#rounded-boxes)).
* `pd_poly` tests every segment for every pixel of the bounding box: fine for its icons (at
  most 25 points), unusable for long lines (4.2 s for 800 points in QEMU).
* The in-phoenix path needs no dirty-rectangle logic: phoenix decides what to repaint, and
  dsomod draws inside those repaints. The separate screens redraw and copy the whole frame.

## Comparison

### Licence, size, floating point

Sizes marked *measured* were compiled with the project's toolchain (Debian GCC 12.2
`arm-linux-gnueabi`, `-O2 -march=armv5te -marm -mfloat-abi=soft`). Others are estimates.

| Candidate | Version checked | Licence | In dsomod (GPL-2.0)? | Code size on ARMv5TE | RAM | Floating point |
|---|---|---|---|---|---|---|
| dsomod renderer | working tree, 2026-12-08 | GPL-2.0-or-later | yes (own) | *measured* 3.4 + 64.3 (57.6 font data) + 13.0 KB | 80 KB static + hit maps | none per pixel |
| LVGL | 9.6.0 (2026-09-16) | MIT; some optional bundled parts differ (see notes) | yes, with ThorVG and GIF off | *measured* 200 KB code + 15 KB rodata (software renderer, canvas, image, Montserrat 14, no widgets or themes) | *measured* 8.7 KB heap peak for these drawings; pool size is configurable | none with `LV_USE_FLOAT=0` (*measured*: no soft-float calls); with `=1` only conversions |
| OpenOSC | 0.23.20 (repository created 2026-11-13) | GPL-3.0 (no "or later" stated) | **no** (ideas only) | n/a (STM32H7 firmware) | n/a | n/a |
| Pixman | 0.46.4 | MIT | yes | *measured* 431 KB (generic C; the ARMv6 SIMD and NEON fast paths do not apply to ARMv5) | small | 16 of 32 objects call soft-float helpers (gradients, filters, transforms, float combiners, regions) |
| AGG 2.4 | 2.4 (2006) | AGG Public Licence or Modified BSD | yes; remove `gpc` (non-commercial only) | estimate: tens of KB, depends on the templates used | small | `double` everywhere in geometry (transforms, stroker, curves) |
| AGG 2.5 | 2.5 (2006) | GPL-2.0-or-later | yes | as 2.4 | small | as 2.4 |
| FreeType | 2.15.0; scope has 2.7.1 | FTL **or** GPL-2.0-or-later | yes, under its GPL option | *measured* 179 KB (TrueType + sfnt + smooth); 336 KB with autofit, psnames, cache. **0 KB extra** if dsomod uses the scope's copy | *measured* 16 KB heap (51 KB with autofit) for a face at 14 px | none (fixed point) |
| stb_truetype | 1.28 | public domain or MIT | yes | *measured* about 50 KB | *measured* 59 KB heap peak | yes, in the rasterizer (20 soft-float helpers) |
| stb_rect_pack | current | public domain or MIT | yes | a few KB | small | little |
| U8g2 | current | BSD-2-Clause code; fonts each under their own terms | code yes; check each font | tens of KB plus fonts | small | none |
| ThorVG | 1.1.4 | MIT; its software rasterizer file carries the FTL | not that file as shipped | estimate: hundreds of KB (C++) | larger | `float` everywhere |
| PlutoVG | 1.3.3 | MIT; `plutovg-ft-raster.c`, `-stroker.c`, `-math.c` carry the FTL | not those files as shipped | estimate: about 100 KB plus bundled stb | moderate | `float` everywhere |
| NanoVG | current | zlib | yes | needs an OpenGL back end | | `float` |
| Blend2D | current | zlib | yes | estimate: MBs (C++17); JIT only on x86 and 64-bit ARM | large | `double` geometry |
| Cairo | 1.18 | LGPL-2.1 or MPL-1.1 | yes (LGPL-2.1) | estimate: about 1 MB plus Pixman | large | `double` geometry |
| TinyVG | current | MIT | yes | a format; reference renderer in Zig | | `float` |
| mcufont | current | MIT | yes | a few KB decoder; encoder runs on the PC | small | none |
| SDL2_gfx | current | zlib | yes | needs SDL2 | | some `double` |

### Quality and fit

| Candidate | Anti-aliasing | Text | Dirty rectangles | Inside `nograb.so` at hook time | Separate screen | Maintenance | Verdict |
|---|---|---|---|---|---|---|---|
| dsomod renderer | exact coverage; traces at 1/256 px (y) and 1/4 px (x), any width | 4-bit atlases, matches phoenix's metrics | not needed (phoenix repaints) | it is there now | `fb.c` is basic | ours | **keep for traces and text** |
| LVGL 9.6 | good shapes; lines at whole-pixel endpoints and integer widths, segments drawn one by one | 1–8 bpp bitmap fonts, kerning, optional FreeType or TinyTTF | yes (invalidation, partial or direct rendering) | possible (canvas over libanolis's buffer); +215 KB | **best fit** (fbdev, evdev, widgets, groups) | very active; API moves between minor versions (9.6 moved the headers to `include/lvgl/`) | **pilot for dsomod's own screens** |
| OpenOSC | n/a | n/a | n/a | n/a | n/a | active | **ideas only** |
| Pixman | trapezoids and edges at 1/17 × 1/15 samples | none | regions | possible, but no stroker, no text, premultiplied | possible | stable | no |
| AGG 2.4/2.5 | excellent (exact-area scanline rasterizer, gamma) | needs FreeType | none | C++; avoid clashing with phoenix's `libstdc++` | possible | upstream stopped in 2006; community forks | no |
| FreeType | exact-area glyph rasterizer, hinting | it is the font engine | n/a | **already loaded in phoenix** | yes | very active | **only if runtime fonts are needed** |
| stb_truetype | good, no hinting | font rasterizer | n/a | possible | possible | stable | no on the scope |
| U8g2 | none (1-bit) | 1-bit fonts | page buffers | no | no | active | no |
| ThorVG, PlutoVG, Blend2D, Cairo | very good | yes | partial | float, size, C++ or premultiplied | heavy | active | no |
| NanoVG, SDL2_gfx | needs GPU / SDL | | | no | no | | no |
| mcufont | 4-bit, compressed | font format | n/a | as a format only | yes | quiet | maybe, if the atlases grow |

## Notes on each candidate

### dsomod's renderer

Covered above. The open work is not a library choice but:

* timings on the scope (`/tmp/dsomod-wave.stats` already records the engine's and
  libanolis's time per frame);
* a runtime glyph cache, if languages beyond the atlas are wanted;
* the documents that the new files already point to but that are not in the tree yet
  ([Open questions](#open-questions)).

### LVGL

* **What:** a widget library with its own software renderer. 9.6.0 was released on
  2026-09-16, MIT.
* **Measured:** about 200 KB of code and 15 KB of read-only data once linked with
  `--gc-sections`. This build has the software renderer for RGB565, XRGB8888, ARGB8888 and A8,
  the canvas and image objects, and Montserrat 14, without other widgets, themes or layouts.
  A full widget set would be larger (LVGL's README: "~200–300 kB flash" and "~100 kB RAM"
  for a typical UI). The heap peaked at 8.7 KB for the benchmark's drawings. LVGL's static
  data outside its memory pool is under 1 KB.
* **Floating point:** with `LV_USE_FLOAT=0`, the linked library calls no soft-float helper.
  With `LV_USE_FLOAT=1` the line, arc and triangle code only converts `float` coordinates to
  integers (`lv_point_from_precise`). So the software renderer has **no sub-pixel line
  positions either way**, and line widths are whole pixels.
* **Lines:** a polyline (`lv_draw_line_dsc_t.points`) is drawn as separate segments. The
  anti-aliased edges overlap at the joins, and without round caps small notches show at the
  joins in the zoomed output. Round caps cost 46 % more time.
* **Formats:** RGB565 and ARGB8888 (straight alpha, same byte order as libanolis's pictures).
* **Text:** `lv_font_t` bitmap fonts (`lv_font_conv`), optional FreeType or TinyTTF (stb).
  dsomod's atlas could be wrapped as a custom `lv_font_t`, so both paths share one look.
* **Inside `nograb.so`:** feasible. Link it statically with hidden visibility, call
  `lv_init()` once from the first hook, and keep one hidden display and two canvas objects.
  Per call, point a canvas at the picture's pixels (`lv_canvas_set_buffer`, ARGB8888 for the
  window, RGB565 for the wave frame), draw into a layer and finish it. The layer overhead was
  small: ten cards in one layer cost the same per card as one card per layer. It needs only
  `memcpy`, `memmove`, `memset`, `strlen` (and `fopen`/`fscanf`/`fclose` from optional
  modules) from libc, all older than glibc 2.23. It is not thread-safe, so it may be
  called from phoenix's UI thread only. The cost is about 215 KB more code in phoenix's
  process, for drawings that `pdraw.c` already makes.
* **Separate screen:** the strongest case. LVGL has a Linux framebuffer driver, evdev input,
  keypad and encoder navigation (groups), invalidation with partial or direct rendering,
  themes, and widgets for lists, tables, charts and dialogs. The framebuffer has a single page
  here, so LVGL would render into a RAM buffer and copy the dirty areas.
* **Licence detail:** the core is MIT. Of the bundled optional parts, ThorVG's software
  rasterizer (`src/libs/thorvg/tvgSwRle.cpp`) carries the FTL text and AnimatedGIF is
  Apache-2.0. Keep `LV_USE_THORVG`, `LV_USE_VECTOR_GRAPHIC`, `LV_USE_LOTTIE`, `LV_USE_SVG`
  and `LV_USE_GIF` off. FreeType's glue is used under GPL-2.0-or-later. TLSF (BSD-3-Clause),
  LZ4 (BSD-2-Clause) and the printf (MIT) are fine.
* **Risks:** API churn between 9.x releases; vendor a pinned version. Size inside phoenix.
  Look: LVGL's default themes look like LVGL, so dsomod's theme files would have to drive
  LVGL styles.

### OpenOSC: what it is, and how sure that is

**Most likely:** OpenOSC is the open-source firmware for the ZOYI ZT703S and ZT706S handheld
scopemeters (oscilloscope, multimeter, signal generator), with a port for the ZT702S
(<https://github.com/bve/OpenOSC>). The repository was created on 2026-11-13, had about 1,100
stars on 2026-12-08, and was at version 0.23.20. **Confidence: high.** The name matches
exactly, it is an open-source oscilloscope firmware with its own UI, and a desktop tool for
it refers to it by that name. General web search did not index it; it was found through
that tool's README and the GitHub API. Other things called "OSC" (Open Sound Control
libraries) are unrelated. Similar names (Digilent OpenScope, OpenScope 2C53T, OOS for Rigol
DHO800/900) are different projects.

What it is, as far as matters here:

* **Licence:** GPL-3.0. The `LICENSE` file is the GPL v3 text, the README says "GNU General
  Public License v3.0", and no "or later" is stated. **Its code cannot be used in dsomod**
  while dsomod stays GPL-2.0. This page only takes architecture ideas from it.
* **Platform:** STM32H7, C++, PlatformIO; display through LTDC with two RGB565 frame
  buffers and DMA2D.
* **Graphics:** LVGL 9.6.0 for everything but the waveform. The waveform is a custom LVGL
  object whose draw event runs OpenOSC's own drawing code (`src/ui/scope/`: `painter`,
  `glow`, `persistence`, `density_drawing`, `raster_line`, `projection`). That is the hybrid
  recommended here: a widget library for the UI, an own renderer for the traces.
* **Ideas worth taking:** colour schemes including a high-contrast menu scheme; a layout
  editor for the generator screen; persistence and "waveform density" views; separate font
  packs per language loaded from storage, with the metrics kept in the firmware.

It is not a graphics engine, so it is not a candidate for dsomod's renderer.

### Pixman

* MIT; 0.46.4 is current. The low-level compositing library under Cairo and X servers.
* *Measured:* 431 KB of code as generic C for ARMv5TE. Its fast paths for ARM need ARMv6
  SIMD or NEON. The iwMMXt path needs an XScale-class CPU, not an ARM926.
* 16 of its 32 source files call soft-float helpers (gradients, filters, transforms, the
  float combiners, `region64f`). Solid fills, blits and the 8888 and 565 compositing paths
  are integer.
* It has no paths, strokes or text. It rasterizes trapezoids and triangles that the caller
  has to make. Its 32-bit formats with alpha are premultiplied.
* **Verdict:** no. It would add size and still need a stroker and text, which dsomod has.

### AGG (Anti-Grain Geometry)

* **Licence:** **AGG 2.4** is under the "Anti-Grain Geometry Public License" (copy, use,
  modify, sell and distribute, keeping the copyright notice) or, since 2.4, a Modified BSD
  licence. **AGG 2.5** (October 2006, otherwise essentially the same code) is
  **GPL-2.0-or-later**. Both are usable in dsomod. 2.4 is the base of the community forks
  ("agg-2.6"). The optional General Polygon Clipper (`gpc/`, `agg_conv_gpc.h`) is free for
  non-commercial use only: it is not GPL-compatible and must be left out.
* **Quality:** excellent: an exact-area scanline rasterizer, gamma control, many pixel
  formats including RGB565 and straight-alpha ("plain") RGBA.
* **Cost:** C++ templates. All geometry (affine transforms, the stroker, curve flattening) is
  `double`. On this CPU each `double` add or multiply is a libgcc call. phoenix already loads
  the scope's `libstdc++.so.6`, so a C++ library in `nograb.so` would have to be built
  without exceptions or RTTI and with its own `new`/`delete`, so that it does not bind to,
  or clash with, a different `libstdc++`.
* **Maintenance:** upstream stopped in 2006; forks are small.
* **Verdict:** no. Its quality is what `pwave.c` and `pdraw.c` already reach for the shapes
  dsomod draws, without the floating point.

### FreeType

* **Licence:** FTL or GPL-2.0-or-later, at the user's choice. FreeType's own text says the
  FTL is not compatible with GPL-2.0, so dsomod would use the GPL option.
* *Measured* for 2.15.0 on ARMv5TE (`-O2 -marm`, without zlib and variable fonts): 179 KB
  for TrueType + sfnt + the anti-aliasing rasterizer; 336 KB with the autohinter, PostScript
  names and the cache. No soft-float calls: it works in fixed point.
* **Already on the scope:** phoenix and libanolis are linked against `libfreetype.so.6`, and
  the rootfs has `libfreetype.so.6.13.0` = FreeType 2.7.1 (464 KB). It is in phoenix's
  memory already. `nograb.so` could find `FT_*` functions in its `DT_HASH` table, as
  `phook_real_fn` does for libanolis, at no extra code size.
* *Measured* glyph cost in QEMU, Liberation Sans, 95 ASCII glyphs at 14 px (em): 21 µs per
  glyph without hinting, 48 µs with TrueType hinting, 37 µs with the light autohinter. The
  heap peak was 16 KB (51 KB with the autohinter).
* **Use:** only if dsomod needs fonts at run time (languages beyond the atlas, larger sizes,
  user fonts). Rasterize on first use into a cache in `dfonts.h`'s 4-bit format, so
  `ptext.c`'s drawing code stays the same. Version 2.7.1 is from 2016. dsomod would only
  feed it fonts it ships itself, which limits the exposure to old parser bugs.
* **Verdict:** keep using it at build time (Pillow); on the scope only through phoenix's
  copy, and only when there is a need.

### stb (stb_truetype, stb_rect_pack, others)

* Public domain or MIT, single headers. stb_truetype is 1.28.
* *Measured:* stb_truetype rasterized the same 95 glyphs at 222 µs per glyph in QEMU, about
  10 times slower than FreeType, because its rasterizer accumulates coverage in `float`. Its
  own documentation warns that it is not hardened against malicious font files. No hinting.
* stb_rect_pack packs atlases. `mkfont.py` does not need packing: it stores glyphs one after
  another. stb_image and stb_image_write would be possible for themes and screenshots, but
  the scope already has `libpng16` and `libz` loaded in phoenix.
* **Verdict:** not on the scope. No need at build time either.

### U8g2

* BSD-2-Clause code; each font has its own licence (the X11 fonts carry their own terms,
  listed in its `LICENSE`).
* A library for monochrome displays: 1-bit page buffers and 1-bit fonts. It has no colour and
  no anti-aliasing.
* **Verdict:** no. It does not fit an 800 × 480 colour screen. Its font collection is
  1-bit, a step back from the current 4-bit faces.

### Others

* **ThorVG** (MIT, 1.1.4): a vector engine (SVG, Lottie) in C++ with `float` geometry. LVGL
  uses it for vector graphics. Its software rasterizer file carries the FTL text (see
  [Licence](#licence)). No.
* **PlutoVG** (MIT, 1.3.3): a small C vector library with a Cairo-like API, `float`,
  premultiplied ARGB32. Its rasterizer, stroker and maths files are FreeType code under the
  FTL header, and it bundles stb_truetype and stb_image. No.
* **NanoVG** (zlib): draws through OpenGL. The F1C100s has no GPU. No.
* **Blend2D** (zlib): very fast with its JIT, but the JIT targets x86 and 64-bit ARM; on
  32-bit ARM only its slower reference pipeline is left. C++17, `double` geometry, MBs of
  code. No.
* **Cairo** (LGPL-2.1 or MPL-1.1): full 2D library on Pixman with `double` geometry and
  premultiplied formats; about 1 MB plus Pixman, plus FreeType and fontconfig for text. No.
* **TinyVG** (MIT): a compact vector image format. dsomod's icons are a few polylines in
  `pui.c`. No.
* **mcufont** (MIT): 4-bit anti-aliased, compressed fonts with kerning, a small C decoder and
  a PC encoder. It does what `mkfont.py` and `ptext.c` do, with compression. Worth a look
  only if the atlases grow a lot (more faces, more scripts).
* **SDL2_gfx** (zlib): primitives on SDL2's renderer. Needs SDL2. No.
* Also considered and left out: **GuiLite** (Apache-2.0: not GPL-2.0-compatible),
  **Slint** (GPL-3.0-only, or a royalty-free licence that excludes embedded systems, or
  commercial), **Nuklear** and **Dear ImGui** (immediate-mode, `float`, need a rasterizer),
  **canvas_ity** (ISC, C++, `float`), **libschrift** (ISC, small TrueType rasterizer using
  `double`), **Olive.c** (MIT, no anti-aliasing), **Qt** on linuxfb (far too large next to
  phoenix), and emWin, TouchGFX and Embedded Wizard (proprietary).

## Benchmark (QEMU user mode)

**These are not scope timings.** They were measured with `qemu-arm-static` 10.2.2 (user mode)
on an x86-64 PC. QEMU translates the ARM code. Soft-float helpers run as translated ARM code,
so the cost of floating point is included. QEMU does not model the ARM926's caches, memory
latency or bandwidth, so memory-bound work (large fills) may compare differently on the
scope. Read the ratios, not the absolute numbers.

**Setup.** Static ARM binaries built in a throwaway container from the `dsomod-env` image:
Debian GCC 12.2 `arm-linux-gnueabi`, `-O2 -march=armv5te -marm -mfloat-abi=soft`,
`--gc-sections`. dsomod's `pdraw.c`, `ptext.c` and `pwave.c` were compiled unchanged, with
stubs for the phoenix lookups. `pwave.c`'s internal pipeline (spans, brush, coverage, glow)
was called directly on an RGB565 frame. LVGL 9.6.0 was configured as above. Each value is the
median of 5 rounds of 10–200 calls. The harness is not in the repository.

**The drawings:**

* *card*: a 200 × 38 rounded rectangle, radius 8, fill and 1-pixel outline at alpha 170, on an
  opaque 800 × 480 ARGB8888 picture (like libanolis's window picture);
* *text*: `CH1 500mV/div  Freq=15.62KHz` (28 characters) on the same picture: dsomod's
  `ui15` face (Inter 14 px, 4-bit) and LVGL's Montserrat 14 (4 bpp);
* *trace*: 800 points (a 3-period sine with 150 px amplitude and ±3 px noise), 2 px wide,
  anti-aliased, on an 800 × 400 RGB565 frame.

| Drawing | dsomod | LVGL, `LV_USE_FLOAT=0` | LVGL, `LV_USE_FLOAT=1` |
|---|---|---|---|
| Card, solid fill + outline | 472 µs | 131 µs | 133 µs |
| Card, vertical gradient + outline | 496 µs | 173 µs | 161 µs |
| Card, 10 in one LVGL layer, per card | — | 135 µs | 132 µs |
| Text, 28 characters | **99 µs** | 175 µs | 190 µs |
| Trace, 800 points, 2 px | **994 µs** (`pwave.c`) | 9,242 µs (flat caps) | 10,550 µs |
| Trace with round caps | — | 13,473 µs | 15,174 µs |
| Trace with glow | 1,460 µs | not available | |
| `pd_poly`, 50 / 800 points | 10.4 ms / 4,188 ms (made for icons) | | |

Glyph rasterization, 95 ASCII glyphs of Liberation Sans at 14 px (em):

| Rasterizer | Time for 95 glyphs | Per glyph | Heap peak |
|---|---|---|---|
| FreeType 2.15.0 (TrueType + smooth), no hinting | 1,984 µs | 20.9 µs | 16 KB |
| same, TrueType hinting | 4,564 µs | 48.0 µs | |
| FreeType with autofit build, light autohint | 3,550 µs | 37.4 µs | 51 KB |
| stb_truetype 1.28, no hinting | 21,114 µs | 222 µs | 59 KB |

What the pictures showed (3–6 × zoomed crops, compared by eye):

* Cards: same look in both. Both corners are smooth, the outlines are even.
* Text: comparable quality; the differences are the typefaces.
* Traces: `pwave.c`'s trace is even in width along the steep parts. LVGL's is thinner on
  steep segments and shows small notches at some joins (flat caps). LVGL's endpoints are
  whole pixels.

## Ideas from open-source oscilloscope UIs

Ideas and architecture only. No code was taken, and GPL-3.0 code cannot be.

| Project | Licence | Stack | Ideas for dsomod |
|---|---|---|---|
| OpenOSC (ZT703S/ZT706S) | GPL-3.0 | C++, LVGL 9.6, own waveform drawing in a custom LVGL object | the hybrid itself; colour schemes with a high-contrast one; a layout editor; persistence and density views; font packs per language |
| OOS (Rigol DHO800/DHO900, <https://github.com/dekajoule/oos>) | GPL-2.0-or-later (Rust) | own software renderer into a RAM canvas, DRM/KMS dumb buffers with page flips, 1024 × 600 at 30 fps | very close to `pui.c`: a state pill (TRIG'D/AUTO/STOP), channel cards along the bottom, measurement strip, translucent statistics card; traces as a digital phosphor hit map per channel; value labels inside the plot, placed so they do not overlap |
| OpenHantek6022 | GPL-3.0 | Qt, OpenGL | its "digital phosphor" redraws the last N captures, each darker: the cost grows with N. dsomod's hit map with decay costs the same at any depth, which is the better choice on this CPU |
| sigrok PulseView | repository GPL-3.0 (its source headers say GPL-2.0-or-later) | Qt | analog traces switch from a line to a min/max **envelope** when there are 64 or more samples per pixel, read from a precomputed pyramid of min/max levels (factor 16 per level). Useful for long records (Quick Fetch, segments) on a slow CPU |
| ngscopeclient (scopehal-apps) | BSD-3-Clause | Dear ImGui, Vulkan compute | two passes: rasterize every waveform into an intensity buffer (`waveform-compute.glsl`), then map it to colours (`WaveformToneMap.glsl`). `pwave.c` already has this structure (hit map + lookup tables); it could make "classic" a special case of it |
| Scopy (Analog Devices) | GPL-3.0 | Qt, Qwt | instruments as plugins; themes as JSON plus QSS (`Harmonic dark`, `Harmonic light`); similar to dsomod's theme files and plugins |

## Ways to reach the screen

| Path | How | Good | Bad | Libraries that fit |
|---|---|---|---|---|
| A. Inside phoenix, at hook time (today) | `nograb.so` interposes libanolis's drawing calls and draws into the picture or frame being drawn | no extra buffers, no flicker, phoenix keeps all logic; repaints are phoenix's | time on phoenix's UI thread; glibc 2.23, C, no `dlsym`; depends on libanolis 20250418's layout | dsomod's renderer; LVGL possible; phoenix's FreeType |
| B. Inside phoenix, as a layer at copy time | hook `anolis_picture_copy_to_data_rgb565` and `anolis_wave_plot_get_canvas_pixcels_rgb565`, and draw dsomod's own layer over each copied rectangle | dsomod-owned widgets (panels, dialogs) over phoenix's screen, still in phoenix's frame | must keep its own state and redraw within phoenix's copy rectangles | as A |
| C. Separate process on `/dev/fb0` (dsomod menu, logic analyzer) | phoenix is stopped while the screen is open | full control, no phoenix constraints, any library | phoenix is not running | **LVGL** |
| D. Separate process on a DRM overlay plane | a second process sets an ARGB8888 overlay plane above phoenix's primary plane; the display engine blends it | phoenix keeps running and is not touched; dsomod's layer composited in hardware | untested: needs `/dev/dri/card0`, DRM master while phoenix uses the fbdev emulation, and enough memory bandwidth for a second plane; only 1 plane may have alpha | LVGL, dsomod's renderer |
| E. Full replacement (phoenix as a headless back end) | dsomod draws everything | complete freedom | needs phoenix's whole state model; very large reverse-engineering effort | any |

A is right for traces and text. C is where LVGL pays off. D is worth a test in the emulator
and on a scope before any design depends on it.

## Measurement plan

**On a real scope.** These replace the QEMU numbers above. Record each result in
[BENCHMARKS.md](BENCHMARKS.md) with model, version, date and command.

1. **Trace engine per frame.** `/tmp/dsomod-wave.stats` already gives the engine's and
   libanolis's average and maximum time per frame and the frame rate. Measure: wave styles
   classic, soft, glow and phosphor × PERF performance, balanced and quality; 1 and 2
   channels; Display Type dots and vectors; Persist off, timed and infinite; a fast and a slow
   timebase. Compare `fps` with ENGINE=stock and ENGINE=dsomod.
2. **The micro-benchmark on the scope.** Run the same static ARM binaries (`bench_dsomod`,
   `bench_lvgl`, the font benchmarks) from a USB stick or over SSH, once with phoenix
   stopped and once with it running. This gives the real ratio between the renderers and
   checks the QEMU ratios.
3. **Repaint cost of `pui.c` and `ptext.c`.** `/tmp/dsomod-ui.stats` times phoenix's
   whole paints with both renderers, and `dsomod bench` compares them
   ([BENCHMARKS.md](BENCHMARKS.md#dsomod-bench)). Read it while turning knobs and with
   measurements on. For the share of each hook, timing around the picture, rectangle and
   string hooks would still be needed.
4. **Memory.** `VmRSS`, `VmData` and `/proc/<pid>/smaps` (the `nograb.so` and heap mappings;
   `dsomod bench now` prints them) of phoenix with the engine off, on, and with persistence on for 1 and 2 channels; `free`
   before and after. For LVGL in a separate screen: `lv_mem_monitor` and the process's RSS.
5. **CPU load.** `/proc/stat` and `top` while acquiring, with each style (`dsomod bench`
   gives phoenix's share with each renderer). Note whether
   acquisition (waveforms per second) changes.
6. **Startup.** Time from phoenix start to the first frame with and without the hooks.
7. **Quality.** Screenshots from `/dev/fb0` (`/api/screen`) of the same signals, compared
   zoomed: stock, dsomod classic, dsomod glow, and the LVGL screen. Check on the panel
   itself too: gamma and text weight look different on the scope's LCD than on a PC.
8. **Input latency.** Time from a key event (evdev timestamp) to the framebuffer change, or
   film the panel at a high frame rate.
9. **Overlay plane (path D).** In the emulator, then on a scope: does `/dev/dri/card0`
   exist, can a second process set an overlay plane while phoenix runs, does phoenix's
   panning or mode setting turn it off, and does the acquisition rate or the display drop
   frames with an 800 × 480 ARGB8888 plane.
10. **Emulator.** Use it for function only (does it draw, does it fall back, does safe mode
    work). Its timings say nothing about the scope ([emulator.md](emulator.md)).

## Open questions

* **Real ARM926 timings.** Do the QEMU ratios hold on the scope? The card fill is
  memory-bound and may compare differently with caches and the 156 MHz DDR.
* **Free RAM with phoenix running.** It decides how many 320 KB hit maps and how large an LVGL
  pool are acceptable.
* **What "native graphics engine replacement" should cover.** Restyle phoenix's screen in
  place (paths A and B), or own more of the screen (paths C to E)? The library choice follows
  from that.
* **Other languages.** Should dsomod's text cover phoenix's other languages (Chinese and
  others in `lan_*.so`)? Today they fall back to libanolis's bitmap fonts. If yes: phoenix's
  FreeType 2.7.1 plus a glyph cache, and a font with those scripts on flash.
* **libanolis's own FreeType path.** What does `anolis_font_freetype_create` load, and could
  phoenix's own text path draw TrueType fonts without a hook?
* **Repaint behaviour.** How much of the window does phoenix repaint per frame? A debug
  interposer on `anolis_picture_copy_to_data_rgb565` can log the rectangles it is given.
* **LVGL version policy.** If LVGL is adopted for the separate screens: which version to
  vendor, and how to keep dsomod's themes and fonts as the only source of the look.

## Sources

* LVGL 9.6.0 source: README, `lv_conf_template.h`, `COPYRIGHTS.md`,
  `src/draw/lv_draw_line.c`, `src/draw/sw/lv_draw_sw_line.c`, `src/libs/thorvg/tvgSwRle.cpp`.
  <https://github.com/lvgl/lvgl> (release v9.6.0)
* OpenOSC: <https://github.com/bve/OpenOSC> (README, `LICENSE`, `VERSION`, `src/ui/`); the
  desktop tool that names it: <https://github.com/fletto2/zoyi_gui>
* OOS: <https://github.com/dekajoule/oos> (README, `ui/README.md`, `ui/Cargo.toml`)
* Pixman 0.46.4: <https://www.cairographics.org/releases/> (`COPYING`, `pixman/meson.build`)
* AGG licences: <https://agg.sourceforge.net/antigrain.com/license/index.html>
* FreeType 2.15.0: <https://download.savannah.gnu.org/releases/freetype/> (`LICENSE.TXT`,
  `docs/VERSIONS.TXT` for the 6.13.0 = 2.7.1 mapping)
* stb: <https://github.com/nothings/stb> (`LICENSE`, `stb_truetype.h` 1.28)
* U8g2: the project's GitHub repository (`LICENSE`)
* ThorVG: <https://github.com/thorvg/thorvg>; PlutoVG: <https://github.com/sammycage/plutovg>
* Blend2D: <https://github.com/blend2d/blend2d>; NanoVG: its GitHub repository;
  mcufont: <https://github.com/mcufont/mcufont>; GuiLite: <https://github.com/idea4good/GuiLite>;
  Slint licence: <https://github.com/slint-ui/slint> (`LICENSE.md`)
* OpenHantek6022: <https://github.com/OpenHantek/OpenHantek6022> (`openhantek/src/glscope.cpp`)
* PulseView: <https://github.com/sigrokproject/pulseview> (`pv/views/trace/analogsignal.cpp`,
  `pv/data/analogsegment.hpp`)
* ngscopeclient: <https://github.com/ngscopeclient/scopehal-apps>
  (`src/ngscopeclient/shaders/`)
* Scopy: <https://github.com/analogdevicesinc/scopy> (`gui/style/`)
* This repository: phoenix and libanolis 20250418 (`readelf -d`, dynamic symbols), the
  rootfs dumps (`libfreetype.so.6.13.0`), Hantek's kernel source (`hantek.config`,
  `drivers/gpu/drm/sun4i/`), `workspace/custom_fw/src/dsomod/`.
