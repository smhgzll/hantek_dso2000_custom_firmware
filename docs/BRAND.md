# The dsomod identity

dsomod's logo is a **mark** and a **wordmark**:

- **The mark** is a rounded screen tile with one trace on it. The trace starts as a sine
  and turns into a square wave: an analog signal becoming a digital one, a stock scope
  becoming a modded one. A faint dotted graticule sits behind the trace.
- **The wordmark** is `dsomod` in Inter Bold, set 2 % tighter than the font. `dso` (the
  instrument) is in the text colour and `mod` is in the accent colour.

![The dsomod banner](images/dsomod-banner.png)

The artwork is drawn by code (`scripts/brand/mkbrand.py`). It uses no third-party art and
no other company's mark. The only name of another company in it is the factual note
"for Hantek DSO2000" in the README banner. dsomod is not made or endorsed by Hantek.

## Files

| File | What | Use |
|---|---|---|
| `workspace/custom_fw/assets/brand/dsomod-mark.svg`, `dsomod-mark-512.png` | the mark, full detail (graticule, glow) | 48 px and up |
| `.../dsomod-mark-small.svg`, `favicon.svg` | the mark without graticule and glow, with a bolder trace | 32 px and below; browser tab |
| `.../favicon-16.png`, `favicon-32.png`, `favicon-64.png` | favicons | browser tab, bookmarks |
| `.../dsomod-logo.svg`, `dsomod-logo.png` | mark + wordmark, for dark backgrounds | headers, slides |
| `.../dsomod-logo-on-light.svg`, `.png` | the same for white or light backgrounds | documents |
| `.../dsomod-logo-header.svg` | the logo at 28 px high | the web page's header |
| `.../dsomod-logo-mono-black.svg`, `-mono-white.svg`, `.png` | one colour: a solid tile with the trace cut out; `mod` at 72 % | print, engraving, single-colour use |
| `.../dsomod-splash.svg`, `dsomod-splash-800x480.png` | the boot splash's layout in the brand colours (a picture for a PC; the scope draws its own) | documentation |
| `docs/images/dsomod-banner.svg`, `.png` | 1280 × 320 banner | README |
| `workspace/custom_fw/src/dsomod/brand_art.h` | the splash's layers and the 28 px small mark as compressed alpha masks (generated) | `brand.c` on the scope |

## Colours

The brand colours, for the web page, the README and files on a PC, are those of the
**Neon Lab** theme ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)):

| Part | Colour |
|---|---|
| background (top, bottom) | `#0B1020`, `#0F1830` |
| tile (top, bottom) | `#3E4979`, `#19243B` (panel_hi mixed 18 % towards the accent; panel) |
| tile rim | `#6263AE` at 45 % (panel_hi and accent, half and half) |
| graticule dots | `#3E5478` at 50 % (axis) |
| trace | `#38E5FF` → `#9B8CFF`, left to right (CH2 → accent), with a glow in the accent |
| `dso` | `#D8E6F5` (text) |
| `mod` | `#9B8CFF` (accent) |
| on white | `dso` `#1B2236`, `mod` `#6A5CE0`; the tile stays dark |

On the scope the mark follows the **display theme in use**, with the same formulas: tile
from mix(panel_hi, accent, 18 %) down to panel, trace from CH2 to the accent, `dso` in
the text colour and `mod` in the accent.

| Theme | Tile | Trace | `dso` | `mod` |
|---|---|---|---|---|
| Stock Classic (dsomod's own dark palette) | `#27475C` → `#141B24` | `#39C5CF` → `#40C0FF` | `#D8DEE9` | `#40C0FF` |
| Neon Lab | `#3E4979` → `#19243B` | `#38E5FF` → `#9B8CFF` | `#D8E6F5` | `#9B8CFF` |
| Ocean Blue | `#3A6B8C` → `#204158` | `#65F5CE` → `#6FC8FF` | `#E0F4FF` | `#6FC8FF` |
| Candy Scope | `#5B487B` → `#302644` | `#6EF7CF` → `#C59BFF` | `#E8DFF6` | `#C59BFF` |
| Retro CRT | `#326035` → `#14291B` | `#FFE08A` → `#8BFF69` | `#9FDFA2` | `#8BFF69` |
| Amber Classic | `#6B4E27` → `#352719` | `#62E8E2` → `#FFB339` | `#EFDBB7` | `#FFB339` |
| Amber Phosphor | `#503120` → `#1A1D18` | `#5AFF3C` → `#FF400C` | `#E9E4D6` | `#FF400C` |
| Daylight | `#A5C4DE` → `#DCE4EE` | `#0079C9` | `#243548` | `#0079C9` |
| Spectrum HD | `#264966` → `#121A2C` | `#4AD8FF` | `#E6ECF5` | `#4AD8FF` |
| Stacked Lanes | `#4F4E3D` → `#1B1F27` | `#4FC3F7` → `#F5D547` | `#E4E7EC` | `#F5D547` |

Your own themes get their tint the same way. On a light background (Daylight) the trace
has no glow.

## Clear space and sizes

- **Clear space:** keep a quarter of the mark's width free on every side of the mark,
  and of the logo (mark + wordmark).
- **Gap** between the mark and the wordmark: 22 % of the mark's width.
- **Smallest size:** the mark down to 16 px (use the small mark at 32 px and below); the
  logo with the wordmark down to 20 px high.
- Keep the trace's shape and direction (sine on the left, square on the right). Do not
  put the mark on a busy picture, stretch it, or recolour the trace in the run/stop
  colours.

## On the scope

The boot splash ([SPLASH.md](SPLASH.md)) shows the mark and the wordmark at the size and
place of `dsomod-splash.svg`, in the colours of the display theme in use, with
"custom firmware for DSO2000 · VERSION" under the wordmark and the status line at the
bottom. Tested in the emulator only.

- `scripts/brand/mkbrand.py --header` renders each layer of the SVG drawing (tile, rim,
  graticule dots, glow, trace, `dso`, `mod`, and the two layers of the small mark) to an
  8-bit alpha mask with Inkscape, cuts it to its bounding box and packs it with PackBits:
  `brand_art.h`, 16,345 bytes, which makes the dsomod program 16 KB larger.
- `brand.c` unpacks each mask and blends its layer in the theme's colours (the formulas in
  the colour table above) into the back buffer, at 8 bits per colour; `fb_flush()` then
  dithers the whole screen with a 4 × 4 ordered (Bayer) matrix for the RGB565
  framebuffer, so neither the background nor the tile shows bands.
- `brand_mark_small(fb, x, y)` draws the 28 px small mark (tile and trace): the title bar
  of the dsomod menu and its screens.
- The status bar's logo (`theme_logo()` in `ptheme.c`) is drawn by phoenix's own process
  from 17 points, not from the masks: the trace, 22 × 11 px, from CH2's colour to the
  accent in four steps, then `dso` and `mod` in Inter SemiBold 18.
- On a screen smaller than 800 × 480 the splash shows the small mark and the word instead.
- `tests/brand/run.sh OUTDIR` renders the splash, the safe-mode splash, a title bar and
  the small-screen fallback for every theme on a PC, through `fb_flush()` into a 16 bpp
  buffer like the scope's, and fails if the artwork is not drawn.

In the emulator (its CPU is not the scope's), drawing the splash took 50 to 100 ms with
the program in the page cache and 200 to 800 ms after the cache was dropped, most of it
reading the program from the flash: no more than the earlier splash
([SPLASH.md](SPLASH.md#boot-time)).

## Making the files again

On a PC with Python 3, [fontTools](https://github.com/fonttools/fonttools), Pillow,
HarfBuzz's `hb-shape` and Inkscape 1.x:

```
# Inter-4.1.zip (check its SHA-256 against docs/FONTS.md), then unpack
# extras/ttf/Inter-Bold.ttf and extras/ttf/Inter-Medium.ttf into INTER_DIR
python3 workspace/custom_fw/scripts/brand/mkbrand.py INTER_DIR            # SVG and PNG files
python3 workspace/custom_fw/scripts/brand/mkbrand.py INTER_DIR --header   # also brand_art.h
python3 workspace/custom_fw/scripts/brand/mkbrand.py INTER_DIR --header-only   # brand_art.h alone
```

All geometry is at the top of `mkbrand.py` (`TILE`, `SINE`, `SQUARE_HI`, the trace
widths, the glow) and in `splash_layout()`. The text becomes outlines, so the SVG files
need no font. A firmware build needs neither the fonts nor Python: `brand_art.h` is in
the repository.

## How the design was chosen

Three designs were drawn and compared on the scope's 800 × 480 RGB565 screen in six
themes, and at 16, 32 and 64 px:

| | A: screen tile, sine → square (chosen) | B: round screen as the `o` | C: graticule corners and pulses |
|---|---|---|---|
| Legible at 16 px | yes: a solid tile and a bold trace | no: reads as a clock face | poorly: the corners take a third of the pixels |
| RGB565 banding | the tile's small gradient is dithered | flat | flat |
| Fits all 9 themes | yes: panel, accent and CH2 of each theme | the heavy ring overpowers light themes | weak corners on dark themes |
| Original | a sine turning into a square wave on a tile is not used by any test-equipment maker's mark that we know of | a round screen is the most common generic scope icon | looks like a camera / scan icon |

## What the screen shows before the splash

From power-on to phoenix the LCD shows these, in this order. The sources were found in
the flash images (`DSO2C10_DUMP_ORIGINAL` and a 2023 GD5F1GQ5 dump, read only), in the
U-Boot and kernel code, and in the emulator, which now shows the first two the way the
scope does ([emulator README, "Boot screens"](../workspace/custom_fw/emu/suniv/README.md)).

| # | Picture | Stored in | Drawn by | Changed by dsomod |
|---|---|---|---|---|
| 1 | Hantek's boot picture | **boot partition** (mtd0) at 0x200000: 768,000 bytes, raw RGB565, 800 × 480, in erase blocks 16–21 (U-Boot itself is in blocks 0–1) | U-Boot 2018.01 (`video_hw_init`): framebuffer at the top of DRAM, the picture read raw from NAND into it | no (see below) |
| – | stripes, briefly | – | the booting kernel reuses U-Boot's framebuffer memory before its display driver starts | – |
| 2 | Hantek's logo: the "second logo" of the factory reset daemon ([RECOVERY.md](RECOVERY.md)) | **built into the kernel image** (`uImage_logo`, copied by Hantek's change in `drm_fb_helper.c`; dsomod's network kernel takes it from the stock kernel at build time, [kernel.md](kernel.md)) | the kernel, when sun4i-drm starts (about 1.3 s after the kernel starts, on the scope) | no (see below) |
| 3 | the dsomod splash, in the theme's colours | the dsomod program (`brand_art.h`) | `/etc/init.d/S05dsomod-splash.sh`, early in rcS ([SPLASH.md](SPLASH.md)) | yes: this identity |
| 4 | phoenix's screen | | phoenix | the themes |

Nothing else draws before rcS: the kernels have no framebuffer console
(`CONFIG_FRAMEBUFFER_CONSOLE` is off) and no Linux boot logo (`CONFIG_LOGO` is off), and
the stock init scripts draw no picture before phoenix. There is therefore **no boot logo
in the root file system** that a mod could swap, so dsomod has no boot-logo mod.

**Why the U-Boot logo (1) stays.** Replacing it means erasing and writing six erase
blocks of mtd0, the partition that also holds SPL and U-Boot. A power cut while writing
would only spoil the picture: U-Boot reads it raw, prints "read logo: ERROR" if the read
fails, and boots on. But a mistake in the writer (a wrong offset, a chip whose bad blocks
or ECC behave differently) would hit the boot loader, and on GD5F1GQ5 units FEL
recovery is not known to work (README, RECOVERY.md). The emulator's flash model cannot
show how the real chips behave here. For a picture that shows for about two seconds,
that risk is not clearly small, so dsomod does not write it. If someone does it anyway,
it must be a separate manual package that writes only 0x200000–0x2BFFFF, refuses bad
blocks in that range, reads back and compares, and first saves the old contents
(which belong to the unit and are not published).

**Why the kernel logo (2) stays.** It is part of the kernel image, so changing it means
installing a kernel, the riskiest step dsomod has ([kernel.md](kernel.md)). Whoever builds
and installs dsomod's own kernel anyway can have dsomod's picture in it:
`make kernel LOGO=dsomod` (or `kernel-fw`) puts `dsomod-splash-800x480.png` in place of
Hantek's logo, with no new way of writing the flash. The default stays Hantek's logo, and
no released package has the other one. A kernel cannot know the theme, so this picture is
in the brand colours.

Tried in the emulator with the firewall kernel: 2,503,824 bytes (641,904 below U-Boot's
3 MiB limit); after Hantek's boot picture the screen goes from dsomod's kernel picture to
the splash, which has the same layout in the theme's colours, to phoenix.

The factory reset daemon asks you to power-cycle "at the second logo". With the splash
on, the dsomod splash takes that logo's place from early in rcS until phoenix draws,
which is when that daemon runs (it starts at S99): power-cycle while the dsomod splash
shows.

## Licence

The mark, the wordmark's arrangement and all files listed above are part of dsomod and
are under the repository's licence, like the code written for this project
(GPL-2.0, see [LICENSE](../LICENSE) and the README's License section). The wordmark and the texts
in the pictures are set in **Inter** 4.1 by Rasmus Andersson, under the SIL Open Font
License 1.1 ([licenses/OFL-Inter.txt](licenses/OFL-Inter.txt)); the SVG files hold its
glyphs as outlines, not the font. Keep the OFL text with the files if you redistribute
them on their own.
