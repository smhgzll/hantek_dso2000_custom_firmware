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
| Neon Lab | `neon-lab` | deep navy, neon traces with glow, 8 px cards |
| Ocean Blue | `ocean-blue` | blue-green water tones, dotted graticule, soft trace edges, 10 px cards |
| Candy Scope | `candy-scope` | violet panels, pastel traces, fine graticule, round 12 px cards |
| Retro CRT | `retro-crt` | green phosphor tube: darker corners, traces that fade, nearly square cards |
| Amber Classic | `amber-classic` | warm amber on brown, like an old bench instrument, square cards |
| Daylight | `daylight` | light background for sunlight and printing |
| Spectrum HD | `spectrum-hd` | near-black with a thermal phosphor: how often each pixel is hit |
| Stacked MSO | `stacked-lanes` | graphite with shaded lanes, one per division, for channels set apart |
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
name       = Neon Lab
bg         = 0B1020
bg2        = 0F1830
screen     = 080C18
panel      = 19243B
panel_hi   = 2A3A5C
field      = D8E6F5
field_text = 0B1020
text       = D8E6F5
text_dim   = 7C8DA8
grid       = 293950
axis       = 3E5478
ch1        = FFE363
ch2        = 38E5FF
math       = FF70CC
run        = 48EFA1
stop       = FF5C7A
accent     = 9B8CFF
grid_style = solid
wave       = glow
glow       = 55
palette    = mono
decay      = 24
logo       = dsomod
engine     = dsomod
line_width = 1.8
ui         = cards
radius     = 8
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
| `ch1`, `ch2`, `math` | traces, channel cards and markers |
| `run`, `stop` | the acquisition state badge while running / stopped |
| `accent` | the H, D, T badges, focus marks, hairlines, the logo's pulse |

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

Grid styles: `solid` lines; `dotted` dotted lines; `fine` lines with sub-division dots;
`minimal` frame and centre lines; `axes` centre lines with ticks; `crt` darker towards the
corners; `lanes` alternating bands per division row; `hidden` no grid.

Wave looks (with `engine = dsomod` they shape dsomod's renderer; with `stock` they are
effects on libanolis's traces): `classic` plain lines; `soft` a faint halo; `glow` a
coloured glow and a hot core; `phosphor` intensity-graded persistence that fades.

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
dsomod theme stats | json                 timings; all themes as JSON (web page)
```

`check` (also run by `set` and `import`) rejects unknown keys, malformed colours, numbers
out of range, files over 4000 bytes, and files without any colour.

## Making a theme

1. `dsomod theme set custom` (copies the theme in use to `/etc/dsomod/themes/custom.theme`).
2. Edit the file, or write one on a PC and `dsomod theme import file.theme my-theme`.
3. `dsomod theme check /etc/dsomod/themes/my-theme.theme`, then `dsomod theme set my-theme`.

Give a theme its own character, not just new colours: a background and grid that suit
its traces, a line width and glow, a corner radius. Check contrast: text and `text_dim` on
`panel`, channel colours on `bg`, and `field_text` on `field`.
