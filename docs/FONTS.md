# Fonts of dsomod's text renderer

With the dsomod renderer on (Display > Renderer, [UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)),
`ptext.c` in nograb.so draws phoenix's text with anti-aliased faces instead of
phoenix's four 1-bit bitmap fonts. The faces are generated once on a PC by
`scripts/mkfont.py` and kept in the repository as `src/dsomod/dfonts.h`. A firmware
build needs neither the fonts nor Python.

## Sources

| Font | Version | License | Files used |
|---|---|---|---|
| [Inter](https://github.com/rsms/inter) | 4.1 | SIL Open Font License 1.1, [OFL-Inter.txt](licenses/OFL-Inter.txt) | `extras/ttf/Inter-Medium.ttf`, `extras/ttf/Inter-SemiBold.ttf` |
| [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) | 2.304 | SIL Open Font License 1.1, [OFL-JetBrainsMono.txt](licenses/OFL-JetBrainsMono.txt) | `fonts/ttf/JetBrainsMonoNL-Medium.ttf` |

Release archives used to make `dfonts.h`:

| Archive | SHA-256 |
|---|---|
| `Inter-4.1.zip` | `9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e` |
| `JetBrainsMono-2.304.zip` | `6f6376c6ed2960ea8a963cd7387ec9d76e3f629125bc33d1fdcd7eb7012f7bbf` |

Neither font declares a Reserved Font Name. `dfonts.h` holds bitmaps rendered from
the fonts, not the font files. Its header names the fonts, their copyright holders,
and the license; the license texts ship in `docs/licenses/`. Keep both if you
redistribute the header or a firmware built from it.

## Faces

Each face that replaces a stock font keeps that font's line height and baseline. Only
the glyphs change, so every label stays where phoenix put it. phoenix picks a stock
font by the paint's font size (`dot_array_size_to_index` in lan_english.so), and
ptext.c picks the matching face the same way.

| Id | Made from | Pixel size | Line, baseline | Used for |
|---|---|---|---|---|
| `DFACE_UI15` | Inter Medium | 14 | 16, 13 | size 15 (stock: Arial 13): menus, most labels |
| `DFACE_UI14` | Inter SemiBold | 15 | 14, 12 | sizes up to 14 (stock: Arial Black 22) |
| `DFACE_UI18` | Inter SemiBold | 16 | 18, 15 | sizes 16 to 24 (stock: Arial Black 20) |
| `DFACE_UI25` | Inter SemiBold | 22 | 20, 18 | sizes 25 and up (stock: Arial 25) |
| `DFACE_MONO15` | JetBrains Mono NL Medium | 15 | 18, 14 | fixed-width text: the dsomod menu's command log (ui.c), the overlay's column text such as the Harmonics box (povlui.c) |
| `DFACE_UI12` | Inter Medium | 12 | 14, 11 | card captions, the state badge (pui.c) |
| `DFACE_UI28` | Inter SemiBold | 28 | 32, 26 | the boot splash's wordmark (splash.c) |

All Inter faces have tabular digits: every digit is as wide as the widest one, so
numbers that change do not shift. Each face has 116 characters: ASCII 0x20 to 0x7E and
`° ± µ · × ÷ Ω Δ ∞ → ← ↑ ↓ √ ≤ ≥ … ² ³ – —`. A string with any other character
(phoenix's other languages) is drawn by libanolis with the stock font.

Glyphs are 4-bit coverage (16 levels, gamma 0.85 for a little more ink on the small,
bright panel), about 57 KB for all seven faces. Drawing blends coverage into the
canvas (32-bit pictures) or the wave area's RGB565 frame (FFT labels), in integer
arithmetic.

## Making dfonts.h again

On a PC with Python 3 and Pillow (built with FreeType):

```
# unpack the two release archives into their own directories, then:
python3 scripts/mkfont.py src/dsomod/dfonts.h INTER_DIR JBMONO_DIR
```

`INTER_DIR` holds `Inter-Medium.ttf` and `Inter-SemiBold.ttf` (from `extras/ttf/`);
`JBMONO_DIR` holds `JetBrainsMonoNL-Medium.ttf` (from `fonts/ttf/`). The script prints
the faces and their size in bytes. Check the archives' SHA-256 first, as listed above.
With the same archives and Pillow the output is the same.

The [screen savers](SCREENSAVER.md) draw letters at any size, so they have the outlines themselves in place of pixels: Inter Light,
Medium (with the letters of Europe's languages, for the names of cities) and Bold, in `src/dsomod/vfonts.h`. `INTER_DIR` needs
`Inter-Light.ttf`, `Inter-Medium.ttf` and `Inter-Bold.ttf`, Python needs fontTools:

```sh
python3 scripts/mkfont.py --outline src/dsomod/vfonts.h INTER_DIR
```

The [meter's](METER.md) large figures are Inter too, in three sizes, with only the characters that they need. 4 bits a pixel, in
`src/dsomod/mfonts.h`, about 57 KB of the program:

```sh
python3 scripts/mkfont.py --meter src/dsomod/mfonts.h INTER_DIR
```

To change a face, edit `FACES` in mkfont.py (file, pixel size, line height, baseline,
tabular digits) or `EXTRA` (more characters). The `DFACE_*` numbers follow the order of
`FACES`. Add new faces at the end, so the numbers used in ptext.c, ptheme.c and pui.c keep their meaning.
Files that need only the face numbers include the header with `DFONTS_IDS_ONLY`
defined, so the glyph data is compiled into nograb.so only once.

## The Terminal's font

Two more files are made from the same archive and kept in the repository
([TERMINAL.md](TERMINAL.md)):

```
python3 scripts/mkfont.py --term src/dsomod/dtermfont.h JBMONO_DIR
python3 scripts/mkfont.py --web  src/dsomod/web_font.css JBMONO_DIR     # needs fontTools and brotli
```

* `dtermfont.h`: JetBrains Mono NL Medium as 408 glyphs of 9 × 18 pixels (Latin with the
  letters of most European languages, box lines, blocks, arrows), 24 KB. The Terminal screen on
  the scope.
* `web_font.css`: the same face cut down to the same characters as a WOFF2 font inside the page
  (12 KB). The web page's Terminal tab.

The font has no `₺`, so neither has the Terminal.
