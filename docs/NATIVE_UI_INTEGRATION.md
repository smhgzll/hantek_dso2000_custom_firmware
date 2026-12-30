# dsomod items in phoenix's own menus

dsomod adds its features to the scope's own side menus (Utility, Display, Measure, and so
on). The user does not have to leave the scope application to reach them. This page
covers:

* how that works;
* how a mod adds an item;
* how phoenix treats the items;
* what has been tested.

Code: [`workspace/custom_fw/src/dsomod/menuext.c`](../workspace/custom_fw/src/dsomod/menuext.c)
(inside `nograb.so`) and [`native.c`](../workspace/custom_fw/src/dsomod/native.c)
(`dsomod native ...`). Tests:
[`emu/suniv/tests/native_menu.py`](../workspace/custom_fw/emu/suniv/tests/native_menu.py)
and [`apps_menu.py`](../workspace/custom_fw/emu/suniv/tests/apps_menu.py) (the Apps menu).

Status: **tested in the suniv emulator with phoenix 20250418, not yet on a real scope.**
See [IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md).

## Where a feature goes

When a feature needs a user interface, use the first of these that is possible:

1. an item in the phoenix menu where the user would look for it (this page);
2. an overlay drawn over phoenix, opened from a phoenix menu item;
3. a dsomod screen of its own, opened from a phoenix menu item (phoenix stops while it is
   open, as with the `dsomod` item below);
4. the web page (`dsomod web`, see the network notes);
5. the dsomod menu. It is for system settings: overclock, backups, mod settings, logs.

An item is added only when the feature works. A menu entry for a feature that is not
there yet, or that only shows "not implemented", is not allowed.

## What is in the menus now

| Menu | Item | Kind | What it does | Comes with |
|---|---|---|---|---|
| Utility (page 1, after Sound) | `Apps` | menu | opens the [Apps menu](#the-apps-spectrum-and-system-menus): Spectrum, Logic Analyzer, LCR Meter, Impedance, Part Tester, Voltmeter, SDR, RTL-SDR, DAB, TV, Camera, Bode Plot, Harmonics, Curve Tracer, Segments, Logger, Log Every, Quick Save; phoenix keeps running | 60-dsomod |
| Utility (page 1, after Apps) | `System` | menu | opens the [System menu](#the-apps-spectrum-and-system-menus): the items below, the scope itself rather than its measurements | 60-dsomod |
| Utility → System | `dsomod Menu` | button | opens the dsomod menu (phoenix stops, and starts again when the menu is left; a reboot only after a change that needs one, `EXIT_ACTION` in `dsomod.conf`) | 60-dsomod |
| Utility → System | `Network` | choice Off/On | turns the network service off or on (`dsomod-net disable/enable`) | 70-network |
| Utility → System | `Web Server` | choice Off/On | turns only the web server off or on (`dsomod-net web 0/1`): the page and SCPI over the network. WiFi and SSH stay (0.11.0) | 70-network |
| Utility → System | `Net Info` | button | network state, address, web page, SSH, in one line | 70-network |
| Utility → System | `Time Sync` | button | sets the clock from the time server now, also with `NTP=0`; a second message gives the result. Needs a WiFi or wired connection; otherwise it says what is missing ([CLOCK.md](CLOCK.md#time-server)) | 70-network |
| Utility → System | `Zone East`, `Zone West` | choice `-` and 15 or 14 offsets | the clock's time zone; the message gives the new time. `-`: the zone is in the other list, not set, or a summer time rule ([CLOCK.md](CLOCK.md#time-zone)) | 60-dsomod |
| Utility → System | `Display Off` | button | switches the display off until the next key ([DISPLAY_OFF.md](DISPLAY_OFF.md)) | 60-dsomod |
| Utility → System | `USB Devices` | button | lists the USB devices on the front port, in one line, and counts USB errors in the kernel log | 60-dsomod |
| Utility → System | `Flash Health` | button | NAND bad blocks, ECC errors since boot, highest erase count | 60-dsomod |
| Utility → System | `Cal Info` | button | the channels' calibration: when Self Cal was stored, whether it is still the shipped default, whether the gains equal the EEPROM's; only reads ([CALIBRATION.md](CALIBRATION.md#dsomod-cal)) | 60-dsomod |
| Utility → System | `Gen Cal` | button | the signal generator's calibration coefficients and whether the file and the EEPROM agree; only reads ([GENCAL.md](GENCAL.md)) | 60-dsomod |
| Utility → System | `SCPI Lock` | choice Off/Web Login/Own | who may use SCPI over the network ([SECURITY.md](SECURITY.md#scpi-over-tcp-password)) | 60-dsomod |
| Utility → System | `Hook Report` | button | how many of dsomod's hooks in phoenix are on, and the first one left stock, in one line; the whole report is in the dsomod menu → Tools → Boot report ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#check-list-and-boot-report)) | 60-dsomod |
| Utility → System | `Renderer` | choice Theme/dsomod/Stock | who draws traces, text and cards: dsomod's engine or phoenix, live ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)) | 60-dsomod |
| Utility → System | `MQTT` | choice Off/On | the MQTT client on or off, while the experimental feature `MQTT` is on ([MQTT.md](MQTT.md)) | 70-network |
| Utility → System | `MQTT Info` | button | connected or not, the broker, messages sent, or the last error, in one line | 70-network |
| Trigger, type Edge (page 2) | `On V/div` | choice Fix Band/Keep Volts/Stock | the edge level and its band when the source channel's V/div changes: Fix Band writes the band for the new step (the default), Keep Volts also brings back a level the knob had to hold at the edge of the screen ([TRIGGER.md](TRIGGER.md#on-vdiv-dsomod)) | 60-dsomod |
| Trigger, type Edge (page 2) | `Auto Level` | choice Off/On | in Auto mode, when nothing triggers and the level misses the signal, the level goes to the signal's middle ([TRIGGER.md](TRIGGER.md#auto-level)) |
| Trigger, type Edge (page 2) | `Sensitivity` | choice Normal/High/Noise Rej./Auto | phoenix's band around the edge level, half of it, twice it, or as wide as the noise on the edge asks ([TRIGGER.md](TRIGGER.md#sensitivity)) |
| Save/Recall | `Quick Save` | button | writes the waveform record to the USB stick in the background; a second message says when it is done ([QUICK_FETCH.md](QUICK_FETCH.md)) | 60-dsomod |
| Save/Recall → Save, Type Picture | `Format` | choice PNG/BMP | the files of the Save to USB key and of Save ([FIXES.md](FIXES.md#pictures-and-csv-files)) | 60-dsomod |
| Decode (each type, last page) | `Logic Analyzer` | button | opens the USB logic analyzer screen (phoenix stops while it is open and starts again when it closes; [LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) | 60-dsomod |
| Measure (page 2) | `Logger` | choice Off/On | writes the measurements on the screen to a CSV file on the USB stick; the overlay shows the file and the rows ([LOGGER.md](LOGGER.md)) | 60-dsomod |
| Measure (page 2) | `Log Every` | choice 1 s … 60 s | time between the logger's rows | 60-dsomod |
| Wave Gen (page 2) | `Bode Plot` | choice Off/On | sweeps the signal generator and plots the gain and phase of CH2 against CH1 in the wave area; Off cancels a sweep or takes the plot away ([BODE.md](BODE.md)) | 60-dsomod |
| Wave Gen (page 3) | `Arb Slot` | choice ARB1–ARB4 | the arbitrary waveform slot the next three items write; the message says what it holds ([AWG.md](AWG.md)) | 60-dsomod |
| Wave Gen (page 3) | `Arb Shape` | choice `-` and 12 shapes | writes the shape into the slot 1.2 s after the last press and sets Wave to it | 60-dsomod |
| Wave Gen (page 3) | `CH1 to Arb` | button | one period of CH1 into the slot; the generator's frequency, amplitude and offset follow CH1 | 60-dsomod |
| Wave Gen (page 3) | `USB to Arb` | button | `arbN.csv` from the USB stick into the slot | 60-dsomod |
| Wave Gen (page 3) | `Bode Range` | choice 100-100k, 10-10k, 1k-1M, 10-1M | the Bode sweep's frequencies (Hz) | 60-dsomod |
| CH1, CH2 (page 2) | `Smooth`, `Level`, `Spikes` | choices | smoothing of that channel's trace: Off/Low-pass/Peaks/Edges, 1 to 5, Off/Low/Medium/High ([SMOOTHING.md](SMOOTHING.md)) | 60-dsomod |
| Math (page 2; with operator FFT page 3) | `Spectrum` | choice Off/Spectrum/Waterfall/Density/Time/Peaks/Markers/Track Gen/EMI/VSA | opens that screen of the [spectrum analyzer](SPECTRUM_ARCHITECTURE.md), on CH1 if it was off; its settings are in Apps → Spectrum | 60-dsomod |
| Math (page 2) | `Harmonics` | choice Off/CH1/CH2 | THD, THD+N and the harmonics 2–10 of a channel, live in a box at the top left of the wave area ([HARMONICS.md](HARMONICS.md)) | 60-dsomod |
| Math with operator FFT (page 3) | `Harmonics` | choice Off/CH1/CH2 | the same item and setting: with FFT, phoenix uses another menu file | 60-dsomod |
| Math with operator FFT (page 3) | `Average` | choice Off, 2 … 128 | average of the FFT ([FIXES.md](FIXES.md#math-and-the-fft)) | 60-dsomod |
| Display (page 2) | `Theme` | choice Stock and 10 themes | picks the display theme; phoenix restarts (about 10 s) ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)) | 60-dsomod |
| Display (page 2) | `Wave Look` | choice Theme/Classic/Soft/Glow/Phosphor | how traces are drawn, live | 60-dsomod |
| Display (page 2) | `Grid Style` | choice Theme, Stock and 8 styles | the graticule, live | 60-dsomod |
| Display (page 2) | `Effects` | choice Balanced/Fast/Quality | how much drawing time the trace effects may take ([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md)) | 60-dsomod |
| Display (page 3) | `Refresh` | choice Fast/Smooth/Economy/Stock | how often phoenix captures and draws, at even intervals ([PERFORMANCE.md](PERFORMANCE.md#even-frames)) | 60-dsomod |
| Display (page 3) | `Readouts` | choice Every Picture/0.15 s/0.3 s/0.5 s/1 s | the shortest time between two values of a measurement on the screen ([PERFORMANCE.md](PERFORMANCE.md#readouts-and-fps)) | 60-dsomod |
| Display (page 3) | `FPS` | choice Off/On | pictures a second, in the corner of the wave area | 60-dsomod |
| Display (page 3) | `Save Colors`, `Load Colors` | buttons | the look in use as `dsomod-colors.theme` on the USB stick; back from there as the theme Custom, phoenix restarts ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md#colours-on-a-usb-stick)) | 60-dsomod |

Since 0.12.2 Apps and System stand on Utility's page 1, after Language and Sound
(`after = 2`): page 1 is Language, Sound, Apps, System, Update; page 2 is Pass/Fail, System
Info, Calibrate, Front Panel Self Test and Legal Info. Until 0.12.1 they filled page 2.
Utility has two pages whatever is installed. Save/Recall has two
items of its own (Save, Recall); Quick Save is the third. phoenix's Decode menu has one
menu file per decode type (`trig_decode_uart_menu.xml`, `_lin_`, `_can_`, `_spi_`,
`_iic_`), so Logic Analyzer is listed five times in `60-dsomod.menu`; it is the last item
of each. phoenix's Measure menu has eight items (Source, Type, DVM, Statistics, Clear All;
All Measure, Settings, Gate); Logger and Log Every fill its second page. phoenix's Wave
Gen menu has eight (Wave, Frequency, Amplitude, Offset, Recall; Duty, Impedance,
Modulation); Bode Plot is the last item of its second page. The third page holds Arb Slot,
Arb Shape, CH1 to Arb, USB to Arb and Bode Range. Wave Gen opens on the page it was left on. phoenix's Math menu has five items
(Operator, Source 1, Source 2, Offset, Scale), so Harmonics and Spectrum are on page 2. With the
FFT operator, phoenix shows another menu file with ten items (Operator, Source, Center,
Span, Ref Level; Scale, Vertical Units, Window, Show-Only, AutoScale), and they are
on its page 3. Both Harmonics items read and write the same state file, so they
always show the same setting.

The items of the experimental features (Save WAV, Segments, Curve Tracer, Ext Module,
Plugin Meas, ...) are shown only while their feature is on; the list is in
[EXPERIMENTAL.md](EXPERIMENTAL.md#turning-a-feature-on). [Plugins](PLUGINS.md#menu-items)
add items of their own: `dsomod plugin enable` writes them to
`/etc/dsomod/menu.d/90-plugin-NAME.menu`, each with `feature = PLUGINS`.

The file name does not always say which key opens it. Seen in the emulator:

| Key | Menu file |
|---|---|
| Utility | `utility_menu.xml` |
| Measure | `measure_all_menu.xml` |
| Display | `utility_disp_menu.xml` (Type, Intensity, Grid, Graticule, Brightness; Persist on page 2). `display_menu.xml` is not opened by any key |
| Save/Recall | `sr_menu.xml` |
| Trigger | one file per trigger type; Edge: `trig_edge_menu.xml` (Type, Source, Slope, Mode, 50 %; Holdoff on page 2) |
| Decode | `trig_decode_<type>_menu.xml`, one per decode type |
| Wave Gen | `dds_menu.xml` |
| Math | `math_menu.xml` (operators + − × ÷); `math_fft_menu.xml` when the operator is FFT |
| Utility → Apps, System; Apps → Spectrum | menus of dsomod's own in place of two that phoenix never opens ([below](#how-the-own-menus-work)); use `menu = apps`, `system` or `spectrum` |

`NATIVE_MENU_DEBUG=1` logs each menu file phoenix opens; check there before adding an item
to a menu that is not in this table.

## The Apps, Spectrum and System menus

Utility's page 1 has **Apps** (instruments) and **System** (the scope itself), after
Language and Sound. Each
opens a side menu of dsomod's own, and Apps → **Spectrum** opens one more. They look and
work like phoenix's sub-menus (Pass/Fail, Calibrate): F1 to F5 press the items, F6 turns the
page, the theme draws them like any other menu, and phoenix keeps running behind them. The
last item is phoenix's own Return (the return arrow), which goes back to the menu before.

**Apps:**

| Item | Kind | Same as |
|---|---|---|
| `Spectrum` | menu | opens the Spectrum menu |
| `Logic Analyzer` | button | Decode → Logic Analyzer: opens the analyzer screen (phoenix stops while it is open) |
| `LCR Meter` (D models) | button | only here: the LCR meter on the whole screen ([METER.md](METER.md)) |
| `Impedance` (D models) | button | only here: the impedance graph on the whole screen ([METER.md](METER.md#impedance-graph)) |
| `Part Tester` (D models) | button | only here: the part tester on the whole screen ([METER.md](METER.md#part-tester)) |
| `Voltmeter` | button | only here: the voltmeter on the whole screen ([METER.md](METER.md)) |
| `SDR` | button | only here: the radio receiver on the whole screen ([SDR.md](SDR.md)) |
| `RTL-SDR` | button | only here: the same receiver with an RTL-SDR stick at the USB port ([RTLSDR.md](RTLSDR.md)) |
| `DAB` | button | only here: the digital radio stations that are on the air, on the whole screen ([DAB.md](DAB.md)) |
| `TV` | button | only here: an analog PAL television on the whole screen ([TV.md](TV.md)) |
| `Camera` | button | only here: a USB microscope camera on the whole screen ([CAMERA.md](CAMERA.md)) |
| `Bode Plot` (D models) | choice Off/On | Wave Gen → Bode Plot |
| `Harmonics` | choice Off/CH1/CH2 | Math → Harmonics |
| `Curve Tracer` (`CURVE`, D models) | choice Off/On | Wave Gen → Curve Tracer |
| `Segments` (`SEGMENTS`) | choice Off/10/50/100/500 | Acquire → Segments |
| `Logger` | choice Off/On | Measure → Logger |
| `Log Every` | choice 1 s … 60 s | Measure → Log Every |
| `Quick Save` | button | Save/Recall → Quick Save |

The items with a feature's name in brackets belong to an [experimental
feature](EXPERIMENTAL.md) and are missing while it is off; those of the D models are
missing on a C model. Each item runs the same command with the same state file as the
item in the other menu, so both always show the same setting. The items in the other menus
stay where they are.

**Spectrum** has every setting of the [spectrum analyzer](SPECTRUM_ARCHITECTURE.md#menus) in
one place: Screen, Input, RBW, Window, Average; Measure, Peak, Next Peak, Unit, Source;
Palette, Persist, Persist Inf, Auto Scale; TG Sweep, TG Thru, TG Stop (D models); Save CSV,
Save SigMF.
Until 2026-12-13 these were spread over Math, Acquire, Measure, Display, Wave Gen and
Save/Recall, each with "Spec" in its name.

**System** has dsomod Menu, Network, Web Server, Net Info, Time Sync, Zone East, Zone West, Display Off, Screen Saver (a menu of its own, [SCREENSAVER.md](SCREENSAVER.md)), USB Devices,
Flash Health, Cal Info, Gen Cal (D models), SCPI Lock, Hook Report and Renderer, and with their
features on Ext Module, Unsigned, MQTT and MQTT Info. Until 2026-12-13 they were
in Utility itself, on its pages 2 to 5.

Tested in the emulator only, not yet on a real scope: `apps_menu.py` (opens Apps and
Spectrum, opens and closes LCR Meter, Impedance, Part Tester and Voltmeter, runs Quick Save, Log Every and Harmonics, goes back with Return and leaves Apps
with phoenix's menu keys) and `native_menu.py` (presses System's buttons and Network).

### Adding an item, or a menu

Any `.menu` file can add an item to one of them: `menu = apps`, `system` or `spectrum`
instead of a menu file name. The items appear in load order (file name order,
`/usr/share/dsomod/menu.d` first), before Return. The rest of the format is the same:

```text
item
menu = apps
type = button
text = My Tool
exec = /usr/bin/my-tool --start
```

Put tools in Apps and settings in System rather than in `utility_menu.xml`, so Utility
stays at two pages. Five items fit on a page. An item with `feature = NAME` is there only
while that feature is on.

A new menu needs an item that opens it, `type = menu` with its name in `open`:

```text
item
menu = apps
type = menu
text = My Tools
open = mytools
```

`text` is also the menu's title. Its items have `menu = mytools` (a to z, 0 to 9 and `-`,
up to 15 characters). Such an item is accepted in `utility_menu.xml` and in the own menus,
because Return must know the way back. Return is not listed in any file; `menuext.c` adds
it. A menu without items is not shown. Up to 8 own menus. `type = apps` is the older way to
write `type = menu` with `open = apps`.

### How the own menus work

* **Where they live.** phoenix builds side menus from resource ids. The own menus use the
  ids of `dmm_menu.xml` and `recorder_wave_setting_menu.xml`, two menu files that phoenix
  20250418 never opens: they belong to a multimeter and a recorder that these scopes do not
  have, and no phoenix function reads their ids. When the builder opens such a file,
  `util_xml_parser_create` serves `/tmp/dsomod-menuext/NAME_menu.xml`, written from the
  `menu = NAME` items. The stock files are not read or changed, and phoenix would get them
  if it ever asked by itself before an own menu was opened. The ids are found with
  libanolis's `anolis_res_default_get_res_id_by_str(res, "@menu/NAME")` and checked back
  with `anolis_res_default_get_menu_name`.
* **Why two.** `menu_open` does not build a menu again when its id is the one shown
  already. An own menu opened from an own menu, and its Return, take the other id.
* **Opening and Return.** phoenix keeps the id of the menu it shows, and its menu keys use
  it: the Utility key builds Utility again only when the menu shown is not Utility. A menu
  rebuilt with libanolis functions alone would leave that id at Utility's, so the Utility
  key would keep showing Apps and run Utility's value sync on Apps' items. So opening and
  Return go through phoenix's own `menu_open(activity, menu id, sync)` (`0x41e8c`), the
  function phoenix's own sub-menus use. An own menu passes a dsomod sync function (it sets
  the choice items from their state files; phoenix calls it after the build and whenever it
  refreshes the shown menu). Return to Utility passes Utility's id and phoenix's Utility
  sync (`0x6ca50`), as phoenix's Return items in Utility's sub-menus do, so Language, Sound
  and the other values are right again. Return has phoenix's label (`@string/ret`), so
  `menu_open` puts Utility back on the page it was left on, as after phoenix's own Return
  items.
* **Checks.** These are the only two phoenix addresses that `menuext.c` calls. Before the
  first use, an FNV-1a hash of each whole function (396 and 1776 bytes, code and literal
  pool) is compared with phoenix 20250418's. If either differs, or a resource or libanolis
  function is missing, the log says why ("apps: ... no Apps, no System") and the items that
  open own menus are not added; the other items are not affected. The activity passed to
  `menu_open` must hold the side menu that the item is in.
* **Keys while one is shown.** phoenix's menu keys work as from any of its sub-menus:
  Utility builds Utility, Measure builds Measure, and so on. The side menu hides itself
  after 15 s without a key, like the others.

## How it works

phoenix builds every side menu at run time from an XML file under `/dso/app/res/menu/`.
When a screen becomes active, libanolis (phoenix's GUI library) does this:

```text
anolis_activity_auto_set_menu(activity)
  anolis_menu_reset(menu)
  anolis_menu_set_on_options_item_selected(menu, activity's callback)
  activity->on_create_options_menu(activity, menu)
    anolis_menu_builder_build(builder, menu_resid, menu)
      anolis_menu_builder_build_with_rootpath(builder, resid, menu, NULL)
        util_xml_parser_create("res/menu/<name>.xml")      (fopen)
```

The builder numbers the `<item>` elements 1, 2, 3 … in file order. The `@+id/...` names
in the XML are not used. phoenix's selection callback `int cb(activity, item)` switches on
that number. All the calls above go through libanolis's PLT, so a function of the same
name in an `LD_PRELOAD` library (`nograb.so`) runs in between.

`menuext.c` replaces three of them:

* **`util_xml_parser_create`**: while a menu is being built, a menu file that has dsomod
  items is read and written to `/tmp/dsomod-menuext/<name>.xml` with the items added just
  before the last `</menu>`, or, with `after = N`, just before phoenix's own item N + 1
  (counted in file order by `menuxml.h`: every `<item>` and `<sub_menu>` directly in `<menu>`,
  not those inside other items or `<!-- -->` comments). The parser then reads that copy. The file on flash is never changed.
* **`anolis_menu_builder_build_with_rootpath`**: after the build, it looks for the added
  items by number, where the copy put them. It checks that each one has the text it should
  have, sets the shown choice of choice items from their state file, and then renumbers
  them to `0x6d00 + n`. phoenix's items behind an item placed with `after` were numbered
  one up for each such item; they get their stock numbers back (`anolis_menu_item_set_id`),
  so phoenix's callback and its lookups find each one under the number it knows. If the
  count is wrong and all of dsomod's items are at the end, they are taken to be the last ones.
  If an added item is still not where the copy put it, no dsomod item of that menu works, and phoenix's
  items are numbered again by their texts: every item that is not one of dsomod's gets the
  next stock number.
  All phoenix screens share one side menu object, and phoenix looks items up by number
  (`anolis_menu_get_item_by_id`, for example to grey one out). With the high numbers such a
  lookup finds nothing, just as in the stock menu.
* **`anolis_menu_set_on_options_item_selected`**: phoenix's callback is kept and a dsomod
  one is put in front of it. A dsomod item runs its command. Every other item goes to
  phoenix's callback unchanged. phoenix also reads the callback back
  (`anolis_menu_get_on_options_item_selected`) and calls it after a choice in a pop-up
  list. It then gets the dsomod one, which passes the call on.

Only exported libanolis functions are used, found by name in libanolis's symbol table. No
fixed phoenix addresses are involved, so a different phoenix build is not patched blindly.
The one exception is opening and leaving [the own menus](#how-the-own-menus-work), which calls two
phoenix functions after checking their code. The checks and fallbacks are listed under
"Safety" below.

## Adding an item

Items come from `*.menu` files:

* `/usr/share/dsomod/menu.d/`: installed by mods. The file goes in
  `mods/NN-name/rootfs/usr/share/dsomod/menu.d/NN-name.menu`, and the mod's uninstall
  script removes it.
* `/etc/dsomod/menu.d/`: local additions on the scope.

Files are read in name order, first from the first folder and then from the second. Items
appear in that order after phoenix's own items, or with `after = N` after phoenix's N-th
item (several with the same N in load order). The files are read once, when phoenix
starts. Run `dsomod phoenix-restart` after changing them.

```text
# comment
item
menu   = system                     # a menu of dsomod's own (apps, system, ...), or phoenix's menu file (name only)
type   = choose                     # button (default), choose, or menu (opens the own menu in "open =")
text   = Network                    # label, up to 31 characters, no < > & "
units  = Off,On                     # choose: the shown choices (2 to 16, more are left out)
values = 0,1                        # choose: the value of each choice (default: the labels)
state  = /etc/dsomod/network.conf ENABLED   # choose: KEY=VALUE file and key that hold the setting
default = 1                         # choose: the value when the file or the key is missing
nofile = 0                          # choose: optional, the value when the whole file is missing
exec   = /usr/bin/dsomod native network {}   # absolute path; {} = the chosen value
feature = NAME                      # optional: only while the optional feature NAME is on
needs  = generator                  # optional: not on the C models (no signal generator)
after  = 2                          # optional, phoenix's menus: after phoenix's own 2nd item (0: first); default: at the end
```

An item that is incomplete or invalid is skipped, and the reason is written to the log.
That covers a relative `exec`, a `menu` with a `/` in it, a choose item with fewer than 2
units, or a units/values count mismatch.

`needs = generator` leaves the item out when `/cache/system.inf` gives a C model, which has
no signal generator. If the model is not known, the item is there.

`feature = NAME` ties the item to an optional feature
([EXPERIMENTAL.md](EXPERIMENTAL.md)): it is shown only while `FEATURE_NAME=1` is set in
`/etc/dsomod/features.conf` (what `dsomod feature on NAME` writes) or, when that file does
not have the key, in `/etc/dsomod/dsomod.conf`. Without a line in either, only `SPECTRUM`
is on.

### What the command must do

* Return quickly. It runs on phoenix's UI thread, and the screen does not update until it
  ends. After **3 s** it is killed and the toast says "dsomod: command timed out". Start
  longer work in the background.
* Do not use SCPI, and do not wait for a process that does. phoenix's SCPI, as
  `dsomod scpi`, the web page and the network use it, needs phoenix's event lock
  (`pscpi.c`), and the UI thread does not let go of it while it waits for the command. In
  the emulator a test button running `dsomod scpi :TIMebase:SCALe?`, which takes about
  0.25 s from the console, timed out. Start such work in a detached process, as Quick
  Save and Bode Plot do.
* Print **one line of up to about 60 characters**. The output becomes phoenix's own toast
  message (`anolis_make_toast`). The toast draws one line, and for text with a line break
  it shows nothing at all, so `menuext.c` joins lines with ` | `. Longer text is cut off.
* A message of one or two characters is shown in brackets (`[2]`): a single character from
  a menu item made `anolis_make_msg` loop for ever, because it measures the box at font
  size 18 and counts the lines at the size of the moment.
  libanolis closes a toast after 1 s (`anolis_make_msg` ends with
  `anolis_dialog_quit(toast, 1000)`), phoenix's own as well; for dsomod's toasts
  `menuext.c` makes that 2 s plus 40 ms a character, 2.5 to 5 s, so an address or a
  result can be read. phoenix's own toasts keep their second. Keys work while one is
  shown.
* It runs without a shell. The `exec` line is split at spaces, and there is no quoting.
  `LD_PRELOAD` is removed from its environment, stdin is `/dev/null`, and stdout and
  stderr both go to the toast.
* For a choose item, it gets the new value through `{}`. After it ends, the item shows
  what the state file now says. If the command refused the change, the item goes back to
  the old choice. The other choice items of the same menu are read again too, so a
  command may change their state (Arb Slot sets what Arb Shape shows).
* Anything else may change the state file too: the console, the web page, SCPI, or a job
  that ends by itself. The item shown follows it within about a second, without being
  told ([below](#when-a-setting-changes-elsewhere)).

`dsomod native ...` ([native.c](../workspace/custom_fw/src/dsomod/native.c)) holds the
commands of the current items. New built-in commands belong there.

### When a setting changes elsewhere

A choice item shows what its state file says. phoenix keeps the menu it shows, so a
change made somewhere else must reach the item that is already on the screen. Earlier,
only the jobs that call `menu_sync()` (Ext Module, Segments, Plugin Meas) did that. The
other items showed the old value until the menu was built again:

| Item (menu) | State file | Changed elsewhere by |
|---|---|---|
| Network (Utility) | `/etc/dsomod/network.conf` `ENABLED` | `dsomod-net enable` / `disable` on the console |
| Web Server (Utility) | `/etc/dsomod/network.conf` `WEB` | `dsomod-net web 0` / `web 1` on the console, the dsomod menu → Network, a new `dsomod_wifi.txt` |
| Theme, Wave Look, Grid Style, Effects, Renderer (Display) | `/etc/dsomod/theme.conf` | `dsomod theme ...` on the console |
| Bode Plot (Wave Gen, Apps) | `/tmp/dsomod-bode.state` `SHOWN` | a sweep that is cancelled or fails, the console |
| Bode Range, Curve R (Wave Gen) | `bode.conf` `RANGE`, `curve.conf` `R` | the console |
| Curve Tracer (Wave Gen) | `/tmp/dsomod-curve.state` `SHOWN` | the tracer ending by itself, the console |
| Arb Slot, Arb Shape (Wave Gen) | `/etc/dsomod/arb.conf` | an upload into the current slot (web page, `dsomod arb`) |
| Harmonics (Math, Math FFT, Apps) | `/tmp/dsomod-harm.state` `SOURCE` | the console |
| Logger, Log Every (Measure, Apps) | `logger.state` `RUNNING`, `logger.conf` `EVERY` | the logger ending by itself (a write error), the console |
| On V/div (Trigger, Edge) | `/etc/dsomod/trigger.conf` `VDIV` | `dsomod trig vdiv` on the console |
| Auto Level, Sensitivity (Trigger, Edge) | `/etc/dsomod/trigger.conf` `AUTOLEVEL`, `SENS` | `dsomod trig autolevel`, `dsomod trig sens` on the console |

Now `nograb.so` reads the state file of every choice item of the menu shown about once a
second. An item whose file now gives another choice than at the last read shows the new
one, and the menu is drawn again (`anolis_widget_invalidate`, as phoenix does after it sets
a choice itself). Nothing that writes a state file needs to tell anyone. An item whose
file did not change is left alone, so a choice the user is making in the item's pop-up
list is not undone. A value that is not one of the item's values shows the first choice,
as when the menu is built.

`menu_sync()` (it creates `/tmp/dsomod-menusync`) still works: within about a second every
choice item shows its file's choice again, changed or not.

The check runs from phoenix's frame drawing (`phook.c` calls it for every frame). phoenix
keeps drawing with the scope stopped: in the emulator, with the scope stopped, items followed
their files within about a second.

The side menu hides itself after 15 s without a key. An item of the hidden menu follows
its file too, and the menu is not shown again by it: the next key shows the new value.

Tested in the emulator only, at a host load of about 16 (`menu_state.py`, below): Network
switched with `dsomod-net` and Log Every set on the console while Utility and Measure were
shown, with the scope running and stopped. The same test with the `nograb.so` from before
this change fails every "follows" check. By hand, with Utility on its Network page:
the item went from Off to On on the screen, with no key pressed, when `network.conf` was
changed on the console; with the menu hidden, it stayed hidden, and the next key showed
the new value.

### Messages from other programs

Programs that are not a menu command can show a message too: `dsomod toast 'TEXT'`, or
write the text to a file and rename it to `/tmp/dsomod-toast` (so phoenix never reads half
of it). `nograb.so` checks for the file about once a second, from 8 s after phoenix drew
its first frame (also while the scope is stopped), shows it as phoenix's toast (line breaks
become ` | `) and deletes it. A new file replaces one that has not been shown yet. Until
0.9.0, `dsomod toast` read the wrong argument and posted nothing (exit status 2); the
watchdog and Quick Save were not affected. The watchdog and Quick Save use it.

Until 0.9.0 such a toast, like phoenix's own, closed after 1 s: in copies of `/dev/fb0`
made in the guest it was seen for about a second and then the wave area was drawn again
where it had been. With the longer delay above, a 24-character message stayed about 3 s
and a 67-character one about 5 s (emulator, copies about 0.3 s apart).

## How phoenix treats the items

These were seen in the emulator. They are phoenix's own behaviour, the same as for its own
items:

* **The first press on an Off/On item only selects it** (it turns purple). The next press
  changes the value and runs the command. Button items act on the first press.
* **A choice item with three values or more opens a list** (since 0.12.0, [below](#lists)).
* One item of a menu is selected (purple). After phoenix starts it is the first item
  (Language in Utility). Pressing its F key again changes it: Language
  opens its list (before 0.12.0: the next language).
* Utility opened with Display → Utility started on page 1 in every test. phoenix also
  has a call that puts a menu on a given page (`anolis_menu_turn_page_num`); with
  `NATIVE_MENU_DEBUG=1` the shim logs the page after that call and after every `page`
  key.
* Keys pressed while a toast message was still shown sometimes did not rebuild the menu.
  phoenix then showed page 1 without any of the calls above. Wait for the toast to go
  away (dsomod's last 2.5 to 5 s; the tests wait 6 s).
* Each menu key opens its own file. Utility opens `utility_menu.xml`, and Save/Recall
  opens `sr_menu.xml`. The Display key opened `utility_disp_menu.xml` in the test log. Use `NATIVE_MENU_DEBUG=1` to see which
  file a key opens before choosing the `menu =` value.
* The side menu hides itself after a while. When it is hidden, the V0 knob moves the
  trigger level.

### Lists

phoenix has two kinds of items with several values. Coupling and Probe open a list beside
the menu; the others step to the next value at every press, which was meant for Off/On.
dsomod's items have up to 16 values, and each step ran a command: nine presses and nine
restarts of phoenix to reach the last theme. Since 0.12.0 every item with three values or
more opens phoenix's own kind of list, dsomod's and phoenix's Language alike:

| Key | What it does |
|---|---|
| the item's F key | opens the list, with the mark on the present value; again: one value down |
| V0 knob | moves the mark; nothing changes yet |
| V0 knob pressed | takes the marked value and closes the list |
| any other key | closes the list, nothing changes |

The marked row is a bar in the theme's accent colour. phoenix closes a list 3 s after the
last key; dsomod's lists, which are longer, stay for 10 s. The knob moves the mark in the
same direction as in phoenix's own lists: clockwise is up.

With a [USB mouse](USB_INPUT.md#mouse) a click on a value takes it, in both kinds of list.

In phoenix's own lists (Coupling, Probe) the value follows the knob at once, as before.
Items with two values keep the second press. `menu.d` files need nothing new: `type =
choose` is enough. Code: `plist.c`; the functions of libanolis it relies on are compared
first, and with any other libanolis the items step as they did.

phoenix 20250418 has 113 menu files. `utility_menu.xml` is covered by the regression
test, and `sr_menu.xml` was tested by hand. The
others are built the same way, but each needs its own test before a mod relies on it. A
menu whose screen greys out items by number, or that rebuilds itself while it is shown,
may behave differently.

## Settings and debugging

`/etc/dsomod/dsomod.conf`:

| Setting | Effect |
|---|---|
| `NATIVE_MENU=0` | no dsomod items in any phoenix menu: every menu stays stock (after `dsomod phoenix-restart`) |
| `NATIVE_MENU_DEBUG=1` | logs every menu file phoenix opens, the item count, the page shown, phoenix changing the state of a dsomod item, and an item shown following its state file (`state: Network = Off`) |
| `FEATURE_<NAME>=1` | turns on items that have `feature = <NAME>`, when `/etc/dsomod/features.conf` does not set it ([EXPERIMENTAL.md](EXPERIMENTAL.md#turning-a-feature-on)) |

The log is `/tmp/dsomod-menuext/log`, kept below 32 KB. Each command run is logged as
`utility_menu.xml / Network = 1: exit 0`.

`dsomod phoenix-restart` stops and starts phoenix. It is needed after changing menu files
or these settings.

## Safety

* Only runs inside `/dso/app/phoenix`. Commands that phoenix starts inherit `LD_PRELOAD`,
  but in those processes the code does nothing.
* If one of the libanolis functions it needs is missing, everything stays off ("libanolis
  functions missing: off").
* A menu file without `</menu>`, a merged copy that does not open, an unexpected item
  count, or an item whose text is not the expected one leaves that menu as phoenix built
  it. In the last case the dsomod items are present but do nothing, and the log says why.
* The stock menu files are never written. Removing the `.menu` files, `NATIVE_MENU=0` or
  uninstalling 60-dsomod gives back phoenix's own menus.
* The Apps menu calls two phoenix functions by address, each checked byte for byte (a hash
  of the whole function) before the first call; with any other phoenix, or without the
  resources it needs, the Apps item is left out and the log says why. Return and phoenix's
  own menu keys leave Apps the way they leave phoenix's sub-menus.
* At most 159 items (dsomod's own are 82, or 93 with every optional feature on; the
  rest are for mods and [plugins](PLUGINS.md)) and 16 menus with dsomod callbacks. Beyond
  that, a menu stays stock. Before 0.10.0 the limit was 64, and the Spectrum Analyzer's
  items went over it: Network, Net Info, Time Sync and the Apps menu were then missing.
* At most 16 choices in an item: libanolis's item has room for 16, and it does not check
  the index when it writes a choice's text.

## Testing

In the suniv emulator ([emulator.md](emulator.md)), with the dsomod package installed in
the emulated NAND:

```bash
cd workspace/custom_fw/emu
podman exec dsomod-suniv python3 suniv/tests/native_menu.py
```

The test uses only the emulated front panel and the log. It checks that:

* the items load and bind to the Utility menu after phoenix's eight;
* every button runs its command;
* Network switches the setting and back;
* phoenix's own Pass/Fail sub-menu still opens;
* `NATIVE_MENU=0` leaves the menu stock.

The Apps menu has its own test:

```bash
podman exec dsomod-suniv python3 suniv/tests/apps_menu.py
```

It checks that phoenix's code and resources are as expected ("apps: on"), that Apps opens
with every item bound and Return last, that Quick Save runs, that Log Every and Harmonics
change their state files and Math's Harmonics then shows the same choice, that Return
goes back to Utility on the page with Apps, and that the Utility and Measure keys build
their own menus while Apps is shown. It does not press Logic Analyzer or dsomod (both stop
phoenix) and does not switch Bode Plot or Logger.

A third test checks that the items shown follow their state files:

```bash
podman exec dsomod-suniv python3 suniv/tests/menu_state.py
```

With Utility shown it switches Network with `dsomod-net` on the console (not through the
menu) and back, with Measure shown it sets Log Every on the console and back, and then it
does the Network part again with the scope stopped and checks that a `dsomod toast`
message is taken. Each step waits for the shim's `state: ...` log line. Keys are held
300 ms (`KEY_HOLD`): with the host busy, phoenix lost the panel's 100 ms presses now and
then, in this test and in `apps_menu.py`.

A fourth one presses items that show a message, one after the other for a minute a round,
and looks whether phoenix lives ([why](PHOENIX_HOOKS.md#two-threads-phook_uih)):

```bash
podman exec dsomod-suniv python3 -u suniv/tests/menu_stress.py
```

The Network parts need `/etc/dsomod/network.conf`, which a fresh install does not have;
the tests skip them without it. Make it the way a user does, with `dsomod-net import` and a
`dsomod_wifi.txt` (`MODE=client` is enough in the emulator). `native_menu.py` presses the
Network item until the menu log shows a run, up to three times (10 s each): with the host
busy, presses on it were lost in both runs of 2026-12-10 (two in a row in one of them).

Last run (2026-12-10, emulator instance 3 with the current image from
[emulator.md](emulator.md#one-current-image-for-every-instance), host load 1.3 to 4.9):
`native_menu.py` 13 of 13 checks, `apps_menu.py` all checks, `menu_state.py` 10 of 10, the
Network parts included.

The tests put the settings back at the end. On a real scope, check the same things by hand
before trusting an item. The emulator does not prove that the real panel behaves the same.
