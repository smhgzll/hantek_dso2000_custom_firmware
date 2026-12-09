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
| `workspace/custom_fw/src/dsomod/brand_art.h` | the splash's layers as compressed alpha masks | `splash.c` on the scope |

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
| Daylight | `#A5C4DE` → `#DCE4EE` | `#0079C9` | `#243548` | `#0079C9` |
| Spectrum HD | `#264966` → `#121A2C` | `#4AD8FF` | `#E6ECF5` | `#4AD8FF` |
| Stacked MSO | `#4F4E3D` → `#1B1F27` | `#4FC3F7` → `#F5D547` | `#E4E7EC` | `#F5D547` |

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

## Making the files again

On a PC with Python 3, [fontTools](https://github.com/fonttools/fonttools), Pillow,
HarfBuzz's `hb-shape` and Inkscape 1.x:

```
# Inter-4.1.zip (check its SHA-256 against docs/FONTS.md), then unpack
# extras/ttf/Inter-Bold.ttf and extras/ttf/Inter-Medium.ttf into INTER_DIR
python3 workspace/custom_fw/scripts/brand/mkbrand.py INTER_DIR            # SVG and PNG files
python3 workspace/custom_fw/scripts/brand/mkbrand.py INTER_DIR --header   # also brand_art.h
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

## Licence

The mark, the wordmark's arrangement and all files listed above are part of dsomod and
are under the repository's licence, like the code written for this project
(GPL-2.0, see [LICENSE](../LICENSE) and the README's License section). The wordmark and the texts
in the pictures are set in **Inter** 4.1 by Rasmus Andersson, under the SIL Open Font
License 1.1 ([licenses/OFL-Inter.txt](licenses/OFL-Inter.txt)); the SVG files hold its
glyphs as outlines, not the font. Keep the OFL text with the files if you redistribute
them on their own.
