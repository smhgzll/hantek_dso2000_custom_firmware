# Display themes

A theme sets how the scope's screen looks: colours, the graticule, how traces are drawn,
and whether dsomod's graphics engine draws the screen ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)).
It never changes what the scope measures, acquires or stores.

## Picking a theme

- **On the scope**: Display menu, after Persist: **Theme**, **Wave Look**, **Grid Style**,
  **Effects**, **Renderer**.
- **Shell**: `dsomod theme` (below).

A new theme restarts the scope application (about 10 seconds): phoenix reads its pictures
and widget colours when it starts. Wave Look, Grid Style, Effects and Renderer change at
once.

| Theme | id | Character |
|---|---|---|
| Stock Classic | `stock` | phoenix's own look; dsomod changes nothing (with Renderer dsomod: its traces and text in phoenix's colours) |
| Neon Lab | `neon-lab` | deep navy; neon yellow and cyan traces, magenta math, with a soft glow; a dim, thin graticule; glassy cards, measurement cards tinted by their channel |
| Ocean Blue | `ocean-blue` | petrol blue; plain, flat blue-grey panels; dotted graticule, soft trace edges: minimal |
| Candy Scope | `candy-scope` | dark purple; pastel yellow, mint and pink; round 14 px soft panels and menus (no borders, the focus as a fill); badges and signs each in their own colour |
| Retro CRT | `retro-crt` | green phosphor tube: darker corners, a classic graticule with ticks on the centre lines, glowing traces that fade, scanlines, flat nearly square panels |
| Amber Classic | `amber-classic` | amber traces on warm dark brown, turquoise CH2, like an old bench instrument, square cards |
| Amber Phosphor | `amber-phosphor` | an old bench scope on graphite: orange amber CH1, phosphor green CH2, a classic graticule with ticks on the centre lines, soft solid traces that keep their colour (no white core), flat cards tinted by their channel |
| Daylight | `daylight` | light background for sunlight and printing: dark, high-contrast traces and text, flat light cards, light shadows |
| Spectrum HD | `spectrum-hd` | near-black with a rainbow phosphor: the colour says how often each pixel is hit |
| Stacked MSO | `stacked-lanes` | graphite with shaded lanes, one per division, for channels set apart and for the logic analyzer's D0–D7 lanes (lane colours and height) |
| Custom | `custom` | your copy (made from the theme in use the first time it is picked) |

## Files

| Path | What |
|---|---|
| `/usr/share/dsomod/themes/ID.theme` | the themes of the 60-dsomod mod |
| `/etc/dsomod/themes/ID.theme` | your themes (imported, `custom`); they win over the mod's of the same id |
| `/etc/dsomod/theme.conf` | the settings in use |

An id is lower case letters, digits, `-` and `_`.

### theme.conf

```
THEME=neon-lab        # the theme file (stock: no theming at all)
WAVE=theme            # classic | soft | glow | phosphor | theme (= the theme's)
GRID=theme            # a grid_style, or theme
PERF=balanced         # performance | balanced | quality: how much time effects may take
PACE=smooth           # fast | smooth | economy | stock: how often phoenix captures and draws (PERFORMANCE.md)
ENGINE=theme          # dsomod | stock | theme: who draws traces, text and cards
```

`dsomod theme` and the Display menu items write it; nograb.so reads `THEME` when phoenix
starts and the rest about once a second.

## The theme file

Plain text, at most 4000 bytes, one `key = value` per line; `#` starts a comment. Keys are
case-insensitive. A key that is left out keeps phoenix's stock value (colours) or the
default below.

```
# dsomod theme: Neon Lab
name = Neon Lab
bg         = 0B1020
bg2        = 0F1830
screen     = 080C18
panel      = 19243B
panel_hi   = 2A3A5C
field      = D8E6F5
field_text = 0B1020
text       = D8E6F5
text_dim   = 7C8DA8
grid       = 1C2840
axis       = 30446A
ch1        = FFE363
ch2        = 38E5FF
math       = FF70CC
run        = 48EFA1
stop       = FF5C7A
accent     = 9B8CFF
grid_style = solid
wave       = glow
glow       = 40
palette    = mono
decay      = 24
logo       = dsomod
engine     = dsomod
line_width = 1.8
ui         = cards
radius     = 8
panels     = glass
card_tint  = 45
icons      = mono
```

### Colours

`RRGGBB` (or `#RRGGBB`), as the panel shows them (dsomod converts to the framebuffer's
order, `PANEL_RB_SWAP` in dsomod.conf).

| Key | Used for |
|---|---|
| `bg`, `bg2` | the wave area's background, top and bottom (a vertical gradient) |
| `screen` | the screen around the wave area: bars, window background |
| `panel`, `panel_hi` | menus, dialogs, cards: dark end and light end |
| `field`, `field_text` | value boxes and focused items, the text on them |
| `text`, `text_dim` | text on panels and bars; disabled text and captions |
| `grid`, `axis` | the graticule; its centre lines |
| `ch1`, `ch2`, `math` | traces, channel cards and markers; the trigger level's T marker in its source channel's colour |
| `run`, `stop` | the acquisition state badge while running / stopped |
| `accent` | the H, D, T badges, focus marks, hairlines, the logo's trace and `mod` |

`colors.conf` (CH1, CH2, MATH, GRID, BG) wins over the theme; picking a theme moves it
aside as `colors.conf.bak`.

### Styles and numbers

| Key | Values | Default | Meaning |
|---|---|---|---|
| `name` | 1 to 31 characters, no `< > & " \` | the id | shown in menus and lists |
| `grid_style` | `stock` `solid` `dotted` `fine` `minimal` `axes` `crt` `lanes` `hidden` | `stock` | the graticule |
| `wave` | `classic` `soft` `glow` `phosphor` | `classic` | how traces look |
| `glow` | 0 to 100 | 55 | the glow's strength |
| `palette` | `mono` `thermal` `rainbow` | `mono` | intensity grades of persistence |
| `decay` | 0 to 200 (tenths of a second) | 24 | how long a trace takes to fade without phoenix's Persist |
| `logo` | `dsomod` `stock` | `dsomod` | the status bar's logo |
| `engine` | `dsomod` `stock` | `dsomod` | who draws traces, text and cards ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)) |
| `line_width` | 0.5 to 4.0 (pixels, up to two decimals) | 1.5 | trace line width with `engine = dsomod` |
| `ui` | `cards` `stock` | `cards` | cards, bars and badges by dsomod, or phoenix's pictures (recoloured) |
| `radius` | 0 to 16 (pixels) | 8 | the cards' corner radius |
| `panels` | `gradient` `flat` `soft` `glass` | `gradient` | how cards, menus and dialogs are filled (below) |
| `icons` | `mono` `color` | `mono` | the H, D, T badges, the menu's knob sign and the clock's dial in the accent colour, or each in its own colour (H accent, D math, T run) |
| `card_tint` | 0 to 100 | 0 | how much a measurement card (and a channel card) takes its channel's colour |
| `scanlines` | 0 to 100 | 0 | how much every other row of the wave area's background is darkened, as on a tube (0: none) |
| `lane_colors` | 1 to 8 colours `RRGGBB,RRGGBB,…` | none: the analyzer's own colours | the logic analyzer's D0, D1, … lanes (fewer colours repeat) |
| `lane_height` | 0 to 50 (pixels) | 0 | a logic lane's height in phoenix's wave area; 0 leaves it to `dsomod la lanes set height` |

Grid styles: `solid` lines; `dotted` dotted lines; `fine` lines with sub-division dots;
`minimal` frame and centre lines; `axes` centre lines with ticks; `crt` darker towards the
corners; `lanes` alternating bands per division row; `hidden` no grid.

Panels: `gradient` a light top to a dark bottom, a border, a shadow under dialogs; `flat`
one colour, faint borders, no shadow; `soft` rounder corners (radius + 4), nearly no
borders, a focused menu item shown by a stronger fill instead of a double border; `glass`
a brighter top, a light edge along it and brighter borders. On a light `screen` colour
shadows are lighter.

`grid_style = crt` also puts ticks at each fifth of a division on the centre lines, as a
classic graticule has them. `scanlines` are part of the wave area's background picture
(drawn when the grid changes, not each frame), so they cost no time per frame; the traces
are drawn over them.

Wave looks (with `engine = dsomod` they shape dsomod's renderer; with `stock` they are
effects on libanolis's traces): `classic` plain lines; `soft` a faint halo; `glow` a
coloured glow and a hot core; `phosphor` intensity-graded persistence that fades.

### Logic lanes

The logic analyzer's D0–D7 lanes ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) follow two keys:

- `lane_colors` gives each lane its own colour, in both places the lanes are drawn: in
  phoenix's wave area (Decode → Logic Analyzer) and on dsomod's Logic Analyzer screen,
  where the D0–D7 names and traces take them. Without the key, the lanes in the wave area
  all take one colour (the theme's colour least like CH1's and CH2's), and the screen keeps
  its own eight colours.
- `lane_height` sets the height of a lane in the wave area; it wins over
  `dsomod la lanes set height`. dsomod's screen always shares its height among the eight
  lanes.

Seen in the emulator with Stacked MSO (`lane_colors` and `lane_height = 50`): four lanes
in the wave area in their own colours, 50 pixels each, and the screen's D0–D7 names in
the same colours.

The interface (`theme.h`, `theme_lanes_t`) also gives the backgrounds of even and odd
lanes and, with `grid_style = lanes`, where the shaded bands are in phoenix's wave area.
No drawer uses those yet: the lanes do not sit on the bands. Inside phoenix (nograb.so)
`theme_lanes()` gives the values in framebuffer order. dsomod's own screens call
`theme_lanes_load()` (theme.c), which reads the theme in use from its file.

## The dsomod command

```
dsomod theme [list]                       the themes; * = in use
dsomod theme set ID [--no-restart]        use a theme (phoenix restarts)
dsomod theme wave|grid|perf|engine VALUE  live settings (see theme.conf)
dsomod theme show ID                      print a theme file
dsomod theme check FILE                   validate a file
dsomod theme import FILE [ID]             copy a checked file to /etc/dsomod/themes
dsomod theme export ID [DIR]              copy a theme to a directory (USB stick)
dsomod theme remove ID                    remove one of your themes
dsomod theme to-usb                       the look in use as dsomod-colors.theme on the USB stick
dsomod theme from-usb                     back from there, as the theme custom (phoenix restarts)
dsomod theme readout MS|frame, fps on|off how often values change; pictures a second (PERFORMANCE.md)
dsomod theme stats | json                 timings; all themes as JSON (web page)
```

`check` (also run by `set` and `import`) rejects unknown keys, malformed colours, numbers
out of range, files over 4000 bytes, and files without any colour.

## Colours on a USB stick

1. Plug in a USB stick and press DISPLAY, then the page key until **Save Colors** is there (page 3), and press it. The scope says **Colors saved: dsomod-colors.theme**.
2. On a computer, open `dsomod-colors.theme` with a text editor. Each line is a colour, `ch1 = FFFF00`: red, green and blue, two digits 00 to FF each. The keys are in the table above.
3. Back at the scope: Display → page 3 → **Load Colors**. The scope says **Theme My Colors: the screen restarts**, and the new colours are there about 10 s later. The theme is called **Custom** in the
   list; **Theme → Stock** goes back.

With the theme Stock the file has the five colours that phoenix's own look has (`ch1`, `ch2`, `math`, `grid`, `bg`), and the keys that keep everything else as it is. With another
theme it is that theme, with the colours of `colors.conf` where one is set. The theme Custom that was there before stays as `/etc/dsomod/themes/custom.theme.bak`.

| Message | What to do |
|---|---|
| `Save Colors: no USB stick`, `Load Colors: no USB stick` | plug one in and wait until its symbol is at the bottom of the screen |
| `Load Colors: no dsomod-colors.theme on the USB stick` | the file must have this name and lie in no folder |
| `Load Colors: line 11: ch2 must be a colour RRGGBB` | correct that line; nothing was changed |
| `Save Colors: cannot write to the USB stick` | the stick is full or write protected |

## Making a theme

1. `dsomod theme set custom` (copies the theme in use to `/etc/dsomod/themes/custom.theme`).
2. Edit the file, or write one on a PC and `dsomod theme import file.theme my-theme`.
3. `dsomod theme check /etc/dsomod/themes/my-theme.theme`, then `dsomod theme set my-theme`.

Give a theme its own character, not just new colours: a background and grid that suit
its traces, a line width and glow, a corner radius. Check contrast: text and `text_dim` on
`panel`, channel colours on `bg`, and `field_text` on `field`.
