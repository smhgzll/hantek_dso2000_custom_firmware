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
(`dsomod native ...`). Test:
[`emu/suniv/tests/native_menu.py`](../workspace/custom_fw/emu/suniv/tests/native_menu.py).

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
| Utility (page 2) | `dsomod` | button | opens the dsomod menu (phoenix stops; on exit the scope reboots or phoenix starts again) | 60-dsomod |
| Utility (page 2) | `USB Devices` | button | lists the USB devices on the front port, in one line, and counts USB errors in the kernel log | 60-dsomod |
| Utility (page 3) | `Flash Health` | button | NAND bad blocks, ECC errors since boot, highest erase count | 60-dsomod |
| Utility (page 3) | `Gen Cal` | button | the signal generator's calibration coefficients and whether the file and the EEPROM agree; only reads ([GENCAL.md](GENCAL.md)) | 60-dsomod |
| Utility (page 3) | `Network` | choice Off/On | turns the network service off or on (`dsomod-net disable/enable`) | 70-network |
| Utility (page 3) | `Net Info` | button | network state, address, web page, SSH, in one line | 70-network |
| Utility (page 3) | `Time Sync` | button | sets the clock from NTP now; a second message gives the result. Needs `NTP=1` and a WiFi or wired connection; otherwise it says what is missing ([NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#time-from-ntp-phase-3-050)) | 70-network |
| Save/Recall | `Quick Save` | button | writes the waveform record to the USB stick in the background; a second message says when it is done ([QUICK_FETCH.md](QUICK_FETCH.md)) | 60-dsomod |
| Decode (each type, last page) | `Logic Analyzer` | button | opens the USB logic analyzer screen (phoenix stops while it is open and starts again when it closes; [LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) | 60-dsomod |
| Measure (page 2) | `Logger` | choice Off/On | writes the measurements on the screen to a CSV file on the USB stick; the overlay shows the file and the rows ([LOGGER.md](LOGGER.md)) | 60-dsomod |
| Measure (page 2) | `Log Every` | choice 1 s … 60 s | time between the logger's rows | 60-dsomod |
| Wave Gen (page 2) | `Bode Plot` | choice Off/On | sweeps the signal generator and plots the gain and phase of CH2 against CH1 in the wave area; Off cancels a sweep or takes the plot away ([BODE.md](BODE.md)) | 60-dsomod |
| Wave Gen (page 3) | `Arb Slot` | choice ARB1–ARB4 | the arbitrary waveform slot the next three items write; the message says what it holds ([AWG.md](AWG.md)) | 60-dsomod |
| Wave Gen (page 3) | `Arb Shape` | choice `-` and 12 shapes | writes the shape into the slot 1.2 s after the last press and sets Wave to it | 60-dsomod |
| Wave Gen (page 3) | `CH1 to Arb` | button | one period of CH1 into the slot; the generator's frequency, amplitude and offset follow CH1 | 60-dsomod |
| Wave Gen (page 3) | `USB to Arb` | button | `arbN.csv` from the USB stick into the slot | 60-dsomod |
| Wave Gen (page 3) | `Bode Range` | choice 100-100k, 10-10k, 1k-1M, 10-1M | the Bode sweep's frequencies (Hz) | 60-dsomod |
| Math (page 2) | `Harmonics` | choice Off/CH1/CH2 | THD, THD+N and the harmonics 2–10 of a channel, live in a box at the top left of the wave area ([HARMONICS.md](HARMONICS.md)) | 60-dsomod |
| Math with operator FFT (page 3) | `Harmonics` | choice Off/CH1/CH2 | the same item and setting: with FFT, phoenix uses another menu file | 60-dsomod |
| Display (page 2) | `Theme` | choice Stock and 9 themes | picks the display theme; phoenix restarts (about 10 s) ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)) | 60-dsomod |
| Display (page 2) | `Wave Look` | choice Theme/Classic/Soft/Glow/Phosphor | how traces are drawn, live | 60-dsomod |
| Display (page 2) | `Grid Style` | choice Theme, Stock and 8 styles | the graticule, live | 60-dsomod |
| Display (page 2) | `Effects` | choice Balanced/Fast/Quality | how much drawing time the trace effects may take ([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md)) | 60-dsomod |
| Display (page 3) | `Renderer` | choice Theme/dsomod/Stock | who draws traces, text and cards: dsomod's engine or phoenix, live ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)) | 60-dsomod |

phoenix's own Utility items keep their places on page 1 and page 2. Save/Recall has two
items of its own (Save, Recall); Quick Save is the third. phoenix's Decode menu has one
menu file per decode type (`trig_decode_uart_menu.xml`, `_lin_`, `_can_`, `_spi_`,
`_iic_`), so Logic Analyzer is listed five times in `60-dsomod.menu`; it is the last item
of each. phoenix's Measure menu has eight items (Source, Type, DVM, Statistics, Clear All;
All Measure, Settings, Gate); Logger and Log Every fill its second page. phoenix's Wave
Gen menu has eight (Wave, Frequency, Amplitude, Offset, Recall; Duty, Impedance,
Modulation); Bode Plot is the last item of its second page. The third page holds Arb Slot,
Arb Shape, CH1 to Arb, USB to Arb and Bode Range. Wave Gen opens on the page it was left on. phoenix's Math menu has five items
(Operator, Source 1, Source 2, Offset, Scale), so Harmonics is alone on page 2. With the
FFT operator, phoenix shows another menu file with ten items (Operator, Source, Center,
Span, Ref Level; Scale, Vertical Units, Window, Show-Only, AutoScale), and Harmonics is
alone on its page 3. Both Harmonics items read and write the same state file, so they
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
| Decode | `trig_decode_<type>_menu.xml`, one per decode type |
| Wave Gen | `dds_menu.xml` |
| Math | `math_menu.xml` (operators + − × ÷); `math_fft_menu.xml` when the operator is FFT |

`NATIVE_MENU_DEBUG=1` logs each menu file phoenix opens; check there before adding an item
to a menu that is not in this table.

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
  before the last `</menu>`. The parser then reads that copy. phoenix's items keep their
  numbers, and the dsomod items get the numbers after them. The file on flash is never
  changed.
* **`anolis_menu_builder_build_with_rootpath`**: after the build, it looks for the added
  items by number. It checks that each one has the text it should have, sets the shown
  choice of choice items from their state file, and then renumbers them to `0x6d00 + n`.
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
The checks and fallbacks are listed under "Safety" below.

## Adding an item

Items come from `*.menu` files:

* `/usr/share/dsomod/menu.d/`: installed by mods. The file goes in
  `mods/NN-name/rootfs/usr/share/dsomod/menu.d/NN-name.menu`, and the mod's uninstall
  script removes it.
* `/etc/dsomod/menu.d/`: local additions on the scope.

Files are read in name order, first from the first folder and then from the second. Items
appear in that order after phoenix's own items. The files are read once, when phoenix
starts. Run `dsomod phoenix-restart` after changing them.

```text
# comment
item
menu   = utility_menu.xml           # the phoenix menu file (name only)
type   = choose                     # button (default) or choose
text   = Network                    # label, up to 31 characters, no < > & "
units  = Off,On                     # choose: the shown choices (2 to 16)
values = 0,1                        # choose: the value of each choice (default: the labels)
state  = /etc/dsomod/network.conf ENABLED   # choose: KEY=VALUE file and key that hold the setting
default = 1                         # choose: the value when the key is missing
exec   = /usr/bin/dsomod native network {}   # absolute path; {} = the chosen value
feature = NAME                      # optional: only while the experimental feature NAME is on
```

An item that is incomplete or invalid is skipped, and the reason is written to the log.
That covers a relative `exec`, a `menu` with a `/` in it, a choose item with fewer than 2
units, or a units/values count mismatch.

`feature = NAME` ties the item to an experimental feature
([EXPERIMENTAL.md](EXPERIMENTAL.md)): it is shown only while `FEATURE_NAME=1` is set in
`/etc/dsomod/features.conf` (what `dsomod feature on NAME` writes) or, when that file does
not have the key, in `/etc/dsomod/dsomod.conf`.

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
* It runs without a shell. The `exec` line is split at spaces, and there is no quoting.
  `LD_PRELOAD` is removed from its environment, stdin is `/dev/null`, and stdout and
  stderr both go to the toast.
* For a choose item, it gets the new value through `{}`. After it ends, the item shows
  what the state file now says. If the command refused the change, the item goes back to
  the old choice. The other choice items of the same menu are read again too, so a
  command may change their state (Arb Slot sets what Arb Shape shows).
* A background job that changes a state file by itself (a capture that ends), or a
  command from the web page or the console that turns an item's job on or off, calls
  `menu_sync()`: it creates `/tmp/dsomod-menusync`, and within about a second every
  choice item already built shows its state file's choice again. A menu whose item
  changed is drawn again (`anolis_widget_invalidate` on the menu, as phoenix does after
  it sets a choice itself), so an open menu shows it at once.

`dsomod native ...` ([native.c](../workspace/custom_fw/src/dsomod/native.c)) holds the
commands of the current items. New built-in commands belong there.

### Messages from other programs

Programs that are not a menu command can show a message too: `dsomod toast 'TEXT'`, or
write the text to a file and rename it to `/tmp/dsomod-toast` (so phoenix never reads half
of it). `nograb.so` checks for the file about once a second, from 8 s after phoenix drew
its first frame, shows it as phoenix's toast (line breaks become ` | `) and deletes it. A new file
replaces one that has not been shown yet. The watchdog and Quick Save use it.

## How phoenix treats the items

These were seen in the emulator. They are phoenix's own behaviour, the same as for its own
items:

* **The first press on a choice item only selects it** (it turns purple). The next press
  changes the value and runs the command. Button items act on the first press.
* One item of a menu is selected (purple). After phoenix starts it is the first item
  (Language in Utility). Pressing its F key again changes it: Language steps to the
  next language.
* Utility opened with Display → Utility started on page 1 in every test. phoenix also
  has a call that puts a menu on a given page (`anolis_menu_turn_page_num`); with
  `NATIVE_MENU_DEBUG=1` the shim logs the page after that call and after every `page`
  key.
* Keys pressed while a toast message was still shown sometimes did not rebuild the menu.
  phoenix then showed page 1 without any of the calls above. Wait for the toast to go
  away.
* Each menu key opens its own file. Utility opens `utility_menu.xml`, and Save/Recall
  opens `sr_menu.xml`. The Display key opened `utility_disp_menu.xml` in the test log. Use `NATIVE_MENU_DEBUG=1` to see which
  file a key opens before choosing the `menu =` value.
* The side menu hides itself after a while. When it is hidden, the V0 knob moves the
  trigger level.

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
| `NATIVE_MENU_DEBUG=1` | logs every menu file phoenix opens, the item count, the page shown and phoenix changing the state of a dsomod item |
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
* At most 64 items (dsomod's own are about 30; the rest are for mods and
  [plugins](PLUGINS.md)) and 16 menus with dsomod callbacks. Beyond that, a menu stays
  stock.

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

It puts the settings back at the end. On a real scope, check the same things by hand
before trusting an item. The emulator does not prove that the real panel behaves the same.
