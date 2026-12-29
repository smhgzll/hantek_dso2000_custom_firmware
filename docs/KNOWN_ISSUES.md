# Known issues

Problems we know about and have not fixed. Bugs that were fixed are in the
[CHANGELOG](../CHANGELOG.md).
Problems reported with Hantek's own software are in [STOCK_ISSUES.md](STOCK_ISSUES.md).

## dsomod items in phoenix's menus

* **phoenix's screen stands still while an item's command runs**, for up to 3 s. The
  commands run on phoenix's UI thread. The current ones take well under a second in the
  emulator. `Net Info` waits up to 0.6 s for a fresh network status when the last one is
  older than 10 s.
* **The message is one line of about 60 characters.** phoenix's toast cannot show more;
  longer text is cut off.
* **Up to 0.18.0, phoenix can stop when a message comes while a menu is being painted.**
  Seen in the emulator with the Stock theme when items of Utility → System were pressed
  quickly one after the other (in 3 of 3 runs, after 13 to 120 seconds). The
  screen comes back by itself after 10 to 15 seconds. After several stops in a row it comes
  back in safe mode, without dsomod's menu items: switch the scope off and on. Corrected
  in 0.19.0 ([why](PHOENIX_HOOKS.md#two-threads-phook_uih)).
* **The first press on an Off/On item only selects it**, as with phoenix's own items, so
  `Network` needs two presses the first time. Items with three values or more open a list
  ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#lists)).
* **The regression test covers the Utility menu only.** The items in Save/Recall,
  Decode, Measure, Wave Gen and Math were tried by hand in the emulator.
* **Not tested on a real scope yet**, only in the emulator.
* In the emulator, keys pressed while a toast was still shown sometimes did not rebuild
  the menu: phoenix went back to page 1 of Utility. The regression test waits for the
  toast to go away. Whether a real scope does the same is not known.
* In the emulator, a press on `Network` sometimes did nothing. In 3 of the 7 full runs of
  the test recorded so far (0.2.0 to 0.4.0), the first change needed one press more than
  expected. In the other runs, and in three tries by hand, it took the expected two. The
  cause is not known yet. The test allows one extra press and prints how many it needed.

## Boot pictures

* **Snow on the screen for a few seconds at power-on:** the scope runs dsomod's first
  network kernel (6 December 2026; `uname -v` shows a number below `#7`). It copied more
  than the logo to the screen. The network kernel package of 0.11.0 has the
  fix ([kernel.md](kernel.md#patches)); installing it writes the kernel partition, so it is a step of its own
  ([README](../README.md#what-to-install)). Without it, 0.12.0 blacks the snow out as soon as
  the start scripts run.
* **Stripes for about a second before the logo:** the starting kernel uses the memory that
  still shows U-Boot's picture. Hantek's own kernel does that too (seen in the emulator).

## Boot guard and safe mode

* Tested in the emulator only. Whether the real keypad reports a key that is already held
  when the FPGA starts is not known; hold Help until the boot menu shows.
* A power cut while a kernel is written: the kept kernel can be booted from U-Boot's
  prompt on the internal UART ([RECOVERY.md](RECOVERY.md#booting-the-kept-kernel)).
  That UART command was not tried, because the emulator does not run U-Boot. Without a
  UART, and for the device tree, it still needs FEL.
* No kernel is kept when the upper 3 MiB of the kernel partition have a bad block.
  `dsomod kernel info` says whether there is one.

## Display themes

* **The Update menu with a theme** (any but `Stock`; seen in the emulator, 2026-12-13): the hints
  "Please rotate V0 knob ..." and "Please press F3 ..." lose a few letters at both ends, and
  "Update Firmware" stays on one line and runs over its button. The update itself is not
  affected. With the stock look both are as Hantek drew them. (The first hint stays on the
  screen after the menu closed: phoenix does that itself.)

## Watchdog

* **A hang is seen only when phoenix's main thread stops working** for `HANG_SECS`
  (60 s). A main thread that keeps waking up but no longer does its work is not seen.
  The hang check was tested with a phoenix stopped by `SIGSTOP` in the emulator, not with
  a real hang ([RECOVERY.md](RECOVERY.md#the-watchdogs)).
* **After 4 failures in a row it goes to safe mode, and after 2 more there it gives up
  until the next boot.** The log (`dsomod watchdog`) says so. Power-cycle the scope.
* **The hardware watchdog (`HWWD=1`) was tested in the emulator only.** It is off by
  default. A real kernel hang was not tried.
* The watchdog's "hooks off" step lasts until the next boot (or `dsomod phoenix-restart`
  after deleting `/tmp/dsomod-safe-mode`). With the hooks off the dsomod menu items,
  colors and network SCPI are off; the menu hotkey still works.
* A program that kills phoenix without telling the watchdog (not one of dsomod's
  scripts, not an update package) sees phoenix come back after 10 s. Create
  `/tmp/dsomod_phoenix_stopped` first, as `dsomod phoenix-stop` does.

## Quick Fetch

* In the emulator, phoenix stopped once, about 10 s after a Quick Save from the menu. The
  record had not been read for about 10 minutes before. The watchdog restarted phoenix,
  and the file was complete. That run had no debug output, so whether phoenix first
  answered "no data yet" is not known. Later Quick Saves did not stop phoenix: from the
  menu, from the shell, after 600 s without a read, and with those answers. A way to the
  same crash was found later and closed (0.10.0): a record read that was cut off, then
  Run, then the next read ([QUICK_FETCH.md](QUICK_FETCH.md#file-format)). Whether that
  was the cause here is not known.
* **Older emulator builds froze phoenix's UI while a record was read**, in 2 of 4 tries
  of the same steps: memory depth 400K, then 4K, then 40K, then a record read (`dsomod
  wave`). The read never ended, every later SCPI call timed out, and keys did nothing until
  phoenix was restarted (`dsomod phoenix-restart`; the watchdog does not notice a hung
  phoenix). Seen once more while testing segmented memory (0.9.0): memory depth 40K, a
  capture, 400K, 4K, all over SCPI, then Acquire → Segments; every SCPI call timed out.
  The cause was the emulator's FPGA model of that time: it never said that the compressed
  view of a deep record was ready (status register 13 bit 5), so after the 400K step
  phoenix's FPGA thread waited for it for ever, holding the lock that phoenix's SCPI
  handler for the record waits for. The model sets that bit since 0.9.0, and the
  400K → 4K → 40K steps, each followed by two record reads, did not freeze in 3 tries:
  not seen any more in the emulator. The Segments steps were not repeated. On a real
  scope this would need an FPGA that never finishes a compressed view; that is not known
  to happen. If it did, the UI would stop too: the SCPI handler holds phoenix's event lock
  while it waits, as phoenix's own USB SCPI thread does. Do not change the memory depth
  while Quick Save, the Bode plot or Math → Harmonics reads a record.
* Records of more than 4K points were checked in the emulator only, against its own FPGA
  model: 40K, 400K, 4M (both channels) and 8M (CH1 alone) have the right length and
  sample rate and no breaks ([QUICK_FETCH.md](QUICK_FETCH.md#checks-done-emulator)). In
  the emulator a 400K record took 44 s to read and an 8M one 4.4 min; on a real scope
  the time is not known.
* Not tested on a real scope. Records are up to 4M points per channel, 8M with one
  channel on.

## Restore and generator calibration

* Neither package has been run on a real scope yet. Make a fresh backup before using
  either.
* The emulated EEPROM answers at once. A real 24C02 is busy for a few milliseconds after
  each byte; `dsomod eeprom-write` retries for up to 50 ms per byte, but that path has
  not run yet.
* The restore package never writes the boot loader (`mtd0`): that needs FEL. It refuses
  `/dso` (`app`) and the root file system (`rootfs`) while dsomod is installed: install the
  uninstall package first ([RESTORE.md](RESTORE.md)).
* The USB fix package (0.9.0) ran in the emulator only, with a test file in place of the
  factory one. Whether removing `Square_cusp.tmp` cures a real scope's USB problem is open.
* `rootfs` and `dtb` (0.9.0) ran in the emulator only. A write that fails part way and a
  power cut during a restore were not tested: the emulated flash does not fail.
* Whether the gencal coefficients make the generator output right was not measured: the
  emulator has no generator output. The formula and the data layout are DavidAlfa's,
  checked against a real DSO2D15's stored values only.

## Network

* Turning the network off (Utility → System → Network → Off, or the dsomod menu) also ends web and
  SSH sessions. Turn it back on at the scope.
* **Until a password is set, anyone on the network who opens the web page first can set
  it.** The default `admin` only reaches the password form ([SECURITY.md](SECURITY.md)).
  Set it right after the network setup, or with `WEB_PASSWORD=` in `dsomod_wifi.txt`.
* Without HTTPS (off by default) the web page uses plain HTTP, and passwords cross the
  network readably.
* **HTTPS was tested in the emulator only.** The emulator forwards only ports 22, 80 and
  5025, so it ran on guest port 5025 there. A full handshake took 0.2 s (EC key) and
  0.55 s (RSA-2048) in the emulator; not measured on a scope. With the certificate the
  scope makes itself, browsers warn until it is trusted: compare the SHA-256 with
  `dsomod web --cert`. SCPI over TCP (port 5025) stays plain text, password included.
* Network SCPI (port 5025) has no password unless one is set (Utility → System → SCPI Lock).
* **`NET_ALLOW` is a check inside dsomod's services, not a firewall.** The network kernel
  has no netfilter, so the ports still answer the TCP handshake from every address. The
  firewall kernel package adds a packet filter (`FIREWALL=1`); it was tested in the
  emulator only, and so was the package itself
  ([kernel.md](kernel.md#the-firewall-kernel)). mDNS, DHCP
  and programs of plugins do not check the list. Open SSH sessions stay open when the
  list changes ([SECURITY.md](SECURITY.md#who-may-connect-net_allow)).
* Only the TP-Link TL-WN722N **v1** has been used on a real scope. All the other WiFi and USB Ethernet
  drivers, and the internet of phones over USB (0.19.0), were tried in the emulator only, most of them without the
  hardware: they load and are chosen by the adapter's ID, more is not known
  ([what was tried](guides/network-adapters.md)). WiFi 6 sticks work only with
  MediaTek's MT7921AU chip and not beside another WiFi adapter; WiFi 7 sticks do not work.
  Networks that allow WPA3 only do not work with any adapter.
* **Network over the back USB port (`USB_NET`) has not been tested with a PC**, and not at
  the same time as the USB serial console: they do not fit in the USB controller together
  (see [NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#network-over-the-back-usb-port-phase-3-050-not-tested-with-a-pc)).
  Turning the network on turns the console off, and the other way round (dsomod menu →
  Tools → Back USB port). If the back port misbehaves with `USB_NET` on, choose the
  console or *USBTMC only* there (or `dsomod usbport console`) and restart.
* The clock: with a summer time rule the hour changes at the next question to the time
  server (within 6 hours), not at the minute. Time Sync works only as a WiFi client or
  wired, not as an access point; there the web page can set the clock
  ([CLOCK.md](CLOCK.md)). An RTC module was not tested on a scope.
* mDNS was tested with unicast queries in the emulator only, not with Bonjour or
  `avahi-browse` on a real network.
* HTTPS (`HTTPS=1`) was tested only in the emulator, from the PC through QEMU's port
  forwarding, with HTTPS on port 5025. Not tested: a browser on a real network, port 443,
  and how long the first handshake takes on a real scope.
* The dsomod menu's Network screen shows only the first 11 of the 32 bytes of the
  certificate's SHA-256. The whole fingerprint is in Show log and in `dsomod web --cert`.

* **0.16.0 only, repaired in 0.17.0**: a WiFi adapter (AR9271) can stop to send while it still receives: the scope works on but is not reachable,
  and the kernel says nothing. Seen on a real scope while a screen saver's pictures went to the web page
  ([more](SCREENSAVER.md#wifi-and-the-saver)); anything that sends much at once may do it. It is a mistake in the kernel's
  USB driver that the hub module of 0.16.0 brought to light. Update to 0.17.0. Until then take the adapter out, wait 5 seconds and put it in again, or
  switch the module off with a line `USB_HUB=0` in `/etc/dsomod/network.conf` and restart the scope (a hub then does not work).
  From 0.17.0 on the module puts the mistake right ([how](RTLSDR.md#a-hub-at-the-scopes-port)), and
  `dsomod-net` starts an adapter again whose router does not answer any more.

## USB keyboard and mouse

* Before 0.16.0 a hub with a USB stick, a USB network adapter, a keyboard and a mouse was one
  device too many (`int hwep alloc failed`): the last one plugged in got no endpoint and did
  nothing. On a real scope a wireless keyboard's receiver beside the WiFi adapter and an
  RTL-SDR stick made the network break off. Now they [share an
  endpoint](RTLSDR.md#a-hub-at-the-scopes-port), but only while the network kernel runs and
  a network is set up.
* After phoenix builds a menu again, the first "next page" press (F6, or the panel's own
  key) is ignored. Press it again.
* Also too many in the emulator: hub, USB stick, network adapter, logic analyzer and mouse. Without the stick the other four work together.
* phoenix closes its own lists 3 s after the last key. A click on a value after that only meets the wave area.
* With `MOUSE_POINTER=0` the Up and Down keys turn the V0 knob the old way: Down goes up in phoenix's lists. The web page's arrow keys do the same.
* Keyboards and mice were tested in the emulator only (QEMU's `usb-kbd`, `usb-mouse` and `usb-tablet`).
  See [USB_INPUT.md](USB_INPUT.md).

## Logic analyzer

* **Long captures need a lower rate (0.20.0).** On one user's DSO2D15 an FX2 analyzer and an SLogic8 U2 work up to
  2 MHz, but with the largest buffer only 250 kHz (FX2) and 1 MHz (SLogic8 U2) are reliable. A rate that is too high is
  reported, not hidden: the capture stops with a message. The code after 0.20.0 has a longer reserve and does less while
  the analyzer sends; whether that is enough on a real scope is not known yet
  ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#when-samples-go-missing)).
* Behind a full-speed (USB 1.1) hub the analyzer runs at 12 Mbit/s: about 1 MHz at most.
  A USB 2.0 hub has not been tried on the scope. The web page's Logic tab with a WiFi
  dongle or a wired USB adapter needs a hub, as both sit on the front port; only a network
  over the back port (`USB_NET`) leaves the front port to the analyzer.
* The analyzer needs one of the USB controller's three receive endpoints (see the keyboard
  section above). With a hub full of other devices it may get none.
* phoenix is stopped while the analyzer screen is open; the analog channels do not run
  then.
* EXT sync of the D0–D7 lanes was tested in the emulator only. fx2lafw's delay from PA1
  falling to the first sample is not measured (`set ext_offset` corrects it), and the
  scope's EXT input threshold with the FX2's 3.3 V output has not been tried
  ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#ext-sync-lanes-aligned-with-ch1ch2-one-wire-experimental)).
* `.sr` files open in sigrok-cli 0.7.2 (libsigrok, the library PulseView uses); the
  PulseView window itself has not been tried.
* The web page's Logic tab was tested in the emulator only. It holds the whole capture in
  the browser (one byte a sample, plus the edges); a capture of tens of millions of
  samples needs that much memory in the browser.

## Arbitrary waveforms

* Not tested on a real scope yet. The emulator's generator plays the slot's samples
  exactly; a real generator's DAC and output filter are not modelled, so how sharp edges
  (`Exp Fall`, `Stairs`, `Trapezoid`) come out is not known. See [AWG.md](AWG.md#limits).
* Writing a slot sets Wave to that slot, and the output changes at once. Switching to a
  slot that has never been filled makes phoenix show "Please download data from the host
  computer or get data from the U disk" until the block has arrived.
* dsomod waits 1.5 s after it switches Wave before it sends the block. Without the wait,
  phoenix's two table loads mixed in the emulator (2 of 3 writes). The wait was enough in
  7 of 7 writes there; on a real scope it has not been measured.
* `Arb Slot` does not follow Wave Gen → Wave; it shows its own choice.
* Only the latest menu request waits to run: a shape for another slot within 1.2 s
  replaces the first.
* phoenix's own `:DDS:ARB:DAC16:BIN` from a PC over USB does not check the block's
  length (an 8192-byte buffer). dsomod's network and console SCPI check it; phoenix's USB
  path is phoenix's own and is not changed.

## Web Analyzer and Arb editor

* Not tested on a real scope yet. In the emulator the page was tested with 4K-point
  records only; whole records of 400K to 8M points were read with `GET /api/wave?fmt=raw`
  (44 s to 4.4 min in the emulator), not with the page. How long a record of millions of
  points takes over WiFi, and how the browser copes with it, is not known. The sample
  limit (default 400K) makes a larger record come as an overview.
* Each record read pauses phoenix's acquisition and screen for a moment, like Quick Fetch.
  `Auto` does it every 2, 5 or 10 s. Don't change the memory depth while a read runs: the
  freeze seen in older emulator builds ([Quick Fetch](#quick-fetch)) would hit every reader.
* The Analyzer's values and FFT come from the 8-bit record. They are not phoenix's
  measurements and have an 8-bit ADC's resolution.
* The Analyzer's time axis starts at the record's first sample, not at the trigger.
* A name for an Arb slot that has characters other than ASCII shows `?` for each of them in
  the scope's preview; the page and `dsomod arb status` show the name as it was typed.
* The Arb editor keeps its wave in the browser (`localStorage`), per browser and address.

## Installation

* `/etc/dsomod/dsomod.conf` is only written on the first install. An installation that
  started before `HOTKEY=1` became the default keeps `HOTKEY=0`; change it by hand. New
  settings (`NATIVE_MENU`, `NATIVE_MENU_DEBUG`) default to on/off without a line in the
  file, so they need no change.
* Overclocking has not been confirmed on a real scope by this project. The community's
  safe limits are in the root README.
* **The boot splash makes the boot scripts about 0.8 s slower in the emulator**: it reads
  its program and data from the flash while rcS runs on the one CPU. From the kernel to
  phoenix the difference was within the spread between boots. Not measured on a real
  scope. `SPLASH=0` takes the cost away ([SPLASH.md](SPLASH.md#boot-time)).

## Plugins

Experimental feature `PLUGINS` ([PLUGINS.md](PLUGINS.md)).

* A plugin's page script runs with the web login: it can call every API. Its programs
  run in a sandbox ([PLUGINS.md](PLUGINS.md#the-sandbox)), tested in the emulator only.
* dsomod ships no trusted plugin key. The examples are not signed: sign them with your
  own key or allow unsigned plugins (Utility → System → Unsigned). A key is added only at
  the console or over SSH (`dsomod plugin key-add`).
* `phoenix-start` is not sent at boot: phoenix starts before dsomod's services, which
  send `boot` then.
* A plugin's script stays in an open web page after the plugin is turned off or removed,
  until the page is loaded again.
* While Measure → Plugin Meas is on, phoenix pauses its acquisition for a moment every
  2 s to hand over the record, as for every record read. The plugins get at most 20,000
  samples a channel (every k-th sample of a longer record).

## Themes and graphics engine

* dsomod menu → Tools → Features: the hint line is drawn over the footer, because the list is
  long.
* Picking a theme restarts phoenix (about 10 seconds): phoenix reads its pictures and
  skin colours only when it starts. Wave Look, Grid Style, Effects and Renderer change at
  once.
* Side menu items, arrows and the level markers are dsomod's; other pictures in menus
  (the Grid item's icon, the Sound item's speaker) are phoenix's, recoloured. Dialogs
  are still phoenix's drawing, in theme colours. The cursor and trigger lines keep
  phoenix's dashes and marks; only their colours follow the theme.
* The record bar is worked out from the values phoenix shows (H, D, sample rate, record
  length, state). That the record is centred on the screen while running comes from the
  emulator's FPGA model; on a scope, and with record lengths other than 4K, it is not
  checked yet (the emulator models them since 0.9.0, but the bar was not tried with
  them). "4Kpt" is taken as 4000 points (the emulator's record has 4064), so the bracket
  can be a pixel or two off.
* The wave area cannot grow wider than 770 pixels: phoenix's time map is fixed at 15.4
  divisions ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)).
* After a phoenix restart the record bar stays empty for a while.
* The status bar follows Display > Renderer at once only with the libanolis of phoenix
  20250418 (its code is checked first). With another one, or if the ten status bar items
  are not where phoenix's layout file puts them, the layout changes at the next phoenix
  restart; `/tmp/dsomod-report.hooks` says why (`layout_switch`).
* An open side menu that is not touched keeps the other look when the renderer is changed
  from the console or the web page (`dsomod theme engine`), until it is drawn again.
  Changed with Display > Renderer itself, the menu follows.
* In phoenix's FFT view the dB grid keeps phoenix's solid lines; only their colour
  follows the theme (the theme's grid colour tinted towards its math colour), not the
  theme's grid style.
* Text in a language other than English, and any character the faces lack, is drawn
  with phoenix's bitmap fonts ([FONTS.md](FONTS.md)).
* The cards in the bottom bar are drawn again whenever phoenix repaints it, about three
  times a second in the emulator. What that costs on a scope is not measured yet.
* All timings come from the emulator ([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md)).
* With a phoenix other than 20250418, the engine stays off, because it depends on that
  libanolis's structure layout ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)).

## Spectrum analyzer (0.10.0)

* Live only while the screen holds 4000 samples or fewer; with more, phoenix has only a
  compressed screen record and the spectrum says NOT VALID. Records up to 40K.
* EMI quasi-peak and CISPR average need at least 20 repetitions; pre-compliance only.
* Levels are not calibrated; no real-time claim. Tested in the emulator only, except that the
  spectrum screen was seen working on a DSO2D15. See
  [SPECTRUM_KNOWN_LIMITATIONS.md](SPECTRUM_KNOWN_LIMITATIONS.md).
* Turned on at a slow time base with the same centre and span as the last time, it keeps the
  slow sample rate: the axis then ends far below the span asked for (for example at 625 kHz).
  Choose a faster time base, or change the span.
* EMI pre-scan: the line "QP of #1: record too short: ... samples needed" is cut off at the
  right edge of the screen.

## What the hardware does

Measured on one DSO2D15 (2026-12-17); other scopes may differ. Firmware cannot change any of it.

* **CH2 looks softer than CH1 with a fast signal.** With the same probe, CH2 shows 7 % more than CH1 at
  50 MHz and about half of it (−5.8 dB) at 150 MHz, from 50 to 500 mV/div, with the bandwidth limit off. The noise
  above 125 MHz is lower on CH2 as well. Measured again with the harmonics of a 10 MHz square wave and the probes swapped in between, so that they drop out, CH2 against CH1 is:
  the same from 10 to 30 MHz, +0.65 dB at 50, +1.1 at 70, +1.6 at 90, +1.1 at 110, −1.35 at 130, −4.5 at 150, −5.95 at 170 and −5.7 at 190 MHz. CH2 also
  shows a signal 0.4 ns later. So the edges of a 50 MHz square wave are rounder there.
  Which of the two channels is nearer to the truth was not measured.
* **Two probes of the same kind are not the same:** one showed a 50 MHz signal 32 % higher than the other on
  either channel. Its compensation was wrong: the front of a 1 kHz square wave stood about 50 % above the flat part. After
  the trimmer in the probe was turned until the top was flat, a 1 MHz square wave of 200 mV read 212 and 204 mV instead of
  264 and 212 (50 MHz was not measured again). So: put both probes on a 1 kHz square wave, the generator's will do, and turn the trimmers
  first. To find out where a difference comes from, swap the probes: what moves with the probe is the probe.
* **The generator's voltage falls with the frequency.** A sine of 2 Vpp had 62 % of its voltage at 10 MHz and 30 % at 25 MHz, the same
  for 0.5 Vpp and on both channels: −3 dB at about 8 MHz, and a square wave's edge is as round as that asks for. Measured with both probes
  (10X) at its output. The channels pass 50 MHz, so it is the generator or the way the probes are connected to it; which one was not found
  out.
* **The probes pick up radio.** Stations between 88 and 108 MHz were about 3 mV rms with the probes
  at 10X and the channels at 1X (30 mV at the probe's tip), enough to trigger on at 20 mV/div. The short ground spring in place of the long
  clip makes the loop smaller (general practice; not measured here).
* **The display is heard by antennas at the input.** Its pixel clock (33.3 MHz) and the picture's data make lines at 66.7, 100.0,
  133.3, 166.7 and 200.0 MHz and broad noise between them, up to 32 dB over the rest at 133.3 MHz with a wire at CH1; at 250 MSa/s and
  slower these fold onto other frequencies too. DAB needs the display off or nearly black for its sound, FM radio loses about 1 dB. An
  input with nothing connected has the same noise with the display on and off. It is the display's cable through the air, so distance
  helps; the display can be switched off on every screen. Everything about it, with a way to compare it yourself: [DISPLAY_OFF.md](DISPLAY_OFF.md#what-the-display-disturbs).
* **The sampling clock moves** by ±0.26 ns, about 1.48 million times a second
  ([TRIGGER.md](TRIGGER.md#what-is-left-the-scopes-clock)).

## phoenix itself

Defects in phoenix 20250418 that dsomod does not change, found in its code; their effect
on a real scope is not known ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#defects-in-phoenixs-fpga-layer)):

* Setting the video trigger's polarity clears the video mode field, and the polarity bit,
  once set, is never cleared.
* The decoder trigger's source and polarity fields overlap in one register.
* The burst count sent to the FPGA is cut to 16 bits.
* The pattern trigger never clears CH4's top bit (no effect on two-channel scopes).
* The ADC self-test's pattern writes send nothing to the FPGA.
* The X cursors' AX/BX readout has the opposite sign of where the cursor is drawn (both
  renderers; seen in the emulator).
* The FPGA's configuration driver (`spi-fpga-tn652.ko`) uses a null pointer when the
  bitstream file is missing, so a damaged `/dso` can also crash the kernel at boot.

## For developers

* Replacing `/usr/lib/dsomod/nograb.so` while phoenix runs crashes phoenix, because the
  library is mapped. `mv` from `/tmp` (tmpfs) to the flash filesystem copies over the
  file. Copy it into the same folder under another name, rename it, then run `dsomod
  phoenix-restart`.
* The same applies to `/usr/bin/dsomod` while `dsomod web` runs: stop the network first
  (`dsomod-net stop`, which also ends SSH sessions). The `dsomod watch` started at boot
  keeps running the old binary (the hotkey, the plugins' `usb-in`, `usb-out` and
  `phoenix-start` events): kill it and start `/usr/bin/dsomod watch` again, or reboot.
* Emulator with a real AR9271 dongle passed through: run `rmmod ath9k_htc` in the guest
  before quitting QEMU or rebooting the guest. Otherwise the host's driver can hang on the
  dongle (see [emulator.md](emulator.md)).
