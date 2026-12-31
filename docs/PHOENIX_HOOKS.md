# Hooks into phoenix

`phoenix` is Hantek's scope application (`/dso/app/phoenix`). Its GUI library is
`libanolis` (`/dso/lib/libanolis.so.0`). dsomod does not change either file on flash. All
its changes happen in memory, from `nograb.so`, which the 60-dsomod mod loads into phoenix
with `LD_PRELOAD`. The install adds two lines to `/dso/app/app`, the script that starts
phoenix, and the uninstall removes them.

This page lists every hook and what protects it.

## What dsomod was built against

| File | From | SHA-256 |
|---|---|---|
| `/dso/app/phoenix` | official update 20250418 | `bae89011b8b9b7061caa798e39adb87e304f5cc036166dec68d7eade8c1fa856` |
| `/dso/lib/libanolis.so.0.0.0` | official update 20250418 | `272745a70c1263fae0354a754599c89d6940c0e1d2371a97cf1a7462ec8412c6` |

The main dsomod package installs this phoenix and libanolis. Hooks that use fixed
addresses check phoenix's code at those addresses first. With any other build they do
nothing (see the tables). Hooks that only use exported function names work as long as
those functions exist and behave the same.

## Kinds of hook

1. **Interposed functions**: `nograb.so` exports a function with the same name as one in
   libanolis or libc. phoenix and libanolis call it through the PLT, so the dsomod
   function runs first. It finds the real one in libanolis's own `DT_HASH` symbol table
   (`phook_real_fn`) and calls it. `dlsym` is not used: the build container's glibc would
   tie it to `GLIBC_2.34`, and the scope has 2.23.
2. **Code patches**: four phoenix functions are replaced by a jump, after every word of
   their code has been compared with the expected code.
3. **Calls into phoenix**: the SCPI thread calls phoenix functions at fixed addresses,
   after checking the instructions and literals it relies on.
4. **Model listeners**: `ptrig.c` adds a listener to one of phoenix's own model event
   lists, so phoenix calls it after its own listeners when a setting changes
   ([below](#model-listener-ptrigc)).

`nograb.so` checks `/proc/self/exe` when it loads. In any process other than
`/dso/app/phoenix` it does nothing. Programs started by phoenix inherit `LD_PRELOAD`,
and this check keeps the hooks out of them.

**Safe mode.** If `/tmp/dsomod-safe-mode` exists when phoenix starts, `nograb.so` turns
off every hook except the keypad fixes (`EVIOCGRAB`, [one key at a
time](#lost-keys-and-the-settings-save-pkeyc)) and the message file. The watchdog
creates it after phoenix died quickly twice in a row after a restart, and deletes it at
the next boot. It rules dsomod's hooks out as the cause of the crashes.

## Interposed functions

| Function | File | What dsomod does | Off when |
|---|---|---|---|
| `ioctl` | nograb.c | `EVIOCGRAB` returns 0 without grabbing the keypad. Everything else goes to the kernel; afterwards phoenix's FPGA transfers (`SPI_IOC_MESSAGE(1)`) are sent on, the register reads in two parts ([why](FPGA_INTERFACE.md#the-first-bits-of-a-register-read), `pgpio_split()` in pgpio.c), and shown to pla.c, which counts the arms of the next capture (`A8 7F`) and the reads of a capture (`A1`) for the D0–D7 lanes' EXT sync ([below](#ext-sync-phoenixs-frame-queue)) | never (needed for the menu hotkey); pla.c: safe mode |
| `read`, `select` | pspec.c, pkey.c | on the front panel's file only: phoenix gets one press, one release or one knob's steps per read ([below](#lost-keys-and-the-settings-save-pkeyc)); while the spectrum screen is on, the keys it uses go to it. Every other file: straight to the kernel | never |
| `anolis_wave_plot_create` | phook.c | sets the grid color on each new wave area (white with a theme's grid style, which ptheme.c then colours) | no `GRID=` in colors.conf and no theme |
| `anolis_wave_plot_backgroud` | phook.c | paints the black pixels of the wave background with `BG`, or with a theme redraws the background picture (`plot + 0xb0`: gradient, grid style; ptheme.c `theme_bg()`) once per new picture; reads theme.conf's live settings; starts the SCPI thread once; looks about once a second whether `/tmp/dsomod-toast` or a menu's choice is waiting (`menuext_tick()`) | no `BG=` and no theme; SCPI: checks below; the toast file is read even in safe mode |
| `util_timer_manager_run` | phook.c | after phoenix's own timers: shows the messages, sets the menus' choices, repaints the clock, the network sign and the record bar, when the line above has asked for it ([two threads](#two-threads-phook_uih)) | never; not called = the line above does it itself |
| `anolis_wave_plot_backgroud`, `anolis_wave_plot_foregroud`, `anolis_wave_plot_get_canvas_pixcels_rgb565` | pcopy.c | the main wave area only: the background goes back into the frame (`plot + 0xac`) and the frame to the screen in the tiles that changed. The panels (list at `plot + 0x260`: shown `+0x20`, x `+0x24`, y `+0x28`, picture `+0x2c`, next `+0x34`) say where they are drawn ([PERFORMANCE.md](PERFORMANCE.md#only-what-changed-is-copied-pcopyc)) | the FNV-1a hashes of the three functions (`0x5ee4c`, 56 bytes; `0x5ee84`, 600; `0x5f608`, 128) differ; `/tmp/dsomod-copy-whole`; the Zoom view's plot |
| `anolis_wave_plot_foregroud` | povl.c | before phoenix's own call: the theme's trace effects on libanolis's traces (soft, glow, phosphor; ptheme.c `theme_fx()`, renderer Stock only). After it: draws dsomod's overlay (text boxes, graphs: `overlay.h`) into the wave area's RGB565 frame, `plot + 0xac`, before phoenix copies it to the screen | no live overlay panel; libanolis check below fails; plot smaller than 400 × 200 |
| `anolis_mmap_create` | phook.c | recolors channel pictures in `res_drawable.bin` while it is mapped, and with a theme the menu, badge and logo pictures (ptheme.c `theme_picture()`); remembers where each known picture is (for pui.c) | no channel color set and no theme |
| `anolis_picture_create_with_file` | phook.c | recolors channel pictures loaded from `res/drawable/*.ico`; with a theme recolours the others (`theme_picture()`); records each picture's name for pui.c | recolouring: no channel color set and no theme |
| `anolis_picture_create_with_res` | phook.c | records the name of each picture made from `res_drawable.bin` (the key is its name) | never changes the picture |
| `anolis_res_default_get_drawable` | phook.c | remembers where each named drawable is, so pui.c can recognise copies the window builder makes by their pixels | never changes the drawable |
| `anolis_paint_set_fg_color`, `anolis_paint_set_bg_color`, `anolis_widget_set_text_color`, `anolis_widget_set_bg_color` | ptheme.c | swaps phoenix's fixed stock colours (exact values only) for the theme's | no theme |
| `anolis_wave_plot_set_grid_color`, `anolis_wave_plot_grid`, `anolis_wave_plot_grid_color` | ptheme.c | phoenix's FFT view: it sets the plot's grid colour to a fixed blue, draws its dB grid with `anolis_wave_plot_grid` (libanolis: plain pixels in the colour's hue at the brightness in the grid settings' first word) and writes the dB/frequency labels in `anolis_wave_plot_grid_color`, then sets the old colour back. With a theme, the grid is drawn in the theme's colour at the time graticule's brightness, and the labels get the theme's dim text colour. Under the spectrum screen the grid is left out, and since phoenix still writes the labels into the frame, the analyzer's picture is copied again in that frame (`pcover_spoil()`) | no theme, or any grid colour other than phoenix's FFT blue |
| `anolis_picture_draw_dotted_line`, `anolis_picture_draw_dotted_line_with_interval` | ptheme.c | remembers the dashed-line pictures phoenix makes once for its cursor lines and trigger level lines; just before the wave plot draws its panels (the foreground hook) their dashes get the theme's colours: a line exactly as wide or high as the plot is a cursor (text colour), a horizontal one within 32 pixels of the plot's width a trigger line (accent). phoenix paints the cursor dashes white again when it moves them, so this runs every frame (a few thousand pixels) | no theme |
| `anolis_get_wave_plot_persistence_color_by_chn` | ptheme.c | Display > Persist's earlier traces: the channel colour mixed towards the theme's background | no theme, or the channel's colour not in the theme |
| `anolis_wave_plot_waves` | pwave.c | draws the same samples anti-aliased, and leaves libanolis's numbers in the plot as its own drawing would; with Persist on or a dot callback libanolis draws into a scratch frame first ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md#traces-pwavec)) | renderer Stock; XY mode, a draw callback, extra display-type parameters: that frame |
| `on_event_menu_item_choose_button`, `on_paint_menu_item_choose_button` | plist.c | an item with three values or more opens phoenix's list in place of stepping ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#lists)) | items with two values; libanolis's functions not as expected |
| `on_event_menu_item_radio` | plist.c | phoenix's own lists: when a value was clicked with the mouse, the next step of the knob goes to that value ([below](#the-mouse-pointer-pptrc)) | always passes through without a click; libanolis's functions not as expected |
| `anolis_wave_data_interpolate` | palign.c | draws the points between the samples. Called with the block at `0x98dcc8` for the 8 samples at the trigger (`0x995aa0`): the place of the crossing is worked out and the first point set to the level, so that phoenix moves nothing. Called with `0x98dcac` for the channels: they start at that place (1/400 sample), and their points are written over with ones made from 16 samples; libanolis's function still runs for the rest of what it sets. The weights `Sa_l`, `Sa_r` in libanolis are replaced in memory | the checks of `place` ([below](#what-is-checked)); `PLACE=stock` in `trigger.conf` puts the old weights back |
| `util_thread_wait_if_pause_begain`, `anolis_async_task_wait_if_pause_begain`, `usleep` | ppace.c | for phoenix's acquisition and drawing threads only, `usleep` only for two calls (by their return addresses): even frames ([PERFORMANCE.md](PERFORMANCE.md#even-frames)) | `PACE=stock`; the code around the two waits not as expected; every other thread and call passes through |
| `anolis_async_task_publish_progress`, `anolis_async_task_pause` | ppace.c | for phoenix's drawing task only (pointer at `0xea878`): a refresh asked for while the task is paused (its word at `0x20`), which libanolis drops, is kept and asked for when the pause ends. 3, 5 and 6 become 6 (markers and both boxes), 9 stays 9 (everything). `dsomod report`: `refresh` | the numbers' compares at `0x2b968`–`0x2b988` or the first words of the two functions not as expected; other numbers and tasks pass through |
| `anolis_wave_plot_persist_reset` | pwave.c | clears dsomod's persistence with phoenix's | always passes through |
| `anolis_wave_plot_get_canvas_pixcels_rgb565` | pla.c | before phoenix's copy of the wave area to the screen: draws the logic analyzer's D0–D7 lanes into the plot's RGB565 frame, once per frame ([below](#d0d7-lanes-plac)). pptr.c puts the mouse pointer into that frame for each copy ([below](#the-mouse-pointer-pptrc)) | no lanes process running; the copy function's or phoenix's getters' checks fail; XY mode; plot smaller than 400 × 300 or wider than 1024; safe mode |
| `anolis_canvas_draw_string_ex` | ptext.c | draws the string anti-aliased with dsomod's faces ([FONTS.md](FONTS.md)), into the canvas or the wave plot's RGB565 frame; pui.c picks the colour or a card | renderer Stock; another font, a line break inside the string (one at its end is dropped), a character the faces lack, a canvas with another draw-one-byte function |
| `anolis_canvas_get_extent` | ptext.c | the width of a string in dsomod's face, so phoenix centres and aligns for it | as above |
| `anolis_canvas_get_char_extent` | ptext.c | the width of one character in dsomod's face, so libanolis breaks toast, dialog and text view lines for it | as above |
| `anolis_canvas_draw_picture` | pui.c | known pictures (channel and generator boxes, state badge, H/D/T, waveform icons, readout boxes) are drawn as cards and badges | renderer Stock, theme `ui = stock`, a picture pui.c does not know |
| `anolis_canvas_draw_rect` | pui.c | fills inside the status and bottom bars get the theme's gradient, fills inside a card the card; a dialog's background (a fill of exactly its window's clip) becomes a card, its square border is left out | as above |
| `anolis_canvas_draw_round_rect` | pui.c | the delay/offset popup's box (its 100 × 28 panel) becomes a translucent pill | as above |
| `anolis_canvas_draw_arc_border_fill`, `anolis_canvas_draw_arc_border_fill2`, `anolis_canvas_draw_arc_border` | pui.c | inside a dialog: the dialog's own ones are left out, a row across the top becomes the title band, others sunken tracks | as above; outside dialogs always passes through |
| `anolis_canvas_draw_90d_arc_fill` | pui.c | the marked row of a list: the four black quarters that round phoenix's purple bar are left out, and the row becomes a rounded bar in the theme's accent | as above; a bar of another colour, outside dialogs |
| `anolis_canvas_draw_round_rect_ex`, `anolis_canvas_draw_bg_image`, `anolis_canvas_draw_linear` | pui.c | only logged with `/tmp/dsomod-draw-debug` | always passes through |
| `anolis_picture_fill`, `anolis_picture_create` | pfast.c | the same pictures, filled eight pixels at a time in place of one `memcpy` call per pixel ([PERFORMANCE.md](PERFORMANCE.md#what-phoenix-wasted)) | libanolis's own results on a small picture not as expected; safe mode |
| `anolis_window_update` | pui.c, pdirt.c | paints only the parts of phoenix's window that changed (pdirt.c; [PERFORMANCE.md](PERFORMANCE.md#what-phoenix-wasted)); after a renderer change: invalidates the whole window once, so the next repaint is all in one look; the status bar clock's box when its minute changed; the mouse pointer on top again after the copy to the LCD (pptr.c) | always passes through |
| `anolis_widget_paint` | pui.c, pdirt.c | for phoenix's main window: one paint for each changed rectangle, with the clip set to it and without the widgets outside it. Everything else passes through. Times the outermost call (a whole paint of a window, without the copy to the LCD) for `/tmp/dsomod-ui.stats` | partial painting: libanolis's paint, update and clip functions not as expected (FNV-1a of each); safe mode |
| `util_xml_parser_create` | menuext.c | serves a copy of a menu file with dsomod items added, and dsomod's own menus (Apps, System, Spectrum) in place of `dmm_menu.xml` and `recorder_wave_setting_menu.xml` (which phoenix never opens); with a theme, a copy of `res/skin/def_themes.xml` with the theme's colours (ptheme.c `theme_skin()`); with the theme's cards, a compact copy of the scope screen's layout `res/layout/ia_sing_wnd_layout.xml` (pui.c `pui_layout()`: status bar `xpos`/`width` only) | `NATIVE_MENU=0`, no items for this menu; skin: no theme; layout: no theme's cards when phoenix starts |
| `anolis_menu_builder_build_with_rootpath` | menuext.c | after the build: finds, checks, renumbers the dsomod items | as above |
| `anolis_menu_set_on_options_item_selected` | menuext.c | puts the dsomod dispatcher in front of phoenix's callback | `NATIVE_MENU=0` |
| `anolis_menu_set_item_status` | menuext.c | passes through; with `NATIVE_MENU_DEBUG=1` logs changes to dsomod items | always passes through |
| `anolis_menu_turn_page`, `anolis_menu_turn_page_num` | menuext.c | pass through; with `NATIVE_MENU_DEBUG=1` log the page | always pass through |
| `anolis_dialog_quit` | menuext.c | while dsomod makes a toast (`show()`), its 1000 ms delay becomes 2.5 to 5 s by the text's length | every other call passes through unchanged |
| `anolis_wnd_manager_get_key_event` | ptrig.c | phoenix calls it in its 200 ms status timer only, on the UI thread while the scope's screen is shown: Auto Level and Sensitivity look at the trigger there ([below](#the-edge-level-ptrigc)). While a list of dsomod's is open and nobody has turned the knob, it says "no key" for up to 10 s: phoenix closes a list 3 s after the last key ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#lists)) | always passes through; the look only after the checks |

The menu hooks are described in [NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md), the
theme and graphics engine hooks in [UI_ARCHITECTURE.md](UI_ARCHITECTURE.md) and
[THEME_SPECIFICATION.md](THEME_SPECIFICATION.md). The engine's hooks rely on libanolis
20250418's structure layout (listed in UI_ARCHITECTURE.md). They run only when phook.c
found phoenix 20250418, and each checks the sizes it reads before using them.

## Code patches (phook.c, pkey.c, ptrig.c, pauto.c, pscpi.c, pmeas.c, pcover.c, pgpio.c, palign.c)

| Address | phoenix function | Checked | Patch |
|---|---|---|---|
| `0x71d78` | channel → color, used for traces | 11 words (code and literals) | `ldr pc, [pc, #-4]` → `chn_color()` |
| `0x71ef8` | channel → color, used for labels, markers, menus | 18 words | same |
| `0x431d4` | `helper_setup_save(name, data, size)`: writes `etc/aslf/NAME.set` | all 58 words | the same jump → `save_set()` in pkey.c ([below](#lost-keys-and-the-settings-save-pkeyc)) |
| `0xbe6fc` | `(ch, level, h)`: turns the arguments for `0xbdcb8`, which writes the edge level and its band (ptrig.c) | all 3 words, with the rest of `CHECK[]` and `LCHECK[]` | the same jump → `band_write()` ([below](#the-edge-level-ptrigc)) |
| `0x7a49c` | `(uint64 f)`: the time base step for a frequency in Hz, for Auto and Auto Range | FNV-1a of it (616 bytes) and of Auto, `0x7afc8` to `0x7d860` | the same jump → `auto_base()` in pauto.c. For Auto's two calls (return addresses `0x7b56c`, `0x7c24c`) f is the slowest signal's, from Auto's table (`0x9a6160`, 96 bytes a channel). At the second one the channel goes into Auto's frame as well (`sp + 44`), and the return is one instruction later, behind the store of Auto's own. Before that the two waves are counted once more with the FPGA's registers for level, band and gate (W 0x13 to 0x16, 0x24), which are put back ([TRIGGER.md](TRIGGER.md#auto-with-two-signals-dsomod)) |
| `0x7b348`, `0x7b3c8`, `0x7c77c` | Auto's calls of `0x7ad94` (`(void)`: the list of channels, step 0) and `0x7a878` (`(void)`: which of them have a signal; none: step 6) | the hash of Auto above, taken before; FNV-1a of `0x7ad94` (552 bytes) and `0x7a878` (612) | the calls → `channels()` and `judged()` in pauto.c, over the jumps at `0xc000`. With no channel on, or no signal on those that are, Auto runs once more with **Source** = All for that one call ([TRIGGER.md](TRIGGER.md#auto-and-channels-that-are-off-dsomod)) |
| `0xbdcb8` | `(ch, level, level, h)`: writes the edge level's registers, W 0x13 to 0x16, for all trigger types (ptrig.c) | its first words, with the rest of `CHECK[]` | a jump → `band_regs`, which keeps both levels within −128 to 127, does the words it replaced, and goes on at `0xbdcc0` ([TRIGGER.md](TRIGGER.md#sensitivity)) |
| `0x932c0` | the branch of `:MEASure:CHANnel<n>:ITEM?` for a name that is not in its table (pscpi.c) | the word itself, `0x0affffbb` | `0x0a000007`: the answer is 0, not the frequency |
| `0x5430c` | `(item, ch)`: adds a box to the list of measurements; called, not changed (pmeas.c) | FNV-1a of it (88 bytes) and of `0x540e8` (204) | after Auto, for a channel without a box ([MEASUREMENTS.md](MEASUREMENTS.md#auto-and-the-boxes)) |
| `0x5a95c` | `(buffer, from, samples)`: reads a part of the record from the FPGA; 0 = none | its first 4 words and its wait loop, with the rest of `RCHECK[]` | the same jump → `rec_read()` in pscpi.c ([below](#calls-into-phoenix-pscpic)) |
| `0x31d90` | `(void)`: pauses the acquisition and the draw task; called before a setting changes | its first 3 words, two of its calls and its literal, with the rest of `RCHECK[]` | the same jump → `rec_pause()` in pscpi.c |
| `0x96ae4` and eight small functions (`0x979a4` to `0x97eac`) | the crossings of a level, and from them FREQ, PERIOD, the widths, the duty cycles, RISE and FALL | FNV-1a of each of the nine, whole | the same jump → `pmeas.c` ([below](#time-measurements-and-the-counter-pmeasc)) |
| `0xb82b0` | `(frame + 0x328)`: called once for each captured frame, in the acquisition thread | its FNV-1a, with those of the counter's function `0xbfa10` and the memory depth's `0x56f14` | the same jump → `frame()` in pmeas.c, which also calls the smoothing (`psmooth.c`, [SMOOTHING.md](SMOOTHING.md#how-it-works)) |
| `0xc0658`, `0xc0840` | `gpio_output(pin, level)`, `gpio_input(pin)`: the FPGA's chip select and the USB mode pin through sysfs | FNV-1a of each, whole (432 and 416 bytes) | the same jump → `pgpio.c`: the pin is set up once and its `value` file stays open; at least 0.5 ms after a write that goes on to a relay, a DAC or the ADC before the next transfer ([PERFORMANCE.md](PERFORMANCE.md#what-phoenix-wasted)) |
| `0xb6004` | `fpga_data_ready()`: bit 1 of R 0x0d, the record is there | FNV-1a of it (40 bytes), with the code around phoenix's two waits | the same jump → `wait_ready()` in ppace.c: in the acquisition thread a "no" comes after a nap of 0.5 to 2 ms and a second look ([PERFORMANCE.md](PERFORMANCE.md#even-frames)) |
| libanolis `0x5bb70`, `0x5b3a0` | `(plot, dot x, high, low, colour)`: a column of a trace; `(plot, dot x, samples, n, colour)`: a dot for each sample | FNV-1a of each, whole (1088 and 1124 bytes); the library is found by `anolis_picture_fill` | the same jump → `pcol.c`: the same pixels in integers; the callback for each dot (roll, scan) is asked as before |
| `0x53100` | `meas_compute_two_channel`: the delays between two channels | FNV-1a of 2860 bytes (the function and the address it loads), with those of `0x50e2c` (statistics) and `0x56a7c` (the scope runs), which it calls | the same jump → `two()` in pmeas.c ([MEASUREMENTS.md](MEASUREMENTS.md#delays-between-the-channels)); Math and references go on in phoenix's. It returns at once where pcover.c says so (next row but one) |
| `0x517bc`, `0x54544` | `meas_stats_get(box, column)`, `meas_format_stat_value(item, number, text)`: Measure → Statistics, from the drawing of the measurements only | FNV-1a of 116 and 80 bytes, with the table of units at `0xca290` | whole functions replaced by `stats_get` / `stats_format` in pmeas.c: the first remembers the box and column, the second writes the number with as many decimals as its spread holds through phoenix's `format_value_by_unit_kind` (`0x42ef4`) ([MEASUREMENTS.md](MEASUREMENTS.md#statistics-the-digits-the-values-hold)) |
| `0xb7ce4` | `(ch)`: the DVM box's frequency, from one period (R 0x20 for CH1, R 0x23 for CH2) | FNV-1a of 144 bytes, and of `0xbf4a4`, which reads the register | the same jump → `one_period()` in pmeas.c: the mean of the last ones |
| `0x51830`, `0x53100`, `0x66a20`, `0x5ef5c` | `meas_compute_channel`, `meas_compute_two_channel`, the function that sets the measurements' texts, Math | FNV-1a of each, whole | the same jump → `pcover.c`: they return at once while a dsomod screen covers the wave area and no program reads measurements ([PERFORMANCE.md](PERFORMANCE.md#nothing-is-worked-out-for-a-picture-nobody-sees)) |
| `0x3d9b8` | `(ch, ctx, in, out, n)`: adds one channel's record to the average | FNV-1a of the whole function (588 bytes) and of the level finder `0x5655c` (336 bytes) | the same jump → `average()` in palign.c, which moves the record to its place between the samples and goes on at `0x3d9c0` ([TRIGGER.md](TRIGGER.md#between-the-samples-dsomod)) |

The two colour functions are patched only if both match and lie in the same page.
Otherwise neither is patched. The patch is made only when a channel color is set in
`/etc/dsomod/colors.conf`. `chn_color()` returns phoenix's own palette color for channels
without a setting. Data addresses used: settings `0x9976cc` (color index at `+36+ch`) and
palette `0xcb1b4+52`.

## Lost keys and the settings save (pkey.c)

Two things in Hantek's software together made the scope ignore keys.

**Keys.** libanolis's `kbd_module_read` (`0x7b848`) reads up to 50 input events at once,
keeps the last key event and counts how many like it there were. The knobs need that:
their steps are counted when the screen is slow. But a press and its release in the same
read leave only the release, and the key does nothing. This happens whenever the UI
thread is busy for longer than the key is held.

**The stop.** 3 s after the last key `status_timer_200ms_cb` (`0x33fac`) calls
`setup_autosave_last` (`0x714e0`): every helper writes its settings file again with
`helper_setup_save` (`0x431d4`): `fopen`, `fsync`, `system("sync")`. These are 13 files
and 13 shells, on the UI thread, whether a setting has changed or not.

In the emulator (2026-12-12) the UI thread stood still for about 3 s each time. A key
pressed 3 to 6 s after the last one was lost every time, also when it was held for 1.5 s;
so with a key every 3 to 4 s about half of them did nothing. With dsomod's hooks off
(safe mode) the result was the same. How long the stop is on a real scope has not been
measured.

dsomod's part:

* `read()` on the front panel gives phoenix one press, one release (a held key's repeats
  stay together), or all the waiting steps of one knob, ending on a release. The rest
  waits in `nograb.so`, and `select()` reports the panel as readable at once. A press
  that has waited longer than 8 s is dropped, so a long stop is not followed by a row of
  old keys. This works with any phoenix, and in safe mode.
* A knob's step is its release. The front panel writes press and release at once, but a step from the
  web page or from a USB keyboard or mouse comes as two reads 20 ms apart. phoenix's settings ignore
  the press; an open list took it for a step too and went two lines. So the press of a knob becomes
  an empty event (since 0.14.0).
* `helper_setup_save` compares the data and their CRC-16 with the file first and writes
  (`fsync`, `sync`) only a file that differs. The content is the same as Hantek's. After
  a menu key no settings file is written, after a changed setting one, instead of 13
  each time; `home/setup/last.pho` and the window's own `.aslf` file are written as
  before. Boot report line `autosave`; `KEEP_AUTOSAVE=1` in `/etc/dsomod/dsomod.conf`
  (then `dsomod phoenix-restart`) brings Hantek's back.

Tested in the emulator with the same 12 menu keys, 1, 2, 3, 4 and 5 s and 0.4 s apart:
all 72 opened their menu (before: 12, 11, 6, 3 and 11 of 12 at 1 to 5 s). 25 quick steps
of a position knob moved the trace by 25 steps, and knobs mixed with keys were all
counted. After Acquire → Acq Mode → Average only `acq_helper.set` was written, the setting was
there after a restart, and Hantek's own save then wrote 13 files with the same content.
`make test-keys` checks the queue against `kbd_module_read`'s rule with 20 000 random
mixes of keys and knobs.

### Settings that are only lent (pkey.c)

The meter, the Bode plot, the curve tracer and `dsomod cal` change the channels, the time base and the generator for their measurement and
put everything back at the end. The key that opens them starts the 3 s above, so phoenix stored what it found then: the measurement's
settings. Switched off during the measurement, the scope came up with the generator on and other V/div settings (seen in the emulator).

`settings_lent()` (`views.c`) writes the number of the job's process to `/tmp/dsomod-lent`. While that process lives,
`setup_autosave_last` (`0x714e0`) only notes that a save is due; it is done once the settings are back. The function is three words
long, a load, a jump to `0x70ec0` with `home/setup/last.pho` and that text's address. `pkey.c` compares the three and puts a jump to its own
version there. Boot report line `lent`.

### Position knobs (pkey.c, ppace.c)

On the release of a position knob phoenix (`0x31e70`) pauses the capture, sets "a knob turns" (`0x9812dc`) with the time (`0x9c273c`) and draws the last record at its new place (`0x31c20`).
`0x2f690`, called by the 200 ms timer, ends the pause when the time is more than 200 ms old. `knob_moved()` stands in for the two calls of `0x31c20` (`0x320d8` vertical, `0x32318` horizontal): it takes the note back and
resumes the capture (`0x5abdc`), or calls phoenix's function where [the capture cannot go on](PERFORMANCE.md#a-position-knob-no-longer-stops-the-capture). `ppace_hold()` tells `select()` in `pkey.c` to keep the next steps
back until the picture is there; meanwhile they are read into `pkey.c`'s own queue, so that the kernel's does not overflow. phoenix's rule for fast turning, `0x27ba8`, goes to `pkey_accel()`, which gets the steps of 40 ms
at a time by their time stamps. Boot report line `move`.

## A full screen of dsomod's own

The LCR meter, the impedance graph, the part tester and the voltmeter ([METER.md](METER.md)) draw on the whole LCD while phoenix goes on under them as the driver of the channels and the
generator. So does the radio receiver ([SDR.md](SDR.md)). They use the spectrum analyzer's shared memory (`/tmp/dsomod-spec.shm`, `spec_shm.h`) with `full = 1` (the receiver 2):

| Part | What it does |
|---|---|
| `anolis_window_update` (pui.c), `anolis_wave_plot_get_canvas_pixcels_rgb565` (pla.c) | the two ways by which phoenix's pictures reach the LCD. Both return at once while `full` is set (`pspec_full()`), so phoenix also saves the work of copying |
| `pspec_covers()` (pspec.c) | says "covered", so that phoenix's waves and measurements are not drawn for nobody ([PERFORMANCE.md](PERFORMANCE.md)) |
| `read()` on the front panel (pspec.c) | every key goes to the job. A key that phoenix saw go down also comes up there, or phoenix would repeat the one that opened the meter |
| the tap (pspec.c) | (not with `full = 2`, the [receiver](SDR.md): it only wants long records) gives the job the samples of both channels, with time base, V/div and `armed_us` |
| `full_end()` (pui.c) | afterwards every open window is painted whole. `anolis_wnd_manager_get_top` gives how many there are, `anolis_wnd_manager_get_window` each of them |

The job stamps the memory all the time. If the stamp is older than 3 s, the LCD and the keys are phoenix's again: a job that has died or hangs cannot
lock the scope. That is also why the job writes files in a process of their own, since the flash can take longer than that.

**When was this capture started?** `pla_spi()` sees every start of the FPGA (`0xa8 0x7f`) and keeps the times of the last 16.
phoenix's frames come through a queue, so a frame on the screen can be older than the last start; the queue's tag (as for
[EXT sync](#ext-sync-phoenixs-frame-queue)) says which one it belongs to. `armed_us` is that time (CLOCK_MONOTONIC, 0 if not known). A job that has
changed a setting takes only captures that were started after the change.

**Trigger levels.** phoenix keeps a level for each of CH1 and CH2, as a place on the screen: volts = place × V/div − offset. The FPGA's two frequency
counters use each channel's own level, also that of the channel that is not the source. The meter reads both before it changes a V/div or an
offset, and puts them back last.

## Two threads (phook_ui.h)

Two of phoenix's threads run through dsomod's hooks:

| Thread | What it does | What belongs to it |
|---|---|---|
| libanolis's event loop (the process's first thread) | keys, menus, dialogs, everything that is painted outside the wave area; in each round, about every 10 ms, `util_timer_manager_run()` | the windows, their lists of dirty places, their canvases |
| the draw task (`sing_wnd_draw_task`) | draws the waves; calls `anolis_wave_plot_backgroud` for every frame | the wave plot |

libanolis has no lock around a window. Its drawing functions keep their place in the
canvas's clip list in the canvas itself (`canvas + 0x28`) and leave NULL there when they
are done. When a second thread draws on the same canvas meanwhile, the first one goes on
with that NULL: `SIGSEGV` at libanolis `0x23f44`, in the text drawer.

`anolis_make_toast()` closes the message before it, and that paints the window behind it at
once. `anolis_window_invalidate()` paints at once as well when more than seven places are
waiting. Up to 0.18.0 dsomod called both from the draw task. Now `phook_ui()` only notes
what is due, and the event loop does it after its own timers, between two events. The test
is `emu/suniv/tests/menu_stress.py`. New code in a hook of the draw task must not call
anything of a window, a menu or a dialog.

## The overlay (povl.c)

phoenix draws a frame of the wave area with `anolis_wave_plot_backgroud`,
`anolis_wave_plot_waves` and `anolis_wave_plot_foregroud`, then copies it to the screen
with `anolis_wave_plot_get_canvas_pixcels_rgb565`, clipped by the open menus. The copy reads
the plot's RGB565 frame at `plot + 0xac` (width at `+ 0x9c`, height at `+ 0xa0`; both
buffers are allocated by `anolis_wave_plot_create`). The plot's canvas at `+ 0xb4` is 8 bits
per pixel and is not what reaches the screen.

Before the first drawing, the first two words of `anolis_wave_plot_get_canvas_pixcels_rgb565`
in the loaded libanolis must be `0xe92d47f0 0xe59070ac` (`push {r4-sl, lr}`,
`ldr r7, [r0, #172]`). If they differ, the overlay stays off; phoenix is not affected.

dsomod writes the overlay to `/tmp/dsomod-overlay` (`overlay.h`): eight panels (the
measurement logger's line, the graph of the Bode plot or the curve tracer, `dsomod overlay`,
Math → Harmonics, the arbitrary waveform preview, Acquire → Segments, the external
module's readings, the plugins' measurements), each with its own writer. A text box sits
at a corner or at the top in the middle; the bottom corners stay 30 pixels above the
bottom, clear of phoenix's row of measurements. The wave area's right
part is under phoenix's menu while one is open. The file starts with its size, and povl.c maps it only when that is
its own size: a `nograb.so` from another version draws nothing rather than the wrong
panels. A panel is drawn only while
its writer keeps stamping it (`ttl` seconds), so a writer that dies leaves nothing on the
screen. `/tmp/dsomod-overlay.log` gets at most 20 lines about what the hook found.

**The box with the delay.** phoenix shows a box with the new delay at the top right whenever the delay changes: the word at
`0xe8840 + 0x904` (and `+ 0x4f0` for the arrow) is 1 then. Its function at `0x27b10` clears both, and only a timer that phoenix's
own keys start calls it. After a change over SCPI, or by a screen of dsomod's that puts the delay back, the box stayed until somebody turned that
knob. povl.c, which sees every frame, clears the two words after 8 s. It compares the three instructions at `0x27b20` first (`mov r3, #0` and the two `str`).

## The mouse pointer (pptr.c)

`dsomod usbkeys` draws the [mouse pointer](USB_INPUT.md#how-it-works) into the framebuffer, and phoenix paints over it from two places. While a mouse is plugged
in, `nograb.so` takes the pointer's lock in both:

* **The wave area.** `anolis_wave_plot_get_canvas_pixcels_rgb565(plot, fb, dst, src)` copies the plot's frame to the LCD. `dst` is the part of the LCD (x, y, width, height)
  and `src` the place of the whole plot on it (15, 31, 770, 400), so a pixel of the LCD is at `x - src[0]`, `y - src[1]` in the frame. With a menu open phoenix
  calls it several times for one frame, once for each part that no menu covers. pptr.c writes the pointer into the frame before each copy and takes it out after it. So the LCD never shows
  a frame without the pointer. Seen in the emulator: in 141 of 141 readings of the framebuffer it was whole.
* **The windows.** After `anolis_window_update` the pointer is put on top again, with the new pixels under it remembered.

The lock holds a thread number and is taken away after 120 ms, so nobody waits for a program that has died. usbkeys started again makes a new file; pptr.c looks for it once a second.
Without a mouse the two hooks look at the clock and at one number.

**What is where.** For the clicks pptr.c also writes down, at each copy: the wave area, whether a theme's cards are in use (the boxes of the status bar are elsewhere then), and the windows over the scope's
screen. Those are the windows of `anolis_wnd_manager_get_window()` that are visible (`anolis_widget_is_visible`) and higher than phoenix's main window (`anolis_widget_get_zorder`); libanolis
goes by the same two in `anolis_window_rect_clip_by_other`. The manager's own order is not the order on the screen.

**A value in a list.** A list has rows of 25 pixels, the first one empty. `plist_rows()` says how many values the list on top has. A click on the third one writes a 3 into the shared memory and
sends a step and a push of the V0 knob. In `on_event_menu_item_radio` (phoenix's lists) the mark is set on the line above and the step goes onto the value, so phoenix applies it as if the knob had done it; in
dsomod's lists the mark is set on the value itself. The push closes the list. A value that is greyed out is left alone.

It needs the same two words of libanolis as the overlay above. Tests: `make test-mouse` on a PC.

## D0–D7 lanes (pla.c)

`dsomod la lanes` ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#d0d7-in-the-scopes-wave-area))
draws the analyzer's channels into the same RGB565 frame as the overlay, but in the copy
function `anolis_wave_plot_get_canvas_pixcels_rgb565` itself, just before phoenix's copy.
While the scope is stopped phoenix makes no new frames and copies the last one again about
three times a second; drawing in the copy keeps the lanes current then too. The copy runs
once per part of the wave area that no menu covers, so pla.c draws only once per frame:
it keeps the rows it covers (a backing store) and up to 48 of the pixels it drew. While
those pixels are unchanged the frame is the one it drew on; if the lanes changed
meanwhile, it puts the rows back and draws again. A new frame from phoenix has replaced
those pixels.

The lanes process needs phoenix's time base and horizontal position. pla.c calls
phoenix 20250418's getters on the UI thread, in the copy hook:

| Address | What it is | Size | FNV-1a 32 |
|---|---|---|---|
| `0x3e4c0` | `horiz_get_timebase_value(1)`: picoseconds a division, int64 | 136 bytes | `0x574166e1` |
| `0x3e768` | `horiz_get_position(int64 *ps, 1)`: the screen's middle from the trigger, picoseconds (the output must be 8-byte aligned) | 40 bytes | `0xf4315e4e` |
| `0x3eb68` | `horiz_get_mode()` | 16 bytes | `0x0acc7a2a` |

Before the first call, the hash of each whole function (code and literal pool) must match,
and the copy function must start with the words above. If anything differs, the lanes
stay off and phoenix is not affected. The wave area is 50 pixels a division, and the
trigger is at column `width / 2 − position / time base × 50`.

pla.c and the lanes process share `/tmp/dsomod-lanes` (`lanes.h`): one part written by
pla.c (time base, position, plot size, a frame counter), one by the lanes process (per
column of the wave area, which levels each channel had; the decoded bytes; the status
line). Each part has a sequence counter, so neither reads a half-written part. A part is
used only while its writer keeps stamping it. `/tmp/dsomod-lanes.log` gets at most 20 lines
about what the hook found.

### Records for the spectrum (pdeep.c)

Since 0.14.0. The spectrum analyzer asks for more samples than phoenix reads
([SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md#zoom-a-narrower-span-shows-more)). They are read in phoenix's acquisition
thread, from the one place that calls `acq_build_display_frame` (`0x5d03c`, called at `0x5d750`). The call goes through
`record()`, which then calls the original. Without a request from a running analyzer it costs a few comparisons.

| Address | What | Used for |
|---|---|---|
| `0x5d750` | `bl 0x5d03c` in `acq_thread_main` | the place that is redirected |
| `0xbf238` | block read from the FPGA; the data starts at buffer + 16 | the samples |
| `0xbf3f0`, `0xbf43c` | read a 16-bit or 32-bit register | capture complete, trigger and end address |
| `0xbfa10` | the frequency counter of a channel | a first guess of the signal |
| `0xc0658`, `0x9c05d8` | set a GPIO pin (the FPGA's chip select, pin 135); the lock of the SPI port | the same transfer without the kernel's stops, also of phoenix's registers ([`pbulk.c`](SPECTRUM_ARCHITECTURE.md#faster-records), since 0.15.0) |
| `0x9bffac` | what was last written to each register | rate and depth of the capture |
| `0x9b96f8` | record length | size |
| `0x98d164`, `0x98dd58` | running; Auto Set, calibration or a test going on | when to stay away |

The functions and the call are compared with the known build first, as everywhere. If one differs, the analyzer works with the samples on the screen as before.

For the [receiver](SDR.md#from-samples-to-sound) (since 0.15.0) a record can be up to 8 million samples long and leaves up to 524,288 pairs of 16 bits. Their shift grows while they come, when a pair would not fit,
and those before it are shifted after it. While it reads, the job sees how far it is (`deep_at`).

The receiver can also ask for a [sample rate of its own](SDR.md#which-rate) (`dreq.div`). `pdeep_before()` sees each transfer to the FPGA before it is sent. In front of the start of a capture (`0xa8 0x7f`) it writes the divider
to the registers 0x02 and 0x03. When nobody asks any more, it writes phoenix's own number back in the same place. If a write fails, the records are dropped until one went well.

A record is dropped when `pla.c` saw the next capture start while it was read. The same hook of `pla.c` that copies the plot tells the analyzer how many
columns an open menu covers, so that labels stay beside it.

### EXT sync: phoenix's frame queue

With EXT sync ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#ext-sync-lanes-aligned-with-ch1ch2-one-wire-experimental))
an analyzer capture belongs to one scope capture: the one phoenix read before it armed the
FPGA for the n-th time. phoenix's acquisition thread reads a capture (`A1`), arms the FPGA
(`A8 7F`) and pushes the frame it built into a queue; the wave area's draw task pops it
later, often after the next capture has been read and the FPGA armed again. So pla.c tags
each frame at the push with the arm that follows the capture read last, and takes the tag
at the pop. Two calls in phoenix 20250418 are redirected:

| Call site | Instruction | Words around it (from site − 8) | Calls |
|---|---|---|---|
| `0x5d77c`, `acq_thread_main` | `bl 0x42494` (`frame_queue_push(queue, frame)`) | `e1a01005 e2840c07 ebff9344 e3500000` | pla.c `q_push`: notes the frame's tag, then phoenix's function |
| `0x31448`, `sing_wnd_draw_task` | `bl 0x42618` (`frame_queue_pop_timed(queue, timespec *)`) | `e1a0100d e1a00006 eb004472 e1a0b000` | pla.c `q_pop`: phoenix's function, then takes the popped frame's tag |

nograb.so is mapped too far away for a `bl` (±32 MB), so it maps one page at `0xf000`,
just below phoenix's code (`MAP_FIXED_NOREPLACE`), with two veneers
(`ldr pc, [pc, #-4]` and the address of `q_push` / `q_pop`), and points the two `bl`s
there. This is done once, the first time lanes are shown, after the words around both
sites were checked. If they differ, or the page cannot be had, nothing is patched and
frames take the arm count when they are drawn; `/tmp/dsomod-lanes.log` says which. The
other callers of the two functions (the SCPI display-data query, the frame tap) are not
changed. The patch stays until phoenix exits; with the lanes off, the wrappers still note and
look up the tags (a table of 16 entries) and pass the calls on.

## Model listener (ptrig.c)

Trigger → On V/div ([TRIGGER.md](TRIGGER.md#on-vdiv-dsomod)). phoenix keeps an event list
per model (`model_add_listener` `0x41c14`, `model_notify` `0x41d68`): event nodes
`{name, first listener, next}`, listeners `{function, ctx, next}`, called as
`function(ctx, event, arg)` in the order they were added. phoenix adds all of its listeners
at start (`activity_top_fun_1`, the `*_register_listeners` functions). `ptrig.c` appends
one static listener to each of three events of the vertical model's list (`0x98cb84`),
once, from the GUI thread when phoenix first draws (`phook.c`, next to `pscpi_start`).
It runs after the screen's handler. The node is filled first and linked with one store.

| Event | Sent by | ptrig.c |
|---|---|---|
| `ch_vb_before` | every V/div change, before it | notes the channel's V/div (`0x3fa3c`) and edge level |
| `ch_vb` | the V/div knob (`0x3fef0`); `:CHANnel<n>:SCALe` with fine steps (`0x40230`) | the band; Keep Volts as below |
| `ch_off_vb` | `verti_set_vdiv_index` `0x40188` and `_2` `0x400e0` (`:CHANnel<n>:SCALe`, setup and waveform loads, Auto Set, Auto Range, calibration), `0x3f980` | the band |

The channel is read from `0x98cb88`, which every sender sets first. It does nothing while
`0x98dd58` (phoenix's special task: Auto Set, self-calibration, factory tests) is not 0
or Auto Range (`0x9a62f9`) is on, when the trigger type (`0x98cbd0`) is not Edge, or when
the source (`0x98cbd8`, CH1 or CH2) is not that channel.

| Address | Used for |
|---|---|
| `0x98c9d8 + 32 × ch` | channel: V/div index (+2, u16), offset (+20), inverted (+29) |
| `0x98cbdc + 4 × source` | the edge level, in codes from the middle of the screen |
| `0xc9d3c` | the band table, h by V/div index 0–8 (7 above) |
| `0xbe720` | `(ch, level, h)`: writes W 0x13/0x14 or 0x15/0x16 (via `0xbdcb8`); called for the band |
| `0x3fa3c` | `(int64 *out, ch, 1)`: the V/div in use, fine steps included |
| `0x2fb7c` | the screen's model handler. Keep Volts calls it again with event `ch_vb`: it ignores its first argument, finds the active window itself and does nothing unless it is the scope window |
| `0xe8de4 + 4 × ch` | the level marker (plot `0xe8840` + `0x5a4`); `trig_apply_level_from_plot` `0x27724` sets the level from it |
| `0xea8f0 + 8 × ch` | the V/div the screen saved at `ch_vb_before` (int64) |

Keep Volts, on `ch_vb` within 200 ms of its `ch_vb_before`: the level asked for, as code ×
V/div, is kept while only the V/div changes. When phoenix's handler has held the level at
the edge of the screen and the level asked for now fits, `ptrig.c` puts the marker there,
sets the saved V/div to the current one (a ratio of 1) and calls `0x2fb7c` again. phoenix
then keeps the marker on the screen, sets the level from it (band included) and redraws the
marker and the readout itself; its level event alone (`tael`) does not redraw them while a
key is being handled (`0xea99c`, `g_in_ui_event`). The saved V/div is put back afterwards;
if phoenix did not take the level, the marker is put back too.

Before the listener is added, 502 words are compared (`CHECK[]` in `ptrig.c`): the listener
functions and lists above, `trig_edge_set_level` `0x46144`, the writer, the getters whose
data it reads, the V/div senders' notify sequences, the event names, and the screen
handler's `ch_vb` branch and `trig_apply_level_from_plot`. If one differs, or the three
events have no listeners yet, nothing is added (`trig_vdiv stock` in the boot report).

## The edge level (ptrig.c)

Trigger → Sensitivity and Auto Level
([TRIGGER.md](TRIGGER.md#auto-level)).

**The band.** The level knob, SCPI, the 50% item and Auto Set all end in
`0xbe6fc(ch, level, h)`. Its first two words become a jump to `band_write()`, which notes h,
halves or doubles it, and calls `0xbdcb8(ch, level, level, h)` as the original does. Only the
Edge type is changed, and nothing while phoenix runs a special task or Auto Range. With
`SENS=normal` and `SENS=auto` h goes through as it came; with Auto the timer below then widens the
source's band when its edge needs it ([TRIGGER.md](TRIGGER.md#auto)).

**The timer.** phoenix's 200 ms status timer asks libanolis for the last key
(`anolis_wnd_manager_get_key_event`); `nograb.so` has a function of that name, which looks at
the trigger first. Once a second it reads `trigger.conf`. With Sensitivity on it writes the
band again when the last one written was not the one asked for (after a start, Auto Set, a new
choice). With Auto Level on it calls or reads:

| Address | Used for |
|---|---|
| `0x56994` | what the state badge shows: 1 AUTO, 2 TRIG'D, 3 and 4 waiting |
| `0x98d164`, `0x98dcec`, `0x98d158`, `0x98cbd4` | running, Single, the read mode (0: captures with a trigger), the sweep (0: Auto) |
| `0xbf3f0` | an FPGA register: R 0x08 or R 0x09, the source's highest and lowest code |
| `0x46144` | `trig_edge_set_level(code)`, as `:TRIGger:EDGe:LEVel` calls it |

When to act is decided in `tlevel.h`, which `make test-trig` checks on the PC.

## Calls into phoenix (pscpi.c)

SCPI over the network (`dsomod web`, port 5025) runs phoenix's own SCPI parser from a
dsomod thread. It uses these addresses:

| Address | What it is |
|---|---|
| `0x191d4`, `0x192a0`, `0x19c3c`, `0x1a428`, `0x1a998` | PLT stubs: `anolis_default_event_source`, `pthread_detach`, `anolis_event_src_unlock`, `anolis_event_src_lock`, `pthread_create` |
| `0xaaf7c` | `SCPI_Input(ctx, buf, len)` (j123b567's scpi-parser) |
| `0x94684` | phoenix's SCPI setup, which normally runs on the first USB connection |
| `0x9a6450`, `0x9a6488`, `0x9ae430+0xbb0` | SCPI output struct, parser context, "set up" flag |

Like phoenix's USB SCPI thread, it holds phoenix's event lock (the lock the UI thread
takes for each event) while phoenix handles a command. So the UI waits while a command
runs, and a command that never ends freezes the UI; see the Quick Fetch entry in
[KNOWN_ISSUES.md](KNOWN_ISSUES.md#quick-fetch).

The UI thread gives the lock back at the end of each turn of its loop and takes it again at
once. A thread that waits for it in the normal way comes too late again and again, so
dsomod's thread asks for the lowest real-time priority (`SCHED_FIFO`, 1) while it waits and
goes back to the normal one when it has the lock. The command itself runs at the normal
priority. phoenix's own USB SCPI thread is not changed.

Before it starts, it checks 40 words in the PLT stubs, in the USB SCPI thread
(`0x8dbe4`) and in the setup function. If any word differs, the thread does not start
and phoenix behaves as stock.

The fast measurement command `#MEAS` (used by the web page) uses another set of
addresses: `0x33930`, `0x543c4`, `0x9313c`, `0x31d28`, `0x541b8`, `0x54228`, `0x5af1c`,
`0x544d0` and data at `0x98ce90` and `0xea838`. They are checked by a second table of 45
words. If it does not match, `#MEAS` answers "measurements off" and plain SCPI still
works. Its answer ends with the measurements on the screen (Measure → Type), from phoenix's
list at `0x98ce90 + 0x40`; the measurement logger ([LOGGER.md](LOGGER.md)) uses it. It
passes on only the items phoenix worked out for that frame: each channel's 32 values are
followed by a word of their bits, which `0x51830` clears and sets and `0x53100` adds to, and
which the screen's boxes check (`0x54748`). The details are in the comment at the top of `pscpi.c`.

**Binary blocks and the arbitrary waveform command.** A command may hold a definite-length
block (`#<d><len>` and then `len` bytes, newlines included), up to 16 KiB a command.
phoenix's `:DDS:ARB:DAC16:BIN` (`0x8c668`) appends its block to an 8192-byte buffer
(`0x9aad64`, its fill level at `0x9aa440 + 0x920`) and does not check the length, so a
longer block would overwrite what follows. pscpi.c searches the whole line for
`DAC16:BIN` (any case) and refuses the line (nothing runs, no answer) when the block after
it is longer than 8192 bytes, when the text is there twice, when no well-formed block
follows it, or when a third table of 14 words (the command table's entry and the
handler's code and literals) does not match. Otherwise it sets the fill level back to 0
when the block would not fit after what an unfinished transfer left.
`#CAPS` (not SCPI) answers `blocks arb record` (without a word whose table did not match);
an older `nograb.so` passes it to phoenix, which answers nothing. `dsomod arb` sends no
block without `arb` ([AWG.md](AWG.md)). phoenix's own USB path (`/dev/usb_tmc`) has no
such check and is not changed.

**Records** (`PRIVate:WAVeform:DATA:ALL?`, `0x93630`). phoenix hands a record over in
packets, one for each call, and keeps its place in globals: "start a record" `0xe1610`, the
packet and sample counts `0x9a6474`–`0x9a647c`, its buffers `0x9a6480` and `0x9a6484`, "the
scope ran" `0x9a6470`. The first packet pauses the acquisition thread, the last one lets it
go on. Its cleanup for a reader that went away (`0x80bec`, from the timer function
`0x94288`, 5 s) looks only at the USB reader's state. pscpi.c does the same steps for the
clients of its socket: on `#REC` (not SCPI), and 5 s after the last packet of an unfinished
record. Before each further packet it asks whether the acquisition thread is awake
(`util_thread_is_running`); if so (Run, V/div, time base, from the panel or over SCPI), the
record is dropped and the call starts a new one, at position 0. Reading on instead crashed
phoenix in the emulator every time; phoenix locks the front panel during USB reads. A table
of 99 words is compared first.

**A setting that changes during a read.** Between two packets phoenix thinks it is in STOP.
A time base, memory or channel change then went wrong in two ways: phoenix cut the stopped
record for the new time base and sometimes crashed while it measured that cut (`0x96a48`),
and the FPGA never got the new sample rate, because the acquisition thread forgets a queued
change in STOP. The scope went on at the old rate: 5 µs/div with 25 kSa/s, until the next
change. In the emulator 4 of 7 changes during a 400K read ended that way, and now and then one
with Harmonics on and 4K. Three things prevent it:

* All of phoenix's handlers of keys, menu items and SCPI settings call `0x31d90` (pause)
  before they change anything. It jumps to `rec_pause()`, which first drops a half-read
  record, so the change finds the scope running. `:ACQuire` settings do not pause; they are
  recognised in the command.
* A record starts only when the acquisition thread's queue (`0x995bd0`) is empty. A knob
  pauses the thread for as long as it turns.
* When something was queued during the read, command 5 (apply all settings) is queued at
  its end (`0x567b0`).

The reader gets "the scope was used while its record was read", as before. The emulator's
`check_screens.py record` changes 9 settings over SCPI and turns knobs 11 ways during a read,
and compares the sample rate each time.

**A read without a record.** phoenix's function for all record reads (`0x5a95c`: this SCPI
query, Save → Wave, the CSV file) asks the FPGA for "data ready" (R 0x0d bit 1) in a loop
that has no pause and no end. When the scope was stopped while it waited for a trigger, the
FPGA never sets that bit, and phoenix's screen and keys are dead until the watchdog restarts
it a minute later. So `0x5a95c` begins with a jump to `rec_read()`: it waits up to 1.5 s for
a trigger (up to 30 s for a capture that is under way) and then returns 0 samples, which
every caller knows from places after the record's end.

## Time measurements and the counter (pmeas.c)

What it does for the user is in [MEASUREMENTS.md](MEASUREMENTS.md).

phoenix measures in the acquisition thread. `0x5d03c` builds a frame, and while a
measurement is on it calls `meas_compute_channel` (`0x51830`) for each channel with the 4000
points of the screen as 16-bit numbers. That finds up to 10 crossings of the middle, and of
the 90 % and 10 % levels for the edge times, with `0x96ae4` (a hysteresis of 4 codes; the
result is a list of whole point numbers), and hands the list to one small function for each
item, with the time between two points.

* `0x96ae4` jumps to `find()`, which runs phoenix's own code and notes the samples and levels.
* The eight item functions jump to versions with the same arguments and results. They take
  the period, the widths and the edge times from `mexact.h`, which looks at the same samples
  with the same hysteresis but places the crossings between them (1/256 sample, integers
  only: the CPU has no floating point unit). Called for anything else than the crossings
  noted last, they answer as phoenix's do.
* `frame()` runs before that for every frame. It notes where each channel's samples are, and
  once a second it reads the channels' counters with phoenix's function (R 0x04, R 0x06,
  scaled by the gate of W 0x24/0x25 that phoenix set last). With the sample rate and the
  point rate (doubles at `0x98dd40` and `0x98dd48`; `0x98dd50` in sweep 1) it knows whether
  the points can have the counted frequency.
* `0x96924` jumps to `levels()`: the maximum, the minimum, top and base of the whole wave, and of the pieces of it
  that phoenix asks for around an edge. `0x96ae4`, and `0x96d90`, which finds the crossings from the end, then get
  top and base where phoenix gives them the maximum and the minimum. `0x978fc` and `0x97854`, the two quotients of overshoot and preshoot,
  jump to `shoot()` ([why](MEASUREMENTS.md#top-base-overshoot)). `meas_compute_channel` itself is only compared.
* phoenix asks for a frequency only when there are three crossings. When the points are too few for
  the counted signal and show a line, `find()` hands it three made-up ones, so that FREQ is
  asked for; every item but FREQ and PERIOD then has no value.
* `pmeas_round()` runs in every round of the acquisition thread, which also counts the statistics (4 × 64 bytes at `0x98cf60`), and clears them when they are switched
  on (`0x98ce9c`). phoenix clears them only when a measurement is added.
* `counters()` runs once a second in the GUI thread. It writes the counters' gate through phoenix's `0xbf9a0`
  when W 0x24 was never written, and the level of a channel that is not the trigger's source through `0xbf6a8`
  ([why](STOCK_ISSUES.md#the-frequency-counter-of-the-other-channel)). `0xbe6fc`, phoenix's function for a
  level, would make the channel the source as well. It reads what was written last from phoenix's
  copy of the registers (`0x9bffac` + 2 × register) and does nothing while Auto Set, a calibration, a
  test or AutoRange runs.

## Stop (pstop.c)

phoenix's Stop (`0x5b2a4`) tells the FPGA nothing: the function for it, `0xb5f4c`, is empty. An FPGA that waits for a
trigger goes on waiting. While stopped, phoenix works the picture out anew several times a second (`0x587cc`,
called at `0x5c360`) and asks each time whether there was a trigger (`0xb5f50`). With the next one it takes the new record.

* `pstop_round()` runs in every round of the acquisition thread (from `pdeep.c`) and notes that the scope runs, and in which mode.
* `stopped()` stands in for the call at `0x5c360`. In the first round after Stop it reads the FPGA's state (R 0x0d) once: nothing complete and state 1 or 2
  (filling, waiting) means that the FPGA's next record is not wanted. Until the next Run, the question at `0x59f7c` is then answered with "no trigger".
  In Auto nothing changes: phoenix waits for the record under way before it stops.
* In scan mode (from 100 ms/div on) phoenix does not stop at once but notes it (`0x995ab7`) and stops when the record is complete.
  In Normal without a trigger that never happens, and while it is noted all other keys are ignored. `pstop_round()` carries it out when the FPGA only waits.

### The settings of the record, from 100 ms/div on

phoenix keeps a second copy of three groups of settings, as they were when the record on the screen was taken: the vertical ones (`0x98c9d8`, copy at `0x98ca58`), the horizontal ones
(time base `0x98c81c`, copy at `0x98c854`) and the points a second (`0x98dd48`, copy at `0x98dd50`). In Normal the measurements go by the copies. The event `trig_m` makes them anew,
and the state machine sends it after every complete record, but only in its branch for up to 50 ms/div. In the scan branch (call of `0xb51e8` at `0x5c398`) the event is missing, so the copies stay old
until the sweep mode is switched. `scanned()` stands in for that call: it does the same and sends `trig_m` in Normal while the scope runs.

Checked in the emulator by reading both copies out of phoenix's memory: 2 µs to 200 ms/div, 0.5 to 2 V/div at 200 ms/div, 1 to 500 ms/div. In 0.21.0 they differ after each of these steps, now they are the same.
On a real DSO2D15 the frequency of a 5 Hz sine went from 500 kHz to 5.00 Hz.

### Persistence at Stop

phoenix clears the earlier traces at Stop (its pause for any reason does) and switches persistence off in the wave plot until the next Run. The Stop key (`0x33670`) and SCPI (`0x5b3f4`)
reach the same pause as a changed setting, so `rec_pause()` in `pscpi.c` tells `pstop.c` its return address: `pstop_stopping()` is true for these two only.

* `anolis_wave_plot_persist_reset()` does nothing during such a pause, and `anolis_wave_plot_enable_persist()` ignores "off" while the scope is stopped and persistence is set (`0x9976ec`).
* `hold()` in `pwave.c` keeps the traces from fading while stopped, in dsomod's looks and in libanolis's own drawing. It compares the stopped trace, its place and scale from picture to picture: when they
  change, the earlier traces are cleared, because they would not belong to it.

## Scan and Roll: all of the screen is measured (pmeas.c)

`acq_build_display_frame` (`0x5d03c`) has a second call of `meas_compute_channel` (`0x51830`) for these two, at `0x5d638`. While a sweep is under way it gives it only what the last read brought:
the frame's `+0x1b6` samples that end at `+0x1b4`. `pmeas_slow()` stands in for this call and gives it all samples that the screen shows. `filled()` finds them:

* **Scan:** the whole screen, the new part and what is left of the sweep before; in the first sweep the new part alone. The buffer (`0x98dd60`) says at `+0x7d18` whether there was a sweep before.
* **Roll:** the whole screen; while it fills, the part at the right that has samples. phoenix looked for them at the left.

Between the newest sample and the sweep before, the wave breaks. Levels, mean and RMS do not mind. FREQ, PERIOD, widths and edges take the longer side of the break (`here_only()`), at least half the screen.
When that has less than a period, there is no value.

Emulator, sine of 2 Vpp:

| Scan at 200 ms/div, Auto, 5 Hz | 0.21.0 | now |
|---|---|---|
| Vpp | 0.94 to 1.52 V | 2.00 V |
| period | none | 0.2 s |
| RMS | 0.574 to 0.811 V | 0.704 to 0.712 V |

Also right: 40 Hz, 0.6 Hz (Vpp; the period only when it fits), the first sweep after a change, a stopped scan, and Roll. On a real DSO2D15 the jumping values were seen, the repair not yet. Boot report line `meas_slow`.

## Roll and Scan keep their samples (pkeep.c)

From 100 ms/div on, and in Roll, a picture grows over seconds. For every change phoenix pauses the capture and notes "something changed" (`0x995ab4`). When it goes on, the state machine (`0x5b574`)
clears the buffer and arms the FPGA anew, also when only a channel was moved. The FPGA itself went on sampling into its ring (`0x14000` bytes) meanwhile.

* `pkeep_round()`, at the start of a round of the acquisition thread, compares a hash of all settings the samples depend on (V/div, coupling, invert, time base, mode, zoom, depth, sample rate; in
  Scan also the horizontal position and the trigger's type, sweep and source). The same hash: the note is taken back, and the reader goes on where it was. The samples of the pause are still in the ring.
* `zero()` stands in for the three calls of `verti_hw_apply_chn` (`0xbba90`) in the command queue. A sample has the channel's position in it, so all samples that are there move by the difference.
  On an inverted channel the FPGA has the position negated, and so do the samples.
* `store()` stands in for the two calls of `acq_buf_store_raw` (`0xb59bc`). New samples from before a change move as well. The clock and the ring's write counter (`R 0x0e`) tell the place to some samples,
  and the step in the samples themselves tells it exactly. In noise larger than the step it can be off by a few samples. A scan reads backwards at its trigger, so the changes are remembered for 4000 samples.

A scan leaves dots out in front of the place where it writes (`0x26fdc`, 21 pixels); the constant at `0x26fec` is changed to 3 pixels.

It stays out while a receiver of dsomod's uses the ring, and Stop then Run still begins with an empty screen. Emulator only; `make test-gfx` runs it against a make-believe ring with a slow bus, noise and an inverted channel.

## The inputs' waits (pinput.c)

With every change of a setting phoenix sends all settings again (`acq_apply_settings`, `0x57038`). A step of the time base therefore also sends the relays, the gain and the offset
DAC of both channels, with the values they have. phoenix waits 5 ms after the gain (`0xbba10`) and 5 ms after the DAC (`0xc01c8`), for each channel: 20 ms in every step, in
which no picture is taken.

* All frames are still sent, in the same order. Only the waits are different: they last until 5 ms after the last *change* of the word for relays and gains (W 0x7a), or of
  that channel's DAC (W 0x73, W 0x72).
* Two functions are replaced as a whole: the one that sends the word (`0xc3580`), because it has to be seen whether it changed, and the one for the DACs (`0xc0174`).
  The third place is the call of `usleep` in `verti_hw_set_gain`.
* A step of V/div, a change of coupling or position, Auto and Self Cal change these values, so they wait as before.

Measured in the emulator (2026-12-30), from the first to the last frame of a step: time base 35 to 39 ms before, 14 to 19 ms after, 49 frames each. V/div and position are unchanged. The
first step after phoenix's start still waits: the hook has not seen the values yet. Not measured on a real scope.

## The beep for a USB stick (pbeep.c)

`/etc/mdev/mount.sh` and `umount.sh` tell phoenix over D-Bus that a stick came or went. For every such message libanolis (`0x20eb4`) calls `anolis_event_src_sound()` with 20 ms, and phoenix's function for it sends
the FPGA the frame `A4 00 00`. Utility → Sound is another way: it sets bit 7 of W 0x00, and libanolis's own key tone is never on. `pbeep.c` stands in for `anolis_event_src_sound()`: calls with
20 ms are dropped when Utility → Sound (`0x997120`) is off, or with `USB_BEEP=0` in `/etc/dsomod/sound.conf`. The Pass/Fail beep (50 ms) goes through.

## Zoom of a stopped record (pzoom.c)

phoenix can read a part of a stopped record: `acq_rewindow_stopped_frame` (`0x587cc`) does it when the time base is turned while the scope is stopped.
`pzoom_stopped()`, called from pstop.c's place at `0x5c360`, lets the same function work once more, into a frame of dsomod's own.

* For that call, and only in that thread, the getters of the main time base (`0x3e348`) and position (`0x3e768`) answer with the Zoom window's.
* The function gives −1 while the FPGA makes the min/max summary of a longer window. The call is repeated, for at most 0.2 s, and `0x995ab4` (settings changed) makes the FPGA begin a new
  summary before it and after it, so phoenix's own next picture is right.
* It also writes the sample rate of the points (`0x98dd48`), which the drawing thread reads through `0x57cd0`: other threads get phoenix's own number meanwhile. Without that, Zoom with
  the FFT on divided by zero in libanolis.
* The drawing thread gets the points at the call of `wave_plot_set_frame_data` for the lower plot (`0x2d94c`). phoenix's own call at `0x5c360` comes last: its buffers and the FPGA's registers are left as it leaves them.

## Math and the FFT (pmath.c, imath.h)

`math_helper_process_data` (`0x5ef5c`) works once a frame in the acquisition thread. pcover.c has a jump there; what it lets through goes to `pmath_run()`.

* The settings are asked for with phoenix's own functions: probe `0x4024c`, `0x4026c`, V/div `0x3fa3c`, offset `0x3f86c`, scale `0x5eb78`, `0x5e7cc`, the window `0x952c8` (only when it changes).
  The numbers are in imath.h: one factor a frame in floating point, the points in integers; the FFT is the spectrum analyzer's (sfft.c).
* Auto Set uses the FFT for itself (`0x996d90`): that stays phoenix's. So does everything with `MATH=phoenix` in `/etc/dsomod/fft.conf`.
* `make test-math` runs phoenix's function out of phoenix's file under qemu-arm, beside imath.h, with the same made-up traces.
* `/tmp/dsomod-math.stats` has the time a frame takes, once in 3 s while Math is on (`dsomod fft`).
* The centre frequency (double `0x996dc0`) is limited by `0x29d54`, only while the FFT menu is open, and for good. `centre()` in the drawing thread keeps what was set, limits what is shown, and tells the
  menu (`math_fft_freq`).
* The vertical position (`0x996da0`) is one for all operations. `position()` changes it with the operation (`0x996d9c`) and tells the screen (`math_b`). dsomod listens for `setupl` and `setupd`: after them the values belong together as they are.

## Saving (psave.c, savefmt.h)

| phoenix's function | Its work | dsomod's |
|---|---|---|
| `0x3439c` | the Save to USB key | copies the screen (`mmap` of its own, given back afterwards) and hands it to a thread with nice 5, which writes the PNG or BMP, waits for `fsync` and shows the message |
| `0x41b5c` | Save → Picture | the same; its callers show a message at once, which `anolis_make_toast` leaves out this one time |
| `0x72558` | Save → CSV, `:SAVE:CSV` | reads the record in phoenix's own pieces and works each voltage out once per code; the time is counted in whole numbers |
| `anolis_picture_save_as_bmp` | libanolis: `:SAVE:IMAGe` | the same writer, but the caller waits. A name that ends in `.png` gives a PNG |

* The window "Saving..." and its bar (`0x20fe0`, `0x20e88`) paint at once, in the thread that calls them. phoenix does that in the SCPI thread too, while its draw task draws the same picture: that crashed in 2 of
  3 tries in the emulator, without dsomod's writer. Now only the windows' thread shows them; from SCPI the capture is paused (`0x31d90`) and goes on (`0x2f5d8`).
* zlib comes from phoenix's own process (`libz.so`); without it, or with too little memory, the file is a BMP.
* A file that could not be written whole is deleted.
* The texts are phoenix's, out of its table (`0xc40e4`), in the language of the scope.
* `make test-save` compares the numbers with `printf`'s and reads the pictures back.

The mod `20-bmp2png` did the PNGs until now: a program that looks for BMP files on the stick. It still turns BMP files that something else writes there into PNG, unless `PICTURE=bmp` is set.

## Calibration and setup files (psafe.c)

* The two calls of `do_cal_amp` (`0x5b7f4`, `0x5d4f4`) go through `cal()` ([why](CALIBRATION.md#given-up-or-failed)).
* `setup_unpack_aslf` (`0x70a7c`) is replaced. A setup file is a row of files for `etc/aslf`, each as length, name, length, data; phoenix believed
  every length. `psetup.h` checks the whole file first: the lengths, plain names, the CRC-16 at the end of each `*.set`, and that it ends where the last file ends.
  Then all changed files are written beside the old ones and renamed. `make test-safety` cuts a file short at every byte and flips a bit in every byte.

## Boxes that phoenix forgets to paint (pui.c)

After a change over SCPI or from the web page two boxes of the main window kept their old text: the generator's (phoenix asks its draw task
for that repaint under the number 10, and the function that picks the box, `0x2709c`, knows it as 5), and the trigger level in the status
bar (the marker moves, the text stays). `pui_watch()` gets the places in phoenix's memory that such a text is made of, and
`pui_frame()` compares them every fourth frame; after a change it invalidates the box (in Hantek's own look its place there), in the GUI thread, as phoenix does itself:

| Box | Watched |
|---|---|
| generator | 184 bytes at `0x997b98` |
| trigger level | the markers at `0xe8de4`, the zero lines at `0xe8dc0`, the channels' settings, the trigger's source |

(Changing phoenix's 10 to 5 was tried first. The draw task then painted the box while the GUI thread did, with the same canvas, and now and then
a text came out in the wrong size.)

## Calls into phoenix (menuext.c)

The own menus ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#how-the-own-menus-work)) call two
phoenix functions, on the UI thread, from the menu selection callback (as phoenix's own
sub-menu items and Return items do):

| Address | What it is | Size |
|---|---|---|
| `0x41e8c` | `menu_open(activity, menu id, sync)`: rebuilds the side menu from a menu resource, makes it phoenix's current menu, calls `sync(activity, id)`, shows it | 396 bytes |
| `0x6ca50` | Utility's sync: writes the current Language, Sound and so on into Utility's items | 1776 bytes |

Before the first call, an FNV-1a 32 hash of each whole function (code and literal pool)
must match phoenix 20250418's (`0x665e670a`, `0xff893109`). If either differs, the Apps
item is left out of Utility and nothing is called; the other menu items still work.

## Files phoenix is pointed to

| Path | Written by | Why |
|---|---|---|
| `/tmp/dsomod-menuext/<menu>.xml` | menuext.c | menu file with dsomod items (rewritten at each build) |
| `/tmp/dsomod-menuext/log` | menuext.c | menu log, below 32 KB |
| `/tmp/dsomod-toast` | `dsomod toast`, watchdog, Quick Save | one message for phoenix's toast; deleted when shown |
| `/tmp/dsomod-safe-mode` | watchdog | read at startup: safe mode (above) |
| `/tmp/dsomod-report.hooks` | phook.c, for every hook (`phook_report`) | the boot report: one line per check ([below](#check-list-and-boot-report)) |
| `/tmp/dsomod-overlay` | `dsomod overlay`, the measurement logger, the Bode plot, Math → Harmonics, `dsomod arb` (`ovl.c`) | mapped read-only by povl.c: what to draw in the wave area |
| `/tmp/dsomod-overlay.log` | povl.c | at most 20 lines: hook state, plot sizes |
| `/tmp/dsomod-spec.shm` | the spectrum analyzer's job, the meter's job and pspec.c | mapped read-write by both: samples, keys, the analyzer's picture, `full` ([above](#a-full-screen-of-dsomods-own)) |
| `/tmp/dsomod-lent` | `settings_lent()` | the process whose settings phoenix must not store ([above](#settings-that-are-only-lent-pkeyc)) |
| `/tmp/dsomod-lanes` | `dsomod la lanes run` (`la_lanes.c`) and pla.c | mapped read-write by both: the D0–D7 lanes, phoenix's time base and position |
| `/tmp/dsomod-lanes.log` | pla.c | at most 20 lines: hook state |
| `/tmp/dsomod-theme/` | ptheme.c | phoenix's skin file with the theme's colours |
| `/tmp/dsomod-wave.stats`, `/tmp/dsomod-theme.stats`, `/tmp/dsomod-ui.stats` | pwave.c, ptheme.c, pui.c | timings ([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md)); `dsomod bench` reads them |
| `/tmp/dsomod-layer.stats` | phwl.c | every 5 s: frames, those with the traces in the layer, waits for the LCD, the time for clearing |
| `/tmp/dsomod-copy.stats` | pcopy.c | every 5 s: frames, the share of the tiles put back and copied, whole copies, and with `/tmp/dsomod-copy-check` the pixels that differed |
| `/tmp/dsomod-text.log` | ptext.c | with `/tmp/dsomod-text-debug`: each distinct string once, who drew it |
| `/tmp/dsomod-draw.log` | pui.c | with `/tmp/dsomod-draw-debug`: each distinct shape or picture call once (function, canvas, clip, rectangle, colour, picture name) |
| `@dsomod-scpi` (abstract unix socket) | pscpi.c | SCPI requests from `dsomod web` |
| `/dso/app/home/wave/N.arb` | phoenix, after `:DDS:ARB:DAC16:BIN` from `dsomod arb` | phoenix's own files for the slots ARB1–ARB4; read back by dsomod to check the write ([AWG.md](AWG.md#how-it-works)) |

## phoenix's message bus (hw.c)

phoenix hears of a USB stick over D-Bus: mdev runs `/etc/mdev/mount.sh` or `umount.sh`, and they send a signal with
`dbus_snd`. They take the bus's address from `/tmp/dbus_session_bus_address` (through `/etc/profile`).

That file has one writer, `/dso/etc/S30dbus start`, and phoenix runs it itself: libanolis does, in
`get_anolis_dbus` at 0x78fd8, about 2 to 7 s after phoenix has started. The script starts `dbus-daemon` and writes what it
prints into the file. If a bus is already running, the second `dbus-daemon` ends at once ("pid file exists") and prints
nothing. The file is then **empty**, and no later stick reaches phoenix.

Up to 0.13.0 dsomod's `phoenix_start()` started the bus too, so this happened after every restart of phoenix by dsomod.
Since 0.14.0 dsomod never starts it. `BUS_STOP` in [hw.c](../workspace/custom_fw/src/dsomod/hw.c) ends the old bus and removes its pid
file and the address, when phoenix is stopped and again before it is started: a phoenix that died by itself leaves its bus running.

To check on a scope: `wc -c /tmp/dbus_session_bus_address` says 80 some seconds after a restart of phoenix; 1 is the fault.
Whoever starts phoenix in another way must leave the bus alone too. The packages that write the kernel or restore a
backup do it when they fail and bring the screen back without a reboot (`do_update_kernel.sh`, `do_update_kernel_stock.sh`,
`do_update_restore.sh`). The kernel packages published up to 0.14.0 are those of 2026-12-13 and still start the bus there.
Update works all the same: the stick is in the port when phoenix starts, and phoenix goes on taking it for plugged in, also after it has been to the PC
and back (tried in the emulator, with the address emptied by hand).

## Check list and boot report

Every hook that depends on phoenix's or libanolis's code checks that code first, and
writes one line about the result to `/tmp/dsomod-report.hooks`: on, or why not.
`dsomod report` puts those lines next to what can be checked from the files.

* **Utility → System → Hook Report**: one line in phoenix's message box, for example
  `Hooks 10 on, 0 off, none stock; phoenix known`. If a hook stayed stock, the line
  names the first one.
* **dsomod menu → Tools → Boot report**: the whole report.
* `dsomod report` on a console. `dsomod report -v` adds what each hook checks;
  `dsomod report short` prints the one line.

In the emulator, with the theme candy-scope:

```
phoenix    known build 20250418
libanolis  known build 20250418
exports    55 of 55 libanolis functions nograb.so uses
mode       hooks on, phoenix pid 10214
hooks (/tmp/dsomod-report.hooks):
  shim       on    pid 10214
  theme      on    candy-scope
  chn_colors on    0x71d78 and 0x71ef8 jump to dsomod's colours
  scpi       on    abstract unix socket @dsomod-scpi
  meas       on    #MEAS: all measurements at once
  arb        on    DAC16:BIN with the length guard
  record     on    a half-read record is dropped, a read without a record ends
  alias_note on    FREQ and PERIOD from the counter, and a note, when the points are too few for the signal
  meas_exact on    frequency, period, widths, duty, rise and fall between the samples
  menus      on    47 item(s) from menu.d
  apps       on    Utility > Apps
  frame      on    overlay, theme effects, spectrum screen
  lanes      on    ready for logic lanes in the wave area
  extsync    -     not checked yet (EXT sync)
```

### What is checked

| Check | When | What is compared | If it differs |
|---|---|---|---|
| phoenix | `dsomod report` | SHA-256 of `/dso/app/phoenix` with [the table above](#what-dsomod-was-built-against) | `OTHER BUILD` and its hash. The hooks below still check their own code |
| libanolis | `dsomod report` | SHA-256 of `/dso/lib/libanolis.so.0.0.0` | the same |
| exports | `dsomod report` | each libanolis function `nograb.so` looks up by name is a defined function in libanolis's dynamic symbol table. The list is made from the shim's sources at build time (`shim_exports.h`), so a new lookup is in it without a manual step | the missing names are listed. A wrapper whose real function is missing cannot pass the call on |
| `shim` | phoenix starts | `/proc/self/exe` is `/dso/app/phoenix`; `/tmp/dsomod-safe-mode` | `safe`: only the keypad fixes |
| `theme` | phoenix starts | the theme named in `theme.conf` has a file | `off`: the stock look |
| `chn_colors` | phoenix starts | 11 and 18 code words at 0x71d78 and 0x71ef8 | `stock`: phoenix's own trace colours |
| `autosave` | phoenix starts | 58 code words at 0x431d4 | `stock`: every settings file is written again after each key |
| `lent` | phoenix starts | three code words at 0x714e0 | `stock`: the settings of a measurement that runs (meter, Bode plot) can be stored as the user's |
| `scpi` | first frame | `CHECK[]`: phoenix's PLT stubs and the USB SCPI thread's code | `stock`: no SCPI socket, so `meas`, `arb` and `record` are stock too. The web page's SCPI, Measure and Arb get no answer |
| `meas` | first frame | `MCHECK[]`: the measurement frame queue's code | `stock`: `#MEAS` answers "measurements off" |
| `arb` | first frame | `ACHECK[]`: `DAC16:BIN`'s handler and buffer | `stock`: lines with `DAC16:BIN` are refused |
| `record` | first frame | `RCHECK[]`: `DATA:ALL?`'s place in a record, phoenix's own cleanup and the functions it calls | `stock`: a record read that was cut off leaves the scope in STOP until the next read ends, and a setting changed during a read can leave a wrong sample rate |
| `meas_slow` | first frame | the FNV-1a hash of the 144 bytes around the call at `0x5d638`, and all of `meas_exact` ([above](#scan-and-roll-all-of-the-screen-is-measured-pmeasc)) | `stock`: a scan is measured by its last few samples |
| `meas_exact` | first frame | the FNV-1a hashes of `meas_compute_channel`, phoenix's two crossing finders, its levels and its 10 small measurement functions ([above](#time-measurements-and-the-counter-pmeasc)) | `stock`: phoenix's own results, in steps of one sample |
| `alias_note` | first frame | the FNV-1a hashes of phoenix's functions for a frame, the counter, its gate, an FPGA register and the memory depth | `stock`: the counter is not read, so a too slow sample rate gives a wrong frequency without a note |
| `smooth` | first frame | the same functions as `alias_note` | `off`: Smooth, Level and Spikes change nothing |
| `stat_digits` | first frame | the FNV-1a hashes of `meas_stats_get` (0x517bc, 116 bytes), `meas_format_stat_value` (0x54544, 80 bytes) and the items' table of units (0xca290, 32 bytes) | `stock`: Measure → Statistics with phoenix's two decimals |
| `place` | first frame | the FNV-1a hashes of phoenix's level finder and its average; libanolis's table of weights `Sa_l`, `Sa_r` | `stock`: the trace is placed phoenix's way, with libanolis's weights |
| `pace` | first frame | the code around phoenix's two waits; the FNV-1a hashes of its frame queue's put and of its question "is the record there?" | `stock`: phoenix's own rhythm |
| `stop` | first frame | the FNV-1a hashes of phoenix's Stop, of its picture of a stopped record, of the question for a trigger, and of the places the Stop key and SCPI pause from | `stock`: a late trigger changes the stopped picture; persistence is cleared at Stop |
| `move` | first frame | the FNV-1a hashes of the two places in the knobs' handler, of the function that draws the last record, of the timer that ends the pause, of the resume, and of the rule for fast turning | `stock`: the capture stops while a position knob turns |
| `keep` | first frame | the FNV-1a hashes of the two places in the state machine that clear the buffer, of the calls that send a channel's position, of the function that sends it, of the two calls that store samples and that function, and of the scan's gap | `stock`: Roll and Scan start anew after each change |
| `input` | first frame | the FNV-1a hashes of the functions that send the relays' word (`0xc3580`, `0xc0134`), an offset DAC (`0xc0174`), 4 bytes to the FPGA (`0xc3560`) and of `verti_hw_set_gain` (`0xbb990`); another phoenix: the waits stay |
| `cover` | first frame | the FNV-1a hashes of the two measurement functions and of the one that sets their texts | `partly`: no drawing under a covering screen, but measurements go on |
| `zoom` | first frame | the FNV-1a hashes of 11 functions: the main and the Zoom window's time base and position, frame allocation and release, the picture of a stopped record, the drawing's points and rate | `stock`: Zoom stretches the picture's points |
| `math` | first frame | `cover`'s jump is there; the FNV-1a hashes of the functions and tables for Math's settings, the FFT's window, the listeners | `stock`: phoenix's floating point, no average, one position for all, the centre frequency gets lost |
| `save` | first frame | the FNV-1a hashes of the Save to USB key's function, of Save → Picture and Save → CSV, and of all they call | `stock`: phoenix's own saving; `20-bmp2png` turns its pictures into PNG |
| `columns` | first frame | the FNV-1a hashes of libanolis's two functions that draw a trace's columns and dots | `stock`: the same picture, fewer frames a second where a trace is dense |
| `console` | start | where phoenix's printed text goes: the serial console after a boot, `/dev/null` when dsomod started it (phook.c) | `off`: it did not go to the console, nothing to do. In safe mode, and for a phoenix started by hand in a terminal, the text stays |
| `layers` | first frame | the display engine's registers as the kernel's driver should have set them (phwl.c, [DISPLAY_LAYERS.md](DISPLAY_LAYERS.md)) | `off`: the traces are drawn into the frame, the same picture. Off as well while `/tmp/dsomod-layer-off` is there |
| `fft_view` | the call at 0x2bdc0 in the function that draws the FFT's view (0x2bdac) | the function's 768 bytes (FNV-1a 0xc93e441e) | `stock`: the graticule and its labels are drawn for every picture, slower, the same picture. It asks phoenix for two labels (0x60428) and the span (0x2bc78) and reads the centre (0x996dc0) to see whether they changed |
| `tiles` | first frame | the FNV-1a hashes of libanolis's three functions that fill, draw over and copy the wave area | `stock`: every frame is copied whole, the same picture. Off as well while `/tmp/dsomod-copy-whole` is there |
| `fpga-regs` | first register after the first frame | the FPGA's version from the kernel and 32 times by hand; bits 6 and 11 of 64 statuses, and of each one later | `off`: registers go through the kernel, as before 0.15.0. Not there with `/tmp/dsomod-fpga-noregs` |
| `lists` | first menu build | the FNV-1a hashes of libanolis's choose_button and radio functions | `stock`: a press steps to the next value |
| `menus` | first menu build | libanolis's menu functions; `NATIVE_MENU` in `dsomod.conf` | `off` with `NATIVE_MENU=0`; `stock` when functions are missing. phoenix's menus stay as they are |
| `apps` | first menu build, if an item opens one of dsomod's own menus | the FNV-1a hashes of phoenix's menu_open and Utility sync; the menu resources | `stock`: no Apps, System and Spectrum menus; the other items stay |
| `frame` | first frame | the first two words of `anolis_wave_plot_get_canvas_pixcels_rgb565` | `stock`: no overlay, theme effects or spectrum screen |
| `lanes` | first frame | the same words, and the FNV-1a hashes of three horizontal getters | `stock`: no D0–D7 lanes |
| `gen_box` | first frame | FNV-1a of phoenix's listener for the generator, `0x776c8` (476 bytes), so that its settings (184 bytes at `0x997b98`) are where they should be | `stock`: after a change by SCPI or the web page the generator's box shows the old values until something else repaints it |
| `trig_vdiv` | first frame | `CHECK[]` in `ptrig.c` ([above](#model-listener-ptrigc)); the three V/div events have listeners | `stock`: no listener, phoenix's own V/div behaviour; On V/div then changes nothing |
| `trig_level` | first frame | `CHECK[]`, then `LCHECK[]`: the state badge's function, the sweep, channel on, the FPGA register read ([above](#the-edge-level-ptrigc)) | `stock`: phoenix's own bands; Auto Level and Sensitivity then change nothing |
| `deep` | first frame | the call at 0x5d750 and the FNV-1a hashes of the functions in [the table above](#records-for-the-spectrum-pdeepc) | `stock`: the spectrum analyzer has the samples on the screen only |
| `fpga-read` | first long record | the first piece read both ways, then three more in every record ([Faster records](SPECTRUM_ARCHITECTURE.md#faster-records)) | `stock`: long records come at the kernel's pace. Not there: no long record was asked for yet |
| `fpga-io` | first block read of phoenix | its first 8 block reads, then every 64th, read by the kernel too ([100 MHz and DMA](SPECTRUM_ARCHITECTURE.md#100-mhz-and-dma)) | `off`: the kernel reads phoenix's blocks |
| `fpga-dma` | when the DMA is given up | why: it did not finish, or its pages moved ([100 MHz and DMA](SPECTRUM_ARCHITECTURE.md#100-mhz-and-dma)) | `off`: the processor reads at 50 MHz. Not there: the DMA works, or was never tried |
| `extsync` | first EXT sync | four code words before each of the two frame queue calls; a free page for the veneers | `stock`: EXT sync counts arms instead |

### The file

`/tmp/dsomod-report.hooks` is text, one line per check:
`NAME<TAB>STATE<TAB>DETAIL`. Other programs, such as the web page, can read it as it is.

* `nograb.so` writes it from inside phoenix. Each phoenix start empties it and writes
  `shim` first, with `pid N` in DETAIL. The other lines follow as each hook is set up.
  When a name appears twice, the last line counts.
* STATE is `on` (in use), `off` (a setting turned it off), `stock` (phoenix or libanolis
  is not as expected: the hook does nothing there, and phoenix behaves as it would
  without dsomod) or `safe` (`shim` only: watchdog safe mode).
* A name with no line has not been checked yet. Some hooks check only when they are
  first needed.
* The file belongs to the running phoenix only if the `shim` line's pid is phoenix's
  pid. `dsomod report` compares them and says so. With safe boot (`dsomod safe`),
  phoenix starts without `nograb.so` and writes no file.
* NAME and STATE are fixed words. DETAIL is for people and may change.

`dsomod report` keeps the two SHA-256 values in `/tmp/dsomod-report.ident`, with each
file's size and time, so that only the first run after a boot hashes the files.

## Turning hooks off

| What | How |
|---|---|
| everything | uninstall 60-dsomod (removes the `LD_PRELOAD` lines from `/dso/app/app`) |
| everything but the keypad fixes, for one run | create `/tmp/dsomod-safe-mode`, then `dsomod phoenix-restart` |
| menu items | `NATIVE_MENU=0` in `/etc/dsomod/dsomod.conf`, then `dsomod phoenix-restart` |
| colors | `dsomod colors reset`, then restart phoenix |
| even frames | Display > Refresh = Stock, or `dsomod theme pace stock` (live) |
| smoothing | CH1 and CH2 menus: Smooth and Spikes = Off (live) |
| the settings save | `KEEP_AUTOSAVE=1` in `/etc/dsomod/dsomod.conf`, then `dsomod phoenix-restart` |
| dsomod's graphics engine | Display > Renderer = Stock, or `dsomod theme engine stock` (live) |
| themes | `dsomod theme set stock` (phoenix restarts) |
| D0–D7 lanes | Decode → D0-D7 = Off, or `dsomod la lanes 0` |
| network SCPI | stop the network (`dsomod-net disable`); the thread still waits on its socket but nothing connects |

## Adding a hook

* Prefer interposing an exported libanolis or libc function to patching phoenix code.
* If an address is unavoidable, check the code and literals you rely on before using it,
  as `code_is()` and `CHECK[]` do. If the check fails, do nothing.
* Never call `stat`, `dlsym` or other functions that bind to a glibc newer than 2.23. The
  `make` target checks `nograb.so`'s symbol versions and fails the build.
* Keep work on phoenix's UI thread short. Anything slow belongs in a separate process or
  thread.
* Report the check's result with `phook_report(name, state, detail)`, and add the name
  to `HOOKS[]` in `report.c` and to the [check list](#what-is-checked).
* Write the hook into the tables above, and test it in the suniv emulator
  ([emulator.md](emulator.md)) before it goes into a package.
