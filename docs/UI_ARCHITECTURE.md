# dsomod's graphics engine inside phoenix

dsomod draws the scope's screen in a new style without changing what the scope measures.
phoenix (Hantek's scope application) still owns everything behind the screen:
acquisition, measurements, trigger, generator, SCPI, device control and the menu state
machine. dsomod replaces how phoenix's screen is *drawn*:

| Part of the screen | Stock drawing | dsomod's drawing | File |
|---|---|---|---|
| Traces | 1-pixel steps, flat colour | anti-aliased lines of any width, glow, sample markers, intensity-graded persistence | `pwave.c` |
| Text, everywhere | four 1-bit bitmap fonts | anti-aliased Inter faces with tabular digits | `ptext.c`, `dfonts.h` |
| Channel and generator boxes | pictures (`ch1_on`, `gen_on`, ...) | rounded cards: channel tab, coupling, value in the channel's colour, waveform icons | `pui.c` |
| Status bar | flat colour, picture badges | gradient bar, pill state badge (TRIG'D, AUTO, STOP, ...), H/D/T badges | `pui.c` |
| Measurement and cursor readouts | `Freq=15.6KHz` text | small cards: caption + value | `pui.c` |
| Side menu | flat panel, item pictures | gradient panel, rounded item cards, value pills, accent focus with a double border, own arrows and knob sign | `pui.c` |
| Level markers (left edge) | channel pictures | discs in the channel's colour with its number; the trigger level a ring with T in its source's colour; one mark for both where they meet | `pui.c` |
| Status bar layout | logo at the left, values up to x 765 (the T value is under an open side menu) | values closer together, ending at x 654, so all of them stay visible beside the side menu | `pui.c` |
| Record bar | Hantek logo | dsomod's logo; when the screen shows only a part of the record, an overview there instead: the record, the part on the screen, the trigger | `pui.c` |
| Network sign | none | Wi-Fi / wired sign next to the USB sign ([NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#the-network-sign-on-the-scopes-screen-090)) | `pnet.c`, `pui.c` |
| Grid and background | stock graticule | theme grid styles, gradients | `ptheme.c` |
| Trigger and cursor marks | white dashes, orange/green/blue marks | trigger position and level marks and lines in the accent colour; cursor lines and marks in the text colour | `ptheme.c` |
| FFT view's dB grid and labels | fixed blue | the theme's grid colour tinted towards its math colour; labels in its dim text colour, tinted the same way | `ptheme.c` |
| Colours of phoenix's widgets and menus | stock skin | theme colours | `ptheme.c`, `phook.c` |
| Logo | Hantek picture | dsomod logo (anti-aliased) | `ptheme.c` |

All of it lives in `nograb.so`, the library the 60-dsomod mod loads into phoenix with
`LD_PRELOAD` ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md)). Each part replaces libanolis's
drawing calls at the moment phoenix makes them. What dsomod draws is part of phoenix's
own frame: there is no second framebuffer, no layer drawn on top later, so nothing
flickers or tears, and phoenix's menus and dialogs stay where phoenix puts them.

The renderer is switched with **Display > Renderer** (Theme, dsomod, Stock), with
`dsomod theme engine dsomod|stock|theme`, or with the theme file's `engine` key
([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)). The switch is live. `Stock` is the
fallback: every call then goes straight to libanolis, as without dsomod (theme colours
still apply). With `THEME=stock` and Renderer Theme (the default) all of it is off;
Renderer dsomod then still draws the traces and text, in phoenix's colours.

## Why inside phoenix

A new UI program would have to re-create phoenix's menu state machine and read its
state for every value it shows. A layer drawn over phoenix's framebuffer afterwards
would flicker and would not know what phoenix means by each pixel. Replacing the drawing
calls keeps phoenix's own values, layout and timing, and anything dsomod does not know
how to draw is left to libanolis. See [GRAPHICS_ENGINE_RESEARCH.md](GRAPHICS_ENGINE_RESEARCH.md)
for the libraries that were considered.

## How a frame is drawn

```
phoenix main loop
 ├─ wave area (libanolis wave plot, RGB565 frame plot+0xac, 770 x 400)
 │   ├─ anolis_wave_plot_backgroud  copies the background picture (grid)   ptheme.c draws it
 │   ├─ phoenix draws FFT/label text on the plot canvas                     ptext.c (into the frame)
 │   ├─ anolis_wave_plot_waves      traces                                  pwave.c
 │   └─ anolis_wave_plot_foregroud  panels: cursors, measurements           ptext.c, pui.c; povl.c overlay after
 │       phoenix copies the frame to the screen
 └─ window (800 x 480, 32-bit picture), repainted widget by widget
     ├─ anolis_canvas_draw_rect      widget backgrounds                     pui.c (status/bottom bars)
     ├─ anolis_canvas_draw_picture   icons, boxes, badges                   pui.c (known pictures)
     ├─ anolis_canvas_draw_string_ex text                                   ptext.c (+ pui.c styles)
     └─ anolis_window_update → anolis_picture_copy_to_data_rgb565 → framebuffer
```

## Traces (pwave.c)

phoenix gives libanolis each channel's samples before a frame
(`anolis_wave_plot_set_wave_data`) and then calls `anolis_wave_plot_waves(plot)`.
dsomod's hook draws the same samples itself. phoenix also reads numbers back that
libanolis's drawing leaves in the plot (the last channel and the x/y mapping); the hook
fills them in with libanolis's own `anolis_wave_plot_cal_yt_wave_disp_param`, in the same
order. When more than that depends on the stock drawing (Persist on, or the dot callback
phoenix sets in scan and roll mode), the hook points the plot's frame at a scratch buffer,
lets libanolis draw there and puts the frame back:

- **Mapping**: x and y come from libanolis's own numbers: segment start and span, the
  dot space's centre, scale and x range. x = x0 + (i − start) · (x1 − x0 + 1) / span;
  a sample's value v covers rows cy − ys·v .. cy − ys·v + ys.
- **Lines**: between two samples a straight line, as libanolis draws. Nothing is
  smoothed or interpolated (no sin x/x), so no edge or ringing appears that the samples
  do not have. With many samples per pixel each column is drawn as the span of its
  samples (min..max), so glitches stay visible.
- **Anti-aliasing**: coverage per sub-column (up to 4 per pixel) in fixed point (Q8/Q16,
  64-bit slopes); a disc brush gives the line width (`line_width`, 0.5 to 4 px).
- **Glow**: a Chebyshev dilation of the line's coverage with a falling alpha, then the
  core, then a hot centre.
- **In small pieces**: glow, line and core of 16 columns and 128 rows are drawn one after the
  other before the next piece, so the memory is read once ([PERFORMANCE.md](PERFORMANCE.md#dsomods-own-traces-small-pieces-once-each-pwavec)).
- **Dots mode** (Display > Type = Dots): each sample as an anti-aliased dot.
- **Sample markers**: when samples are 8 px or more apart, each is marked.
- **Persistence**: a per-channel phosphor buffer, decayed only when new data arrives
  (the samples' hash changes), so a stopped scope stays still. Display > Persist's time
  (or infinite) sets the decay; without it the theme's `decay`. Intensity grades use the
  theme's `palette` (mono, thermal, rainbow).
- **Fallback**: XY mode, a channel with a draw callback, extra display-type parameters,
  an unexpected plot size → libanolis draws that frame. `/tmp/dsomod-wave.stats` counts
  these (`fallback_frames`, `last_fallback`).

## Text (ptext.c)

libanolis draws all text through `anolis_canvas_draw_string_ex` with a bitmap font picked
by the paint's font size. dsomod draws it with the face that keeps that font's line height
and baseline ([FONTS.md](FONTS.md)), so every label stays where phoenix laid it out;
`anolis_canvas_get_extent` and `anolis_canvas_get_char_extent` return the new widths, so
phoenix centres, right-aligns and breaks lines for them (libanolis breaks the text of
toasts, message dialogs and text views by adding up character widths; with the stock
widths a 58-character toast broke into two lines in a box sized for one). Fonts phoenix makes itself from the same bitmap tables
(`anolis_font_dot_array_create`: measurements, cursors, messages) are told by their functions.

Text libanolis draws through a canvas's draw-one-byte function (the wave plot canvas:
FFT dB and frequency labels go straight into the RGB565 frame) is drawn into that frame.
A canvas with any other such function, another font, a line break inside the text or a
character the faces lack (other languages) is left to libanolis. A line break at the end
of a string draws nothing, so it is dropped: phoenix ends the measurement strings of a
measurement without a value (`Freq=*****`) with one, and they would otherwise have
stayed in the stock font, outside the readout cards.

## Cards, bars and badges (pui.c)

`pui.c` knows phoenix's pictures by name: `phook.c` records the name of every picture
phoenix loads from a file or resource, and identifies the copies the window builder makes
itself by comparing their pixels with the named drawables in `res_drawable.bin`.

| Picture (phoenix's) | dsomod draws |
|---|---|
| `ch1_on`, `ch1_off`, `ch2_on`, `ch2_off` | a card in the channel's colour (off: dimmed), a tab with the channel number |
| `gen_on`, `gen_off`, `burst_on`, `burst_off` | the generator's card, tab "G" |
| `DCC` | "DC" on the card |
| `sin_on`, `square_on`, `ramp_on`, `rab_on`, `DC6`, `EXP5` | dsomod's own waveform icons (sine, square, ramp, arbitrary, DC, exponential) |
| `TD`, `au`, `nomal`, `roll`, `sigle`, `ready`, `arm`, `arm1`, `stop` | the state badge: TRIG'D, AUTO, NORMAL, ROLL, SINGLE, READY, ARM, STOP, in the theme's run / accent / stop colour |
| `H`, `D`, `T` | accent badges with the letter |
| `background` (cursor readout boxes) | readout cards |
| `menu_item_normal_bg`, `menu_item_focus_bg` | side menu item cards (focused: accent tint, double border) |
| `menu_item_radio_normal_bg`, `menu_item_radio_focus_bg` | item cards with a value pill (6,34 113×28) where phoenix writes the value |
| `menu_id`, `sanjiao`, `rotate` | dsomod's arrows (sub-menu, back) and knob sign |
| `vb_ch1*`, `vb_ch2*`, `vb_math*` | level marker discs: 1, 2, M |
| `vb_trig1*`, `vb_trig2*`, other `vb_trig*` | the trigger level: a ring with T in the colour of its source (CH1, CH2; accent for the others). Where it would lie on a channel's disc (within the disc's size), one mark covers both, each half in its own colour: `2T` side by side when they are less than 10 px apart, else 2 and T one above the other at their own heights |
| `usb_conn` | while the network sign is on: a smaller USB sign beside it |

The status bar (`draw_rect` 0,0 800×31) and the bottom bar (0,431 800×49) get the
theme's gradient and hairlines; any widget background inside them is repainted with the
same, so a value that changes leaves no trace. Text inside a card takes the card's colour
(channel values in the channel's colour). Measurement and cursor strings of the form
`NAME=VALUE` become a caption (small, dim) and a value. Every value is phoenix's own
string.

A theme's `panels`, `icons` and `card_tint` keys ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md))
change how all of these are filled: the same helpers (`pn_fill`, `pn_line`, `pn_radius`,
`pn_edge`, `icon_col`) shape the cards, the menu, the dialogs and the bars, so a theme
looks the same everywhere.

A picture `pui.c` does not know is drawn by libanolis, so a phoenix update that adds
pictures shows them in the stock look rather than wrongly.

The side menu's panel (`draw_rect` inside 667,0 133×480 in the menu's colour) gets a
gradient, a hairline on its left and a line under the title.

### Values that stay in their place

phoenix writes a value with two decimals and then drops the zeros at its end, and writes zero without a prefix: 119.2mV, 120mV, 0.00V. The
text's width changes with each of them, so the unit, or in a centred text all of it, moves to and fro. With dsomod's renderer (`tfield.h`,
used by `pui.c`; `make test-text`):

* a dropped zero comes back while the value needed that decimal in the last 10 seconds (120.0mV), so nothing is made up;
* zero keeps the unit that the value had, and 999.93Hz stays 1.00KHz when it was that a moment ago;
* the number ends at a fixed place, the unit stands after it.

| Where | The place |
|---|---|
| measurement boxes, the table of all items, cursor cards | the caption at the left, the number's end at a fixed place |
| Measure → Statistics | the numbers of a column end in line |
| DVM box | its frequency |
| status bar | time base, sample rate, D and the trigger level end at the right edge of their box |
| generator's box | frequency and offset; amplitude |

The faces have digits of one width. With Renderer Stock everything is drawn as phoenix does it. The web page does the same for its live
values (`engFix()` in `web_index.html`): Measure, Analyzer, Logger and plugin tables.

### Status bar layout and the record bar

phoenix builds its screen from `res/layout/ia_sing_wnd_layout.xml`. While the theme's
cards are on when phoenix starts, `util_xml_parser_create` (through `theme_skin()`) gives
it a copy in `/tmp/dsomod-theme/` where only `xpos` and `width` of ten status bar
elements change: the logo's box becomes 6,2 118×26, and the state badge, H, the sample
rate, the record length, D and T follow at 130 … 654. phoenix centres each text in its
box, and each box still holds phoenix's longest string. For that the sample rate is drawn
without needless zeros (125MSa/s, 62.5MSa/s; `pui_short`): phoenix's 125.00MSa/s is wider
than its box in the theme's face and ran into the values beside it. If any of the ten
elements is not found exactly once, phoenix gets its own file.

phoenix reads the file only when it starts, so when Display > Renderer changes while it
runs, `pui.c` moves the ten itself (`anolis_widget_move_resize`) to the other layout:
phoenix's own places, read from its file at the start, or the compact ones. It finds them
among the scope window's children by the box each has now (x and y exact, width and
height within 1, as libanolis makes them even). This reads libanolis 20250418's widget
fields (first child +0x1c, next sibling +0x14), so it only runs when the code of
`anolis_widget_last_child` matches that build. If the libanolis differs or any of the ten
is not found exactly once, nothing moves and the layout changes at the next phoenix
restart; `/tmp/dsomod-report.hooks` says which (`layout_switch`).

In the logo's box `pui.c` draws dsomod's logo while the whole record is on the screen (or
nothing is known of it yet): a bar would say nothing then. When the screen shows only a
part of the record (a fast time base, a long memory, a stopped record zoomed), it draws an
overview of the record there instead, as bench scopes show one: a
track for the record, a bracket for the part on the screen and a mark for the trigger (an
arrow at the end when the trigger is outside both). It uses only what phoenix writes in
the status bar:

| Value | From |
|---|---|
| time a division (H) | the time text left of x 420 |
| D, the screen's centre from the trigger | the time text right of x 420 |
| sample rate, record length | the `Sa/s` and `pt` texts |
| running, stopped, roll | the state badge's picture (`stop`, `roll`, the others run) |

The screen is 15.4 divisions (770 pixels at 50 a division; 3850 samples at 5 MSa/s and
50 µs a division in the emulator). While the scope runs, the record is centred on the
screen: the FPGA's pre- and post-trigger times move with D and their sum stays
([emu/suniv/README.md](../workspace/custom_fw/emu/suniv/README.md)), so the record is
points ÷ rate long around D. When the scope stops, that record is kept; H and D then move
and size the bracket over it (stopped at 5 µs a division, the bracket is 77 µs of the
320 µs record). In roll mode the screen is the record. If phoenix started stopped, the
record is assumed centred. The bar is drawn again only when what it shows changes:
`theme_tick` calls `pui_frame()` each frame, which invalidates the logo's box then.

With the compact layout, the free right end of the status bar (690 … 786) holds a clock:
HH:MM of the system clock with a small dial in the accent colour. `dsomod` sets the
system clock to local time ([CLOCK.md](CLOCK.md)), as phoenix's own file names expect, so it is shown
as it is. Before 2024 the clock is clearly not set, and it shows a dim `--:--`. The clock
is drawn with the status bar's background; when the minute changes, its box is
invalidated, from `theme_tick` while phoenix makes frames and from the
`anolis_window_update` hook while the scope is stopped. An open side menu covers it. With
phoenix's own layout (the theme's cards were off when phoenix started) there is no clock,
since phoenix's T value sits there.

After Display > Renderer changes, `pui.c` invalidates each window whole
(`anolis_window_update` hook), so the next repaint is all in one look. libanolis paints
the whole window into its canvas but copies only the bound of its dirty rectangles to the
LCD, and it empties that list after the copy: a rectangle invalidated during the copy is
thrown away, and phoenix can be half way through a paint when the switch is seen. For the
scope screen the whole-window invalidate is therefore made again on each of its updates
(at most 50) until a paint that began after the switch (its status bar background, drawn
first, in the new look) has been copied whole (the copy's rectangle is the whole window
and the dirty list holds the whole-window rectangle). In the emulator that takes two of
phoenix's paints, about 0.3 s; `repaints` in `/tmp/dsomod-theme.stats` counts the
invalidates. Other windows (the side menu, dialogs) get one invalidate when they are next
updated.

### Dialogs, popups and toasts

libanolis paints a dialog (help, the busy/saving popup, toasts, message and confirm
dialogs, the file browser) as a window of its own on the same 800 × 480 picture, with the
canvas clipped to that window. The scope screen and the side menu are painted with other
clips (the whole window; 667,0 133×480). What `pui.c` does with the theme's cards on:

| phoenix draws | dsomod draws |
|---|---|
| `draw_rect` filling exactly a clip that is neither of those (the dialog's background) | a card: the wave area's background at that row behind the corners, a soft shadow, a gradient, a light line on top, a rounded border with a touch of accent |
| the dialog's own rounded fill and border (`draw_arc_border_fill(2)`, `draw_arc_border` of the same rectangle), its square border (`draw_rect` inset by 1) | nothing (the card has them) |
| a fill in phoenix's panel colours inside it; a rounded fill 18 … 44 high across the top | the card again there; the top one becomes a title band tinted with the accent, with an accent hairline under it |
| another rounded fill or border inside it (a list, the progress track, a scroll groove) | a sunken track: rounded, darker, a light outline |
| `progress_div` (the busy popup's steps) | rounded accent segments |
| `scroll_bar_verti` (phoenix stretches it with one-row pieces) | each piece's part of one rounded thumb |
| text in phoenix's fixed bright colours (0xf5f5f5, white, the CH1/CH2 colours: the busy popup's green) | the theme's text colour |
| the delay and offset popup: a grey outline and a near-black fill on its own 100 × 28 panel of the wave plot | a translucent rounded pill with an accent outline, as wide as the text |

Positions, sizes, text, focus and every key stay phoenix's: only the paint changes. The
dialog's window covers the wave area under it (phoenix clips the wave copy by the other
windows), which is why the card fills its corners with the wave area's background colour.
With Display > Renderer → Stock, or without the theme's cards, all of these calls go to
libanolis unchanged.

### The wave area's size

The side menu (667,0 133×480) is a window over the wave area: the wave area is 770
pixels wide (15,31 770×400, `iv_sing_wnd_global` in `ia_sing_wnd_layout.xml`) whether the
menu is open or closed, so with the menu closed it already uses the screen's width but
for the 15-pixel strips at both ends (the left one holds the level markers). It cannot
grow further, nor change with the menu:

- phoenix makes the wave plot once, with the size of that layout element
  (`anolis_wave_plot_create(w, h)`), and keeps its RGB565 frame and background picture for
  good. Resizing it when the menu opens or closes would mean making a new plot under
  phoenix's feet.
- The plot draws its grid at 50 pixels a division from its middle, but phoenix's time
  map is fixed at 15.4 divisions across the screen and 7.7 for a half: the frame drawing,
  the re-windowing of a stopped record and the horizontal position limits use these
  constants, not the plot's width.
- Test (emulator, phoenix 20250418): with the layout element 785 wide, the plot became
  785 pixels and the grid stayed at 50 pixels a division, but the traces were stretched
  over the 785 pixels (the same record end to end), so they no longer matched the grid,
  the trigger mark and the measurement positions: about 7 pixels off at the edges.

Doing it would need changes to phoenix's code, which dsomod does not patch, so the layout
copy (`pui_layout()`) leaves the wave area as it is.

## Shapes (pdraw.c)

Fixed-point, anti-aliased primitives on libanolis's 32-bit pictures: rounded rectangles
(vertical gradient, corner coverage from the distance to the corner circle, integer
square root), rounded outlines, polylines of any width (distance to segments), text
(through ptext.c). Pictures with transparent pixels (the wave area's panels) are blended
with straight alpha, as libanolis composites them. Rounded boxes compute coverage only
near their corners and fill the rest as spans; `make test-gfx` checks that this gives the
same pixels as computing every pixel ([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md#rounded-boxes)).

## libanolis 20250418 structures used

| Structure | Offset | Meaning |
|---|---|---|
| wave plot | +0x00 | mode: 0 YT, 1 XY |
| | +0x9c, +0xa0 | width, height (770 × 400) |
| | +0xac | frame, RGB565 |
| | +0xb0 | background picture, RGB565 |
| | +0xb4 | plot canvas (its text goes into the frame through a draw-one-byte function) |
| | +0xc8 | display type: 0 dots, 1 vectors |
| | +0x10c | extra display-type parameters (NULL normally) |
| | +0x14c + 4·c, +0x170 + 4·c | channel c's wave data, dot space |
| | +0x260 | panel list (cursors, measurements; composited with straight alpha) |
| | +0x264, +0x268 | persistence mode (0 off, 1 timed, 2 infinite), time in ms |
| | +0x69a30, +0x69a34 | channel order on, order[9] |
| | +0x69a3d + 4·c | channel colour B, G, R (intensity applied) |
| wave data | +0x48, +0x50 | first segment, count |
| | +0x54, +0x58 | draw callback, its argument |
| segment | +0x04, +0x08 | int16 samples, count |
| | +0x10, +0x18 | start, span (double) |
| | +0x48 | next |
| dot space | +0x04, +0x10 | centre y, y scale (double) |
| | +0x18, +0x1c, +0x28, +0x2c | y0, y1, x0, x1 |
| canvas | +0, +4, +8 | width, height, pixels (0xAARRGGBB) |
| | +16, +20, +24, +28 | font size, background, foreground, font |
| | +36 | picture |
| | +44 | clip list: x, y, w, h, next at +16 |
| | +0x464, +0x468 | draw-one-byte function, its argument (NULL: libanolis's own) |
| picture | +0, +4, +8, +12 | format (1), width, height, BGRA pixels |

Functions: `anolis_canvas_draw_picture(cv, pic, const int src[4], x, y)`,
`anolis_canvas_draw_rect(cv, const int rect[4], fill)` (the paint's foreground colour),
`anolis_picture_copy_to_data_rgb565(pic, rect, dst, dx, dy, dst_w, dst_h)` (the window
to the framebuffer), `anolis_window_invalidate(win, const int rect[4])`.

Layout (phoenix 20250418): window 800 × 480; status bar 0,0 800×31; wave area 15,30
770×400; bottom bar 0,431 800×49 with the channel cards at x 15, 220 and the generator
at 425 (200×38 each), the USB sign at 630,446; menu 667,0 133×480
(`/dso/app/anolis_layout.conf`) with its items' pictures at 667, 38 + 83·i (125×72).
phoenix calls `anolis_window_update` only when something on the window changes, so work
that must run on its own runs from `theme_tick`: the network sign about once a second,
the record bar each frame. With the theme's cards the status bar's positions differ (see
"Status bar layout and the record bar").

## Debugging

| File | Gives |
|---|---|
| `/tmp/dsomod-wave.stats` | trace renderer: frames, fps, average and worst time of dsomod's drawing and of libanolis's part (its arithmetic, or its drawing into the scratch frame), fallback frames |
| `/tmp/dsomod-theme.stats` | theme: background redraw time, effects |
| `/tmp/dsomod-ui.stats` | every 5 s, both renderers: phoenix's paints of its windows, their average and worst time (the outermost `anolis_widget_paint`, with dsomod's hooks inside it) |
| `dsomod bench` | phoenix's CPU time and memory with each renderer, and these files' values ([BENCHMARKS.md](BENCHMARKS.md#dsomod-bench)) |
| `touch /tmp/dsomod-text-debug`, restart phoenix | `/tmp/dsomod-text.log`: each distinct string once, who drew it (`MINE` / `real`), canvas, size, colour |
| `touch /tmp/dsomod-draw-debug`, restart phoenix | `/tmp/dsomod-draw.log`: each distinct shape or picture call once (at most 600): function, canvas size, first clip, rectangle, extra argument, paint colour, picture name |

Testing so far is in the QEMU emulator only ([emulator.md](emulator.md)): its timings
are not the scope's. See [GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md).
