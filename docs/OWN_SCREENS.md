# dsomod's own screens in the display theme

dsomod draws some screens itself, outside phoenix: the dsomod menu (Overclock, Tools,
Network, System info and the screens under them), its questions and messages, the log of
a running command, and the boot splash ([SPLASH.md](SPLASH.md)). They take the colours,
the corner radius and the fonts of the display theme in use
([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)), so they look like the themed phoenix
screens around them. The keys and what each item does are the same as before.

Status: **tested in the emulator only** (suniv, [emulator.md](emulator.md)).

## What they look like

| Part | Drawing |
|---|---|
| title bar | a gradient in the theme's `screen` and `panel_hi`, the dsomod pulse mark in `accent`, the title in Inter SemiBold 22, the version at the right, an `accent` line under it |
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

## Code

| File | What |
|---|---|
| `ui.c` | the menu, its screens, the list, questions, messages and the log |
| `uitheme.c` | reads the theme in use (`/etc/dsomod/theme.conf`, the theme file) for the dsomod program; looks at `theme.conf` again at most every 2 s |
| `fb.c` | rounded boxes, outlines, gradients, anti-aliased lines and text, the 16-bit dithering |
| `la_ui.c` | the logic analyzer screen ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) gets the same title bar, footer and colours through `ui.h`; its own text is still in the 8 × 16 font |

## Tested in the emulator

Every screen of the menu except System info and Network (they show the scope's serial
number and nearby networks) with the themes Candy Scope, Daylight, Stock and Amber
Classic: Overclock with its panel and question, Tools (all 10 rows on one screen), Display
colors, Experimental, Plugins and "Install from USB" without a stick (a message), "Logs +
system info -> USB" without a stick (a question), Back USB port: "USBTMC only" and back to
the serial console (questions, the command log with DONE), and leaving the menu. The same
key presses as before reached the same screens.
