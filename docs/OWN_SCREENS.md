# dsomod's own screens in the display theme

dsomod draws some screens itself, outside phoenix: the dsomod menu (Tools, Network,
Terminal, System info, Overclock and the screens under them), its questions and messages, the log of
a running command, and the boot splash ([SPLASH.md](SPLASH.md)). They take the colours,
the corner radius and the fonts of the display theme in use
([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)), so they look like the themed phoenix
screens around them. The keys and what each item does are the same as before.

Status: **tested in the emulator only** (suniv, [emulator.md](emulator.md)).

## What they look like

| Part | Drawing |
|---|---|
| title bar | a gradient in the theme's `screen` and `panel_hi`, dsomod's small mark ([BRAND.md](BRAND.md)), the title in Inter SemiBold 22, the version at the right, an `accent` line under it |
| list rows | rounded cards (`panel_hi` to `panel`); the selected row in a tint of `accent` with an `accent` border and a bar at its left. A value sits in a pill at the right, with `<` `>` marks when the H-POS knob (LEFT/RIGHT) changes it. Rows are 40 pixels high on the 800 × 480 screen and closer when a list has many items; a list that still does not fit scrolls with the selection, with arrows above and below. A label that does not fit ends in "…" |
| side panels | Overclock's clocks, the network status, the colour preview: cards beside the list |
| questions and messages | a card in the middle with the text, a colour bar (orange for a question, the title colour for a message) and the keys as buttons: "V0 push: continue" filled, "MENU: cancel" outlined (on a PC keyboard: OK and BACK) |
| command log | the output in JetBrains Mono on a card; long lines go on in the next row; at the end a DONE (green) or FAILED (red) badge at the top right |
| footer | the key hints on a `screen` gradient |
| leaving the menu | the splash picture, with "Restarting…" or "Starting the oscilloscope…" until phoenix or the reboot takes the screen |

Fonts: the anti-aliased faces of [FONTS.md](FONTS.md) (Inter 12 to 22, JetBrains Mono 15).
Everything is drawn with integer arithmetic into dsomod's back buffer, then copied to the
framebuffer once per screen; on a 16-bit framebuffer the colours are dithered (a 4 × 4
ordered pattern), so gradients show no bands.

## Colours

Text colours are moved towards the theme's `text` colour when they would not read on
the card behind them.

| Use | Theme key |
|---|---|
| background | `bg` to `bg2` |
| cards | `panel_hi`, `panel` |
| text | `text` |
| titles, `$` lines of a log | `accent` |
| hints, values that are only information | `text_dim` |
| OK / green values | `run` |
| errors, "no USB" | `stop` |
| questions | between `stop` and `ch1` |
| other values | `ch2` |

With `THEME=stock`, the screens keep dsomod's own dark palette (the colours they had
before themes) in the same drawing.

## The overlay's panels

The boxes that dsomod puts over phoenix's wave area (the Bode plot, the Harmonics box, the
logger's line, the ARB preview, the curve tracer, `dsomod overlay`;
[PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-overlay-povlc)) follow the theme too, while the
theme's cards are on (a theme other than `stock`, the dsomod renderer, `ui = cards`):

Boxes do not cover each other: a text box whose place is taken goes below it (at a top
corner) or above it (at a bottom one). The Bode plot and the curve tracer take the whole
wave area, and the other boxes come back when they close. With phoenix's Zoom on, the boxes
are in the upper plot only.

| Part | Drawing |
|---|---|
| box | a rounded card in `panel_hi` to `panel` (radius up to 10), an `accent`-tinted hairline border; a text box over the traces lets them show through a little |
| title | the first line in Inter SemiBold 16, with an `accent` line under it |
| text | Inter 14; lines whose columns are made with spaces (the Harmonics box) in JetBrains Mono 15, so the columns stay aligned |
| plotting area | `bg` mixed with `panel`, grid lines between `grid` and `axis`, a frame in `axis` |
| curves | anti-aliased lines, about 1.5 pixels wide |
| axis labels | Inter 12 on small chips, centred on their grid line and kept inside the plotting area |

Positions, sizes, points and labels are the writers' own: only the look changes, and no
value is drawn anywhere else than before. The writers give each colour a role (title,
text, dim text, axis, OK, error, warning, first/second/third curve); the panel takes the
theme's colour for that role when it is drawn (`text`, `text_dim`, `run`, `stop`, a mix
of `stop` and `ch1`, `ch2`, `math`), so a plot that stays on the screen follows a theme
change. With `THEME=stock`, or the cards off, the panels are drawn as before: the 8 × 16
font, square boxes, the same colours as always.

## The mouse

A screen names its spots while it draws itself: `input_spot_key()` for a place that is a key, `input_spot()` for one with an id of its own. In `input_wait()` a click on
the first kind is that key, one on the second `K_PTR` with the id, as are the wheel over it and a drag that began there. A spot named later lies over an earlier one. The right
button is BACK, the wheel elsewhere UP and DOWN. The **x** in the title bar is there only while a mouse is plugged in. A screen that names nothing still has the right button and the wheel.

The pointer itself is drawn by `dsomod usbkeys` ([USB_INPUT.md](USB_INPUT.md#how-it-works)). `fb_flush()` takes its lock, copies the screen and puts the pointer on top again.

## The LCR meter, the impedance graph, the part tester and the voltmeter

[`meter_ui.c`](../workspace/custom_fw/src/dsomod/meter_ui.c) draws the [meter](METER.md) on the whole LCD, in the theme's colours:
cards for the settings, one large figure, two middle ones, a row of small ones, the wiring as a picture, a message line, and a menu
like phoenix's on the right with lists that open beside a key. phoenix is not stopped for it, it goes on under the screen
([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#a-full-screen-of-dsomods-own)). The large figures have their own font data ([FONTS.md](FONTS.md)).
`make test-meter` draws all 53 pictures in every theme on a PC.

The [receiver](SDR.md) has the same cards, large figures and soft keys: what both need is in [`mui.h`](../workspace/custom_fw/src/dsomod/mui.h), its own
screen in [`sdr_ui.c`](../workspace/custom_fw/src/dsomod/sdr_ui.c). `make test-sdr` draws its pictures in every theme.

A graph of 193 points and a part's symbol cost more to draw than figures. The parts that did not change (the graph's grid and curves, the card beside it) are
kept as finished pictures, and drawing gets at most a quarter of the time, except after a key.

## Code

| File | What |
|---|---|
| `ui.c` | the menu, its screens, the list, questions, messages and the log |
| `uitheme.c` | reads the theme in use (`/etc/dsomod/theme.conf`, the theme file) for the dsomod program; looks at `theme.conf` again at most every 2 s |
| `fb.c` | rounded boxes, outlines, gradients, anti-aliased lines and text, the 16-bit dithering |
| `povlui.c` (nograb.so) | the overlay's panels in the theme; `povl.c` asks it first and draws a panel itself when it declines |
| `overlay.h`, `ovl.c` | the colour roles (`ovl_col`, `OVL_ROLE`) |
| `mouse.c`, `ptr.h` | the mouse in a screen: its connection to `dsomod usbkeys`, the spots, double clicks |
| `la_ui.c` | the logic analyzer screen ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) gets the same title bar, footer and colours through `ui.h`; its own text is still in the 8 × 16 font |

## Tested in the emulator

Every screen of the menu except System info and Network (they show the scope's serial
number and nearby networks) with the themes Candy Scope, Daylight, Stock and Amber
Classic: Overclock with its panel and question, Tools (all 10 rows on one screen), Display
colors, Experimental, Plugins and "Install from USB" without a stick (a message), "Logs +
system info -> USB" without a stick (a question), Back USB port: "USBTMC only" and back to
the serial console (questions, the command log with DONE), and leaving the menu. The same
key presses as before reached the same screens.

The overlay's panels, with Candy Scope (2026-12-09): `dsomod overlay selftest` (text box
and graph), the Harmonics box, the ARB preview, the Bode plot of the emulator's RC
low-pass (1 kHz) and the curve tracer with the emulator's diode. All were drawn as
themed cards with their own values. With `THEME=stock`, the selftest's panels were the
same pixel for pixel as those of the build before this change (the scope stopped, the
same screen). Not tested: the logger's line (it needs a USB stick).
