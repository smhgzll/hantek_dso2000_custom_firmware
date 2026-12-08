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
2. **Code patches**: two phoenix functions are replaced by a jump, after every word of
   their code has been compared with the expected code.
3. **Calls into phoenix**: the SCPI thread calls phoenix functions at fixed addresses,
   after checking the instructions and literals it relies on.

`nograb.so` checks `/proc/self/exe` when it loads. In any process other than
`/dso/app/phoenix` it does nothing. Programs started by phoenix inherit `LD_PRELOAD`,
and this check keeps the hooks out of them.

**Safe mode.** If `/tmp/dsomod-safe-mode` exists when phoenix starts, `nograb.so` turns
off every hook except the keypad fix (`EVIOCGRAB`) and the message file. The watchdog
creates it after phoenix died quickly twice in a row after a restart, and deletes it at
the next boot. It rules dsomod's hooks out as the cause of the crashes.

## Interposed functions

| Function | File | What dsomod does | Off when |
|---|---|---|---|
| `ioctl` | nograb.c | `EVIOCGRAB` returns 0 without grabbing the keypad. Everything else goes to the kernel. | never (needed for the menu hotkey) |
| `anolis_wave_plot_create` | phook.c | sets the grid color on each new wave area | no `GRID=` in colors.conf |
| `anolis_wave_plot_backgroud` | phook.c | paints the black pixels of the wave background with `BG`; starts the SCPI thread once; shows `/tmp/dsomod-toast` (`menuext_tick()`, about once a second) | no `BG=`; SCPI: checks below; the toast file is read even in safe mode |
| `anolis_wave_plot_foregroud` | povl.c | after phoenix's own call: draws dsomod's overlay (text boxes, graphs: `overlay.h`) into the wave area's RGB565 frame, `plot + 0xac`, before phoenix copies it to the screen | no live overlay panel; libanolis check below fails; plot smaller than 400 × 200 |
| `anolis_mmap_create` | phook.c | recolors channel pictures in `res_drawable.bin` while it is mapped | no channel color set |
| `anolis_picture_create_with_file` | phook.c | recolors channel pictures loaded from `res/drawable/*.ico` | no channel color set |
| `util_xml_parser_create` | menuext.c | serves a copy of a menu file with dsomod items added | `NATIVE_MENU=0`, no items for this menu |
| `anolis_menu_builder_build_with_rootpath` | menuext.c | after the build: finds, checks, renumbers the dsomod items | as above |
| `anolis_menu_set_on_options_item_selected` | menuext.c | puts the dsomod dispatcher in front of phoenix's callback | `NATIVE_MENU=0` |
| `anolis_menu_set_item_status` | menuext.c | passes through; with `NATIVE_MENU_DEBUG=1` logs changes to dsomod items | always passes through |
| `anolis_menu_turn_page`, `anolis_menu_turn_page_num` | menuext.c | pass through; with `NATIVE_MENU_DEBUG=1` log the page | always pass through |

The menu hooks are described in [NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md).

## Code patches (phook.c)

| Address | phoenix function | Checked | Patch |
|---|---|---|---|
| `0x71d78` | channel → color, used for traces | 11 words (code and literals) | `ldr pc, [pc, #-4]` → `chn_color()` |
| `0x71ef8` | channel → color, used for labels, markers, menus | 18 words | same |

Both are patched only if both match and lie in the same page. Otherwise neither is
patched. The patch is made only when a channel color is set in
`/etc/dsomod/colors.conf`. `chn_color()` returns phoenix's own palette color for channels
without a setting. Data addresses used: settings `0x9976cc` (color index at `+36+ch`) and
palette `0xcb1b4+52`.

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

Before it starts, it checks 40 words in the PLT stubs, in the USB SCPI thread
(`0x8dbe4`) and in the setup function. If any word differs, the thread does not start
and phoenix behaves as stock.

The fast measurement command `#MEAS` (used by the web page) uses another set of
addresses: `0x33930`, `0x543c4`, `0x9313c`, `0x31d28`, `0x541b8`, `0x54228`, `0x5af1c`,
`0x544d0` and data at `0x98ce90` and `0xea838`. They are checked by a second table of 45
words. If it does not match, `#MEAS` answers "measurements off" and plain SCPI still
works. Its answer ends with the measurements on the screen (Measure → Type), from phoenix's
list at `0x98ce90 + 0x40`; the measurement logger ([LOGGER.md](LOGGER.md)) uses it. The
details are in the comment at the top of `pscpi.c`.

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
`#CAPS` (not SCPI) answers `blocks arb` (`blocks` alone when the table did not match);
an older `nograb.so` passes it to phoenix, which answers nothing. `dsomod arb` sends no
block without `arb` ([AWG.md](AWG.md)). phoenix's own USB path (`/dev/usb_tmc`) has no
such check and is not changed.

## Files phoenix is pointed to

| Path | Written by | Why |
|---|---|---|
| `/tmp/dsomod-menuext/<menu>.xml` | menuext.c | menu file with dsomod items (rewritten at each build) |
| `/tmp/dsomod-menuext/log` | menuext.c | menu log, below 32 KB |
| `/tmp/dsomod-toast` | `dsomod toast`, watchdog, Quick Save | one message for phoenix's toast; deleted when shown |
| `/tmp/dsomod-safe-mode` | watchdog | read at startup: safe mode (above) |
| `/tmp/dsomod-overlay` | `dsomod overlay`, the measurement logger, the Bode plot, Math → Harmonics, `dsomod arb` (`ovl.c`) | mapped read-only by povl.c: what to draw in the wave area |
| `/tmp/dsomod-overlay.log` | povl.c | at most 20 lines: hook state, plot sizes |
| `@dsomod-scpi` (abstract unix socket) | pscpi.c | SCPI requests from `dsomod web` |
| `/dso/app/home/wave/N.arb` | phoenix, after `:DDS:ARB:DAC16:BIN` from `dsomod arb` | phoenix's own files for the slots ARB1–ARB4; read back by dsomod to check the write ([AWG.md](AWG.md#how-it-works)) |

## Turning hooks off

| What | How |
|---|---|
| everything | uninstall 60-dsomod (removes the `LD_PRELOAD` lines from `/dso/app/app`) |
| everything but the keypad fix, for one run | create `/tmp/dsomod-safe-mode`, then `dsomod phoenix-restart` |
| menu items | `NATIVE_MENU=0` in `/etc/dsomod/dsomod.conf`, then `dsomod phoenix-restart` |
| colors | `dsomod colors reset`, then restart phoenix |
| network SCPI | stop the network (`dsomod-net disable`); the thread still waits on its socket but nothing connects |

## Adding a hook

* Prefer interposing an exported libanolis or libc function to patching phoenix code.
* If an address is unavoidable, check the code and literals you rely on before using it,
  as `code_is()` and `CHECK[]` do. If the check fails, do nothing.
* Never call `stat`, `dlsym` or other functions that bind to a glibc newer than 2.23. The
  `make` target checks `nograb.so`'s symbol versions and fails the build.
* Keep work on phoenix's UI thread short. Anything slow belongs in a separate process or
  thread.
* Write the hook into the tables above, and test it in the suniv emulator
  ([emulator.md](emulator.md)) before it goes into a package.
