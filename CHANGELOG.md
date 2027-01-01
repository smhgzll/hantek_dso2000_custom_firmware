# Changelog

## 0.22.0 (2026-12-31, pre-release): more pictures a second, and an Auto that finds the signal

Several of these faults of Hantek's software were found by looking for what DavidAlfa's published change lists for this scope describe. The code is dsomod's own.

### Added

* **Zoom of a stopped record shows what the memory holds.** Hantek's Zoom window stretches the points of the picture (4000 a channel, however long the record is).
  Stopped, it is now read out of the FPGA's memory: at 8M points a zoom of 1000 has thousands of points in the window instead of 4.
* **The traces have a picture of their own in the display engine.** The grid, the texts and the traces are mixed by the hardware while the LCD is refreshed, instead of by the
  processor for every picture ([how](docs/DISPLAY_LAYERS.md)). Not with Zoom, XY, the rainbow afterglow (Spectrum HD) or Hantek's own look: there it is as before. While the scope runs in Auto, the grid and the texts are drawn 10 times a second and only the
  traces with every capture, also with the FFT on. On a real scope with `Refresh` = `Fast` and one channel: 56 to 58 pictures a second instead of 33, with the FFT 40 to 42 instead of 17; the LCD itself shows 60 ([numbers](docs/BENCHMARKS.md#pictures-a-second-final-state-of-0220-a-real-scope-2026-12-31)).
* **Display → page 3 → Refresh → Fast:** nearly all of the processor for pictures. The web page and the network are slower meanwhile.
* **Average of the FFT:** Math → Operator FFT → **Average**, 2 to 128 frames (`dsomod fft average 16`). The noise becomes a smooth floor and weak lines stand out of it.
  Stop keeps the average; Run, another source, window, V/div or sample rate starts it again.
* **Pictures are saved as PNG, in the background.** The **Save to USB** key and Save → Picture no longer stop the capture: a message says when the file is on the
  stick. **Save → Type Picture → Format** chooses PNG or BMP (`dsomod save picture bmp`).
* **Display → page 3 → Readouts:** how often the values of the measurements change (every picture, 0.15 s, 0.3 s, 0.5 s or 1 s), so that they can be read. **FPS** shows the pictures a
  second in the corner.
* **Display → page 3 → Save Colors, Load Colors:** the colours in use as `dsomod-colors.theme` on the USB stick, to change on a computer or to take to another scope.
* **Factory defaults.** Hold **Default Setup** when the scope's screen appears after switching on, or choose **Utility → System → Boot Menu**, then **F6**: the scope's settings and
  dsomod's are back to the defaults. WiFi, passwords, the time zone and every calibration stay. The same menu starts Hantek's own software without dsomod (F3, for one start).
* **A crash record.** When Hantek's program crashes, it now writes down where: `dsomod crash` shows it, `dsomod report` and the watchdog's log name it.

### Fixed

* **A trace takes about half as long to draw, and values are worked out 10 times a second** instead of with every capture (all of them with Statistics, SCPI, the Logger, Normal,
  Single, and when stopped). Counted with an emulated processor; on a real scope it is part of the pictures a second above.
* **Texts in the wave area keep dsomod's font.** After a few messages there (each opening of Zoom shows one) they came in Hantek's coarse font until the next start.
* **Math and the FFT are worked out in integers.** The scope's processor has no floating point unit, and Hantek's software did all of it in floating point. The
  results are the same (compared point by point with Hantek's own function). In the emulator an FFT takes 1 ms instead of 43 ms. On a real scope the picture with the FFT on came 17.4 times a second instead of 6.1 (`Refresh` = `Stock`).
* **The FFT's centre frequency is no longer lost.** After a look at a slow time base it stayed at the edge of that range; with another menu open the FFT
  was outside the picture instead. Now it is always inside, and the frequency that was set comes back with the sample rate.
* **The FFT has a vertical position of its own.** It shared one with A + B, A − B, A × B and A / B.
* **Auto finds a signal on a channel that is off.** Its menu has a **Source**, which is **Only Display** after every start. With both channels off the
  **Auto** key did nothing at all, and with a signal on the other channel it said that there is none. Now Auto looks at the channels that are on first; when they have no
  signal, or none is on, it looks at both. Without a signal there either, the channels are on and off as before. Seen on a real scope with both channels off and
  100 Hz on CH1; the other cases in the emulator.
* **After Auto each channel with a signal shows its frequency.** Hantek's Auto leaves the measurement boxes alone, so a second channel's frequency was not on the screen. A
  channel that has no box gets a FREQ box now; the boxes that are there stay. Seen on a real scope with 100 Hz and 97.5 MHz.
* **Trigger → Sensitivity is Auto by default.** With a small slow signal beside a fast one, Normal began half of the pictures on the wrong slope (real scope: 45 of 92
  captures, with Auto none). A scope that has the setting stored keeps it: choose Trigger → page 2 → Sensitivity → Auto once.
* **A trigger level far outside the screen no longer triggers.** Set over SCPI, it came round and landed inside the signal.
* **`:MEASure:CHANnel1:ITEM?` with an unknown name answers 0.** Hantek's software answered the frequency.
* **`dsomod cal check` is not misled by the other channel.** It fits a sine instead of taking the RMS, and says so when the signal is not a clean one.
* **Stop holds the picture in Normal and Single.** When Stop was pressed while the scope waited for a trigger, the next trigger changed the stopped picture
  once more, however long after.
* **The capture goes on while a position knob turns.** Hantek's software stopped it with the first step, only moved the last record about, and went on 0.2 to 0.4 s after the last
  step. Now the wave stays live while it is moved, vertically and horizontally. In the emulator: no captures at all before, 25 to 30 a second now. It is as before where a picture takes
  longer than 0.13 s, with Average, and with `Refresh` = `Stock`.
* **Roll and slow time bases keep their picture when a channel is moved.** Hantek's software froze it, threw every sample away and began with an empty screen. Now the whole trace
  moves, also the part that was taken before, and the capture goes on. A change of V/div, time base or trigger still begins anew.
* **No black gap in a slow scan.** From 100 ms/div on, 21 pixels in front of the place where the trace is written were empty; now it is a mark of 3 pixels.
* **A stopped scope rests.** Hantek's software works the stopped record out and draws it again and again, with most of the processor. Now it does so four times a second, and at
  once after a key, a knob or a setting. In the emulator the load of a stopped scope went from 77 % to 15 %; the web page and the network get the rest.
* **A step of the time base waits 20 ms less.** With every change Hantek's software sets the relays, gains and offsets of both channels again and waits 5 ms four times for them
  to settle, although nothing about them changed. Now it only waits after a real change. In the emulator a step takes about 15 ms at the FPGA instead of 36 ms. On a real scope a step over SCPI took the same 173 ms as before.
* **Persistence stays on the screen at Stop.** Hantek's software cleared it, so that a rare event was gone just when one stopped to look at it. It goes with Run, Clear Persist, or
  when the stopped trace is moved or scaled.
* **Stop works at once in Normal from 100 ms/div on.** While the scope waited for a trigger there, Stop did nothing, and all other keys were dead until a trigger came.
* **Right values in Normal from 100 ms/div on.** Coming from a faster time base, or after a change of V/div there, Hantek's software went on with the old time base and the old V/div:
  after 2 µs/div a sine of 5 Hz read 500 kHz at 200 ms/div. Seen on a real scope, in 0.18.0 too, and right there with the repair.
* **Steady values in Scan.** From 100 ms/div on, while the trace is being written, Hantek's software measures only the samples of its last read, 32 to a few hundred of 4000. In the emulator a
  sine of 2 Vpp read 0.94 to 1.52 V, without a period. Now all of the screen is measured: 2.00 V and the right period, sweep after sweep. Roll is right from its first samples on as well. Emulator only.
* **A calibration that is given up or fails leaves the old one.** Hantek's software stored a Self Cal that was given up half way as a good one, and after a failed
  one it went on with half-finished values until the next start.
* **A damaged setup file is refused as a whole.** One that was cut short was loaded as far as it went, over the settings in use.
* **The trigger level in the status bar** follows a change over SCPI or from the web page in Hantek's own look too. With dsomod's looks it did already.
* **Statistics start again** when they are switched off and on.
* **No test output on the serial console.** After a boot Hantek's program printed what is left of its makers' tests there, a line for each step of a cursor for one, and a full console
  makes it wait (0.09 ms a character). It is thrown away now. Its error messages stay.
* **CSV files:** the time column counts on (Hantek's writes the same time in every line), the lines have no comma too many at the end, and a full or removed USB stick is told
  instead of "Save Successfully". The voltages are the same as before. Eight times as fast in the emulator (40000 samples: 0.6 s instead of 4.9 s).
* **Screen saver, When = No Signal:** now and then it came with a signal that is an exact multiple of the sample rate (10 MHz at 200 µs/div): each record is a flat line then, and
  four of them could be at the same height. It looks at ten now.
* **A key pressed just when a screen saver was about to come** was now and then not noticed, and it came all the same.
* **`:SAVE:CSV` over SCPI crashed Hantek's program** now and then, because two of its threads drew the same picture.

* **No beep for a USB stick with the sound off.** Hantek's software beeps when a stick is plugged in or taken out, also when **Utility → Sound** is off. **Utility → System → USB Beep → Off**
  silences this beep alone and leaves the keys theirs.
* **Reset dsomod settings** (boot menu) left the settings of the newer screens as they were: radio, screen saver, smoothing, saving, meters.

Tested in the emulator, and on two days on a real scope (DSO2D15): pictures a second, the colours on the LCD, the FFT, a knob that turns, the values in Normal at slow time bases ([the numbers](docs/BENCHMARKS.md#0220-against-0180-a-real-scope-2026-12-30)). Everything else ran in the emulator only.

### Tested

* The packages in the emulator, through the scope's own Update menu: 0.22.0 over 0.21.0, all 17 settings files stayed; a damaged package and too little room changed nothing; with 17.8 MB
  free it just went in; the uninstall package, and installed anew, all 118 files right. The driver package, the same file as since 0.19.0, over 0.22.0 with 10 MB free: it stayed when the main
  package was installed once more, and 45 drivers loaded one after the other, none failed. The computer was busy with other work, so an installation took up to 13 minutes there.
* The four menu tests, two of them once more with a USB stick in, the savers', Auto's (14 checks), the gain check's (15), the logger's, a slow USB stick, NTSC and SECAM recordings on the composite
  video screen, and the SDR, DAB, TV and RTL-SDR screens behind a USB hub. No crash, and every change in Hantek's program was in place.
* All 35 test groups on a PC.
* **On a real scope (DSO2D15):** installed for good on 2026-12-31, its settings stayed. Seen there: two channels at 100 Hz and 97.5 MHz, each with its frequency after **Auto**; a small slow signal
  beside a fast one, 45 of 92 pictures on the wrong edge with **Sensitivity: Normal** and none with **Auto**; pictures a second as in [the table](docs/BENCHMARKS.md#0220-against-0180-a-real-scope-2026-12-30).
* The logic analyzer's code is the one of 0.21.0. Three captures with a virtual FX2 board were right to the last sample. **A weakness of both versions:** with the virtual SLogic8 U2 on a very busy computer, 5 of 10 captures were told as incomplete, and of the 5 called whole
  2 were not. In both the reserve had been used up. When the console says `at most 983 ms used` of a reserve of 983 ms, take that capture again.


## 0.21.0 (2026-12-29, pre-release): longer captures on the logic analyzer

### Added

* **Logic Analyzer: Speed Test** finds the highest rate that loses nothing with the Buffer that is set, and sets it. `dsomod la speed`
  does the same on the console and prints how much of the reserve each rate needed.
* **If too slow**: without a trigger, the scope captures again by itself, 5 more times at most, when samples were lost.
* `dsomod la settings` and `dsomod la set KEY VALUE`: how the analyzer is read (`RESERVE_MS`, `PREPARE`, `KEEP_FREE_MB`, `AGAIN`, `PRIORITY`,
  `SLOGIC_GAPS`), for trying things out when samples go missing ([what helps](docs/LOGIC_ANALYZER.md#when-samples-go-missing)).

### Changed

* **Long logic captures.** One user's real analyzers work up to 2 MHz with 0.20.0, but need 250 kHz (FX2) or 1 MHz (SLogic8 U2) with the
  largest buffer. The scope may now be busy for up to a second (0.8 s at 2 MHz) before samples are lost, instead of 0.13 to 0.16 s. The memory
  for the samples is taken before the analyzer starts, the samples before the trigger are put in order after the capture, the
  screen writes only its status line meanwhile, and the capture runs before the scope's other programs. In the emulator a pause of 600 ms at 2 MHz
  no longer costs anything; **not tried on a real scope yet**.
* When samples were lost, the message says whether the scope was busy too long or USB is too slow for the rate, and what to do.

### Fixed

* A pause of more than a second was taken for an analyzer that had stopped, before the samples that were already there had been looked at.
* **SLogic8 U2: holes in long captures went unnoticed.** This analyzer does not say when it loses samples; the scope compares their number with the
  time. It allowed for 1 % of the time since the start, so after 16 seconds a hole of 0.18 s could pass as whole. Now the limit is the same, about
  three to five transfers (30 to 45 ms at 1 MHz), however long the capture is, and a reserve that was full counts as lost samples, however few they are, also when the scope was held up
  in the midst of reading.
  Found in the tests of this version: two captures on a busy computer were called whole and were not. With holes of 40 to 62 ms made on purpose,
  4 s into a capture in the emulator, the old rule noticed none of 8, the new one 4 of 5.
* **SLogic8 U2: a capture straight after another one began with samples of the one before.** This analyzer cannot be stopped, and the command that
  starts it again waited behind the transfers, until the old stream had filled them. With 0.20.0 in the emulator the first 144 to 164 ms were
  old in 6 of 6 captures that were called whole; how it is on a real scope is not known. Now the command goes out first: 18 of 18 were right.
* **Composite video: Contrast −50** divided by zero in a PAL or NTSC colour picture. With **Contrast** turned up again, a signal that is brighter
  than white should be was shown too bright, until the screen was opened again. In 0.19.0 and 0.20.0; found by the test that feeds the
  decoder with broken signals.

### Tested

* The packages in the emulator, through the scope's own Update menu: 0.21.0 over 0.20.0, all settings stayed; a damaged package and too little
  room changed nothing; the uninstall package, and installed anew. The driver package, the same file as in 0.19.0 and 0.20.0, installed over 0.21.0
  with 10 MB free, and stayed when the main package was installed once more. Neither package was installed on a real scope.
* The savers' test, the logger's, a slow USB stick, NTSC and SECAM recordings on the composite video screen, and the SDR, DAB, TV and RTL-SDR
  screens behind a USB hub. Of the four menu tests one had a check that failed once: **Decode → Logic Analyzer** did not open its screen. It opened in
  the 5 tries after that, one of them the whole test again; the reason was not found.
* The SLogic8 U2 in the emulator, with the virtual one that really loses samples, on a computer that was busy with other work: of the last 22
  captures, 17 were reported as incomplete. 5 were called whole: 2 of them were, 3 had holes that are too short to be noticed, 28 ms at most at 1 MHz.
  The virtual FX2 analyzer gave the same samples as before.
* All 32 test groups on a PC. A simulation of the new rule for lost samples: none of 208313 decisions was wrong.

## 0.20.0 (2026-12-28, pre-release): Sipeed SLogic8 U2

### Added

* **Logic Analyzer: a driver for the Sipeed SLogic8 U2** ("SLogic Combo 8"), experimental ([step by step](docs/guides/slogic8-u2.md)).
  Written from Sipeed's description of the protocol and tested in the emulator with a virtual one; nobody has tried it
  with a real one yet. It needs no file and no extra package. The scope notices when samples are missing, which this analyzer
  does not say itself, and it says what to do when the analyzer's light is not blue.
* The emulator has a virtual SLogic8 U2 (`SLOGICLA=1`).

### Tested

* The packages in the emulator, through the scope's own Update menu: 0.20.0 over 0.19.0, all settings stayed; a damaged package
  and too little room changed nothing; the uninstall package, and installed anew. The driver package, the same file as in 0.19.0,
  installed over 0.20.0 with 10 MB free, and stayed when the main package was installed once more. Neither package was
  installed on a real scope.
* The SLogic8 U2 in the emulator, with the virtual one made from the same description as the driver: every rate against a
  known pattern, the trigger, UART, I2C and SPI, lost samples, a device that sends nothing, and the messages for the other
  colours of the light. With the installed package, behind a USB hub: 100 kHz, 500 kHz and 1 MHz whole; at 8 MHz, which is too
  fast there, it said that samples are missing. The virtual FX2 analyzer and Kingst LA1010 gave the same samples as before.
* The savers' test, the logger's and the four menu tests in the emulator, and all 32 test groups on a PC.

## 0.19.0 (2026-12-27, pre-release): many more adapters, phones, faster video

### Added

* **Many more network adapters, and the internet of a phone over its USB cable** ([step by step](docs/guides/network-adapters.md), [all USB IDs](docs/ADAPTER_IDS.md)). Checked in the emulator without the real adapters and phones; please report what works.
  * A new, optional package, the driver package `dso3kb_dsomod_adapters.upk`, with drivers for WiFi adapters with Realtek RTL8188SU/8191SU/**8192SU**/8712U, RTL8188CU/EU/FU, RTL8192CU/EU/FU, RTL8710BU (so also the TP-Link TL-WN722N v2 and v3), WiFi 5 with Realtek RTL8811AU/CU, RTL8812AU/BU/CU, RTL8814AU, RTL8821AU/CU and MediaTek MT7610U/MT7612U, **WiFi 6** with MediaTek MT7921AU, and for Ethernet adapters with Realtek RTL8155/8156/8157 (2.5 and 5 Gbit/s), AQC111, Microchip, Davicom, MosChip, Pegasus, SR9700/9800 and CH9200 chips. No new kernel is needed.
  * **Android:** USB tethering, in the main package. **iPhone and iPad:** Personal Hotspot over USB, with the adapters package; the scope's screen says when to tap Trust.
  * The scope says so when an adapter needs that package.
  * **Utility → System → Adapter Report** writes what is plugged in, its driver and the kernel's messages to the USB stick, without serial numbers and addresses.
  * Adapters that first show up as a CD with a Windows driver are switched over.
* The README has a [section on the driver package](README.md#the-driver-package-more-adapters-and-iphones): who needs it, every step and every message.

### Changed

* Only the driver that the plugged-in adapter needs is loaded, instead of all of them: about 4 MB more free RAM in the emulator. `DRIVERS=` in `dsomod_wifi.txt` still names a fixed list.
* **Utility → System → Network → On** works without a settings file: enough for a cable or a phone.
* **Composite video is about three times as fast** ([docs/VIDEO_IN.md](docs/VIDEO_IN.md)). On a real scope SECAM goes from 2.4 to 7.5 fields a second; black and white draws 13 to 15. The decoder's loops are written for the scope's processor, and what goes by while a field is decoded is no longer read from the FPGA (22 % of the processor before, 7 % now).
* Each picture is one whole field now. Before, the screen went on in the middle of a later field when it had fallen behind, so a moving picture was put together from pieces, and a strip could stand in the wrong place.

### Fixed

* The fast reader of the FPGA's memory could fall to a third of its speed at its first use after a start and stay there until the scope was switched off. Composite video then said `no long pieces of the FPGA's ring`; FM radio and the spectrum analyzer could be slower. It compared itself with the slow way while the FPGA was writing, and took what had changed meanwhile for an error of its own.
* PAL with 525 lines (PAL 60, PAL M): the colours were 7 % too strong.
* `dsomod wave --help` wrote the 4 MB record into a file called `--help`. An option it does not know now shows how to call it.
* **phoenix could stop when a message came while a menu was being painted**, seen in the emulator with the Stock theme when items of **Utility → System** were pressed quickly one after the other: the screen comes back by itself after 10 to 15 seconds, and after several stops in a row in safe mode, without dsomod's menu items. The fault was dsomod's own: its messages, the network sign, the clock and the record bar were drawn from the thread that draws the waves, while the menus belong to another one. 0.18.0 has it too.

### Tested

* The packages in the emulator, through the scope's own Update menu: 0.19.0 over 0.18.0, all settings stayed; a damaged package and too little room changed nothing; the uninstall package, and installed anew. The driver package refused over 0.18.0 and changed nothing, installed over 0.19.0 with 10 MB free, and stayed when the main package was installed once more; the uninstall package removed it too. Neither package was installed on a real scope.
* The savers' test, the logger's and the four menu tests in the emulator, and all 32 test groups on a PC. In the first run the LCR Meter was not seen to close within 30 seconds after **MENU**, while the PC was busy; it did not happen again in two more runs.
* Composite video on a real scope (DSO2D15): a generator's test pictures, NTSC with 525 lines, SECAM with 312 and PAL M with 262 (12 fields a second, no gap). Not yet: PAL with 625 lines, a real computer, console or camera.
* `emu/suniv/tests/menu_stress.py`, new: messages while the menus are painted. With 0.18.0 phoenix stops in 3 of 3 rounds, with this version in none of 3.
* The drivers for more adapters: all 53 load and unload in the emulator from the installed package; `tests/net/drivers.sh` (97 checks) for the right driver, the missing package, driver CDs, the two WiFi stacks and the iPhone's messages; the WiFi 6 stack joined a WPA2 network between two made-up adapters.
* `make test-pbulk` (the reader's comparison), `make test-tv-arm` (the decoder's ARM loops against the same in C), and in `make test-tv` where fields begin and end, and holes in the stream.

## 0.18.0 (2026-12-26, pre-release): composite video on the scope's screen

### Added

* **Composite video on the scope's screen** ([docs/VIDEO_IN.md](docs/VIDEO_IN.md)), a follower's wish: **Utility → Apps → TV → Source → Video in** shows the picture of a home computer, a console, a camera or a recorder at CH1 or CH2. PAL (also PAL 60, M and N), NTSC, SECAM and black and white, 262 to 312.5 lines a field, with or without interlace; system, lines and V/div are found by themselves. **Fast** shows whole fields, **Sharp** takes twice as many samples. The top line and the web page's TV tab say what the signal is made of: lines, frequencies, the heights of sync, white and burst, and a hint when the 75 Ω are missing.
  Tested with made-up signals on a PC and recordings of them in the emulator. It has not run on a real scope and has not seen a real signal.
* `dsomod tv set source|system|tint`, `mode fast|sharp`; new fields in `GET /api/tv`.
* `make test-tv` runs 28 composite signals and the TV screen's program with a live stream in real time.

### Changed

* The TV screen's keys: **Source** is the first one, the others moved down by one; **Range** is on page 2, **Rate** on page 3.

### Fixed

* `make test-tv` could say "0 failed" although a part of it had failed: it read the result of the run before.

### Tested

* The package was installed over 0.17.0 in the emulator, through the scope's own Update menu; all settings stayed. A damaged package and too little room changed nothing. It was also removed with the uninstall package there and installed anew.
* Against 0.17.0 only the program and one menu file differ.
* In the emulator the installed version showed an NTSC and a PAL recording. Composite video has not run on a real scope.
* The savers' test, the four menu tests and the logger's in the emulator, and all 30 test groups on a PC.

## 0.17.0 (2026-12-26, pre-release): screen savers, WiFi that stays

### Added

* **Screen savers** ([docs/SCREENSAVER.md](docs/SCREENSAVER.md)), off until you switch them on: **Utility → System → Screen Saver**. A clock with metal flaps that fall over, a dial in brushed metal, the weather with its sky, a winter's night with falling snow, a snowman and a tree, a clock drawn by a scope's beam, or a mix. They come after 1 to 60 minutes without a key when no channel has a signal, when both channels are off, or always; never while a trigger is waited for, the logger writes or a program is connected. V0 takes another one, any other key goes back, and no setting changes.
  The weather is from Open-Meteo.com, for a city that you set on the web page (tab Info); without a city nothing is asked. `GET` and `POST /api/saver`, `dsomod saver`, `make test-saver`.
  On a real scope: all pictures and the start by itself. V0, closing with a key and the menu were tried there with keys sent through the web page; the web card in the emulator only.
* **A guard for a WiFi adapter that stops to send**: `dsomod-net` asks the router every 20 seconds, and starts the adapter again when it does not answer four times in a row. The second line of defence behind the correction below ([docs/SCREENSAVER.md](docs/SCREENSAVER.md#wifi-and-the-saver)). `make test-net`.
* `USB_BUSY=N` in the emulator: a USB device that takes nothing for a while again and again ([README](workspace/custom_fw/emu/suniv/README.md)).

### Fixed

* **WiFi stopped to send when much was sent at once** (0.16.0; seen with an AR9271 while a screen saver's pictures went to the web page). The kernel's USB driver never sends a device anything again that takes longer than 16 ms for a packet, and since the hub module of 0.16.0 that limit held for the WiFi adapter. The module `dsomod_usbhub` puts it right ([how](docs/RTLSDR.md#a-hub-at-the-scopes-port)). Tried on a real DSO2D15 with the adapter that had stopped, and in the emulator, whose USB chip knows the limit now (`USB_BUSY=200`).

### Tested

* The package was installed over 0.16.0 in the emulator, through the scope's own Update menu; all settings stayed. It was also removed with the uninstall package there and installed anew.
* On a real DSO2D15 the savers and the corrected module run since 2026-12-26, installed over the network file by file, not as a package. One later change ran in the emulator only: how **No Signal** tells a signal from none (over several records, so that a slow signal, or one too fast for the time base, counts too). The corrected hub module ran there with the WiFi adapter plugged in directly; with a hub, a stick and a keyboard in the emulator only.
* `make test-native`, the display's and the savers' tests, and all test groups on a PC.

## 0.16.0 (2026-12-24, pre-release): RTL-SDR sticks, a USB hub, digital radio (DAB+), much better FM radio

### Added

* **Utility → Apps → RTL-SDR**: the radio receiver with an RTL-SDR stick at the front USB port in place of a wire at CH1 ([docs/RTLSDR.md](docs/RTLSDR.md)). 24 to 1766 MHz, every sample is there, so FM radio has no holes and no pieces; new bands PMR 446, 433 MHz, 868 MHz, Air Band UHF and amateur bands up to 23 cm; **Gain** by itself or fixed; a correction for the stick's crystal.
  Sticks with an RTL2832U and an R820T, R820T2 or R828D tuner. The driver needs no kernel module: it talks over usbfs. On the web page: **Open RTL-SDR** in the tab SDR. `dsomod rtl` on the console, and `dsomod rtl test` measures what the scope's USB port and processor make of a stick.
  With one stick (R820T) on a real DSO2D15, beside the WiFi adapter in a hub: FM radio at GEN OUT, one short gap in about six minutes, a new station's sound after 1.0 to 1.4 s. The other bands and modes were tried in the emulator only, with the real stick passed through. In Apps, DAB and TV moved down one place, and Camera to page 3.
* **A USB hub at the front port, with the WiFi adapter in it**: the network script loads the new kernel module `dsomod_usbhub` at each start ([how it works](docs/RTLSDR.md#a-hub-at-the-scopes-port)). An AR9271 adapter and an RTL-SDR stick ran together in a powered 7-port hub on a real DSO2D15. With the receiver of a wireless keyboard in the hub as well the network broke off there as soon as the radio played; all keyboards, mice and the adapter's messages share one of the USB chip's three receive endpoints now, so that there is room again: all three ran together on the same scope, and in the emulator a keyboard, a mouse, a network adapter and a USB stick at once, without a lost key. `USB_HUB=0` in the network settings leaves the module out.
  After each start of the scope a stick in a powered hub has to be pulled out and put in again once ([why](docs/RTLSDR.md#plug-it-in)). The camera and a network adapter still do not work at once.
* The sound at GEN OUT without a stream from the FPGA: the generator starts again now and then, in a quiet moment, before its clock and the processor's are too far apart (`gensnd.h`).
* **FM radio in Gapless sounds much better** ([docs/SDR.md](docs/SDR.md#fm-radio-short-holes)). The scope now reads about 9,800 short runs a second in place of 1,000 long ones, and calculates the sound through the holes between them from the signal; the web page has nothing left to guess. On a record of a real band the five clearest stations have 15 to 32 dB in place of 4 to 8.
  With very loud high tones it reads twice as many runs, if the processor has the time. It needs the new kernel module `dsomod_ring.ko`, part of the network kernel's modules; without it the receiver works as before.
* **FM radio finds the whole band, and changes stations in about a second** ([docs/SDR.md](docs/SDR.md#fm-radio-the-map-of-the-band)). One record is the map of the band now: it gives the list of stations and the rate for each of them, so nothing has to be measured again after a change. On a real DSO2D15 with a plain wire in a full band: 62 to 69 stations in the list in place of 22, the first sound of a new station 1.1 s after the change in place of 3 to 9.
  55 of 64 came through when all of them were tried. **Auto** and the knob leave out those that did not, for ten minutes. The marks over the spectrum get smaller when there are many.
* **The radio's sound at GEN OUT** ([docs/SDR.md](docs/SDR.md#sound-at-gen-out), [step by step](docs/guides/sdr.md#without-a-pc-headphones-at-gen-out)): **Gen Sound** in the receiver's menu, 0.1 to 2 Vpp, for headphones or an amplifier at the signal generator's socket (DSO2D models). Mono, in every mode, without breaks in Gapless. The generator's own settings come back afterwards. Also on the web page (**At GEN OUT too**) and as `dsomod sdr set gen 0.5`.
  It played on a real DSO2D15 with a loudspeaker at the socket, on FM radio in Gapless without a break in three minutes. The menu has four pages now: Pieces moved to page 3, Close to page 4.
* **Utility → Apps → DAB**: the digital radio stations that are on the air ([docs/DAB.md](docs/DAB.md)). It looks at the 38 blocks of Band III, measures how strong each one is, and reads the list of stations of those that are strong enough: names, bit rates, DAB or DAB+, protection, kind, language, the ensemble's clock.
  Also as the web page's tab DAB with a `.csv` of all stations, `GET` and `POST /api/dab`, and `dsomod dab`. Tested on a PC (`make test-dab`) and in the emulator, which has a DAB transmitter now (`air` kind `dab`), and on a real DSO2D15 with a plain wire: two blocks with 19 stations, read completely in 38 to 63 s.
* **The sound of DAB+ stations, on the web page** ([docs/DAB.md](docs/DAB.md#listen-to-a-station)): **▶** in the tab DAB, or **Play** on the scope. The scope records only the station's own symbols, 41.7 times a second at exactly the right time, corrects the errors and sends the packets on; the browser decodes them with FAAD2. The scope's screen shows only the station's name meanwhile, in dark green on black at a quarter of the light, because the display's data and its light disturb the reception: measured, 4 dB between the usual picture and none.
  On a real DSO2D15 with a plain wire: stations of 24, 48 and 96 kbit/s, first sound after 4 to 5 s, 18 of 7416 packets missing in five minutes. It depends on the block's frequency: of two blocks received there, equally strong, one can be played, the other is covered by noise at the rate the sound needs, and the scope says so.
  DAB's menu has two pages now: Play is on F1, Display Off on F4, Input and Range on page 2.
* **The display off, on every screen** ([docs/DISPLAY_OFF.md](docs/DISPLAY_OFF.md)): the button **Display: on** at the top of the web page, the **Display** key held for two seconds, **Utility → System → Display Off**, or `dsomod display off`. Any key at the scope switches it on and does nothing else; the web page's keys leave it off. It is not stored.
  On a real DSO2D15 with a wire at CH1 the display's pixel clock is 32 dB over the noise at 133 MHz, and the picture's data make 12 to 16 dB more noise between 125 and 135 MHz; an input without an antenna has the same noise with the display on and off. The guide has [all the numbers, how to compare it yourself, and what a filter could gain](docs/DISPLAY_OFF.md#what-the-display-disturbs). `GET` and `POST /api/display`.
* `GET /api/dab/audio`, one connection that brings a station's packets as they come ([docs/WEB_API.md](docs/WEB_API.md#dab-apidab)), and `dsomod dab set play`.
* The reader in phoenix takes short records at given times without phoenix (`dreq.roll` 2, `cuts()` in `proll.c`).
* The reader in phoenix can take only a piece of a record that comes round regularly, and leave out the records that do not have it (`dreq.per_us`).
* **Utility → Apps → TV**: an analog PAL B/G station from VHF (channels E2 to E12) at CH1 or CH2, on the scope's screen ([docs/TV.md](docs/TV.md)). There is no tuner: the scope samples the channel at a rate where it folds down whole (band-pass sampling), and the processor turns it into a picture and FM sound, in integers.
  * **Colour**: 17.9 to 31.25 MSa/s, more than the FPGA's wire carries, read in runs of 20,480 samples with the samples between them left out. The whole channel, in colour; a still picture is complete after a few fields; the sound in pieces. E6 and E7 do not fit at any rate and stay black and white.
  * **Gapless**: 8 to 10.4 MSa/s, every sample. Black and white, 1.6 to 2.8 MHz wide; the sound without gaps.
  * Channel, mode, input, range, sound, colour, brightness, contrast, saturation, rate, hold; mouse and knobs as on the other screens.
* **The web page's tab TV**: the picture once a second and the sound, in pieces of half a second. `GET` and `POST /api/tv`, `GET /api/tv/audio`, `GET /api/tv/frame` ([docs/WEB_API.md](docs/WEB_API.md#tv-apitv)).
* `dsomod tv` on the console: `on`, `off`, `status`, `set`; `set record FILE` keeps up to 8 MB of what the stream brings, `play FILE` shows such a recording instead of the antenna, `bench FILE` times the decoder on the scope's processor.
* The reader in phoenix (`proll.c`) hands over the samples themselves, unmixed, into a ring of 4 MiB (`dreq.raw`).
* The emulator has a PAL station: `air` kind `pal` ([README](workspace/custom_fw/emu/suniv/README.md)). `make test-tv` is new: a made-up station through a model of the converter, eleven cases, picture and sound checked.

**Tested on a PC, in the emulator, and on a real DSO2D15 without an antenna.** The emulator has no DMA, so the live stream cannot run there; the screen, the keys and the web page ran with recordings. On the real scope the stream came without a loss (Gapless 9.62 MSa/s all the time, Colour 52 % of the time), but its processor decodes the picture from only about one sample in five or six: by the numbers the frame is renewed three to four times a second, in bands (no station was there to see it). With the sound on in Gapless, part of the stream is lost. The decoder was made faster there with the same result byte for byte: the picture 448 to 374 ns a sample in Colour and 502 to 316 in Gapless, the sound 61 to 48 and 69 to 55 ([measured](docs/TV.md#measured-on-a-real-scope)).
The SPI wire above 100 MHz, which a whole channel without gaps would need: 200 MHz was tried on a real scope, and the FPGA cannot follow ([what was seen](docs/FPGA_INTERFACE.md#reading-while-the-fpga-writes), [what was tried and what not](docs/TV.md#a-faster-wire-what-was-tried-and-what-not)).

### Changed

* The main package is 3.6 MB in place of 6.1, with the same files in it: they are packed a second time, and the installation unpacks them ([how](docs/mods-and-packages.md#how-mkpkgsh-packs-a-mod)). The installation also deletes what it has unpacked as it goes on.

### Fixed

* **`Updated Failed! Error code is -5`** when the main package was installed on a scope with too little free memory. Hantek's updater keeps about four copies of a package on the flash while it unpacks it: 0.15.0 needed about 24 MB for that and failed with 21.7 MB free (in the emulator; nothing was changed, and the next start frees the room again). 0.16.0 needs about 18 MB for the whole installation: over 0.15.0 it ran through with 17.5 MB free; with 15.5 and with 10 MB it did not, and nothing was changed.
* An app opened straight from another one (SDR, meters, DAB, TV) could stay at its first message for ever: it opened the memory it shares with the scope's program before the other app had closed, and that one removes it as the last thing it does. Now it waits first. Seen on a real scope with DAB opened while the radio played; SDR in 0.15.0 and the meters since 0.13.0 had the same order.

### Tested

* The package was installed over 0.15.0 in the emulator, through the scope's own Update menu; all settings stayed. It was also removed with the uninstall package there and installed anew.
* On a real DSO2D15 the same program and modules run since 2026-12-24, installed over the network file by file, not as a package.
* `make test-native`, the display's test and all test groups on a PC.

## 0.15.0 (2026-12-21, pre-release): SDR, a radio receiver, and a USB camera

### Added

* **Utility → Apps → SDR**: a radio receiver on the whole screen, from 5 kHz to 250 MHz ([docs/SDR.md](docs/SDR.md), [step by step](docs/guides/sdr.md#sdr-step-by-step)). FM radio, narrow FM, AM, USB, LSB and CW; eleven bands with their parts; a search for stations;
  spectrum with waterfall, the channel and the sound of the last piece; squelch, de-emphasis, input CH1 or CH2; WAV files on the USB stick. The sound comes in pieces of up to 0.8 s every 2 to 3 s, because reading them takes that long ([why](docs/SDR.md#why-there-are-gaps)).
* **RDS**: the station's name, its radio text, the kind of programme, traffic signs and the clock of FM stations.
* **The web page's tab SDR**: plays the pieces, fills the gaps if you like, tunes with a click into the spectrum, saves what was heard. `GET` and `POST /api/sdr`, `GET /api/sdr/audio` ([docs/WEB_API.md](docs/WEB_API.md#sdr-apisdr)).
* `dsomod sdr` on the console: `on`, `off`, `status`, `set`, `do`.
* **Utility → Apps → Camera**: a USB microscope camera on the front port, live on the scope's screen ([docs/CAMERA.md](docs/CAMERA.md), [step by step](docs/guides/camera.md#camera-step-by-step)). Freeze, zoom 2x and 4x, turn, brightness, contrast, color, flicker; pictures saved to the USB stick or
  in the scope (40), also with the button on the camera; the web page's tab **Camera** and `/api/cam`; `dsomod cam` on the console. It needs the network kernel, whose set of modules now has the camera's drivers, and a camera with Motion-JPEG.
  **Tested in the emulator** with the recorded pictures of a real camera, and with that camera on a real DSO2D15: 9 sharp pictures a second, and one saved. Brightness, contrast and color are computed in the scope, for every camera. The driver asks the camera for fewer packets, as few as it puts up with ([how](docs/CAMERA.md#fewer-packets)); without that it was 5 to 7.5 a second. It takes the place of the WiFi adapter. The scope's USB controller has too little room for such a camera's packets; a small module joins two of its buffers while the screen is open ([how](docs/CAMERA.md#room-for-the-packets)).
* The emulator's USB controller has three endpoints, as the real chip turned out to have (Linux believes five).
* The emulator has a USB camera, also one with a small buffer that loses what is fetched too late: `UVCCAM=FILE` ([README](workspace/custom_fw/emu/suniv/README.md)). `make test-cam` is new.
* The emulator has radio stations: property `air` of its FPGA ([README](workspace/custom_fw/emu/suniv/README.md)). `make test-sdr` is new.

### Changed

* A long value on a soft key of dsomod's own screens is written smaller instead of over the edge.
* **Long records are read from the FPGA without the kernel's stops** (the receiver and the spectrum's narrow spans). Every record is compared with the old way at four places, and the old way stays if they differ.
  The wire runs at 100 MHz, and the DMA controller takes the bytes while the processor works on the piece before. On a real DSO2D15 7.4 million samples took 1.8 to 2.1 s instead of 6.5 to 7.7 s
  ([docs/SPECTRUM_ARCHITECTURE.md](docs/SPECTRUM_ARCHITECTURE.md#100-mhz-and-dma)).
* **phoenix's own block reads by DMA** (the screen, zoom, saving, SCPI), checked against the kernel's. On a real DSO2D15: the same bytes, a quarter of the interrupts, but no more frames a second.
* **More frames a second.** On a real DSO2D15 with two channels and **Display → Refresh = Stock**: with nothing at the inputs 21 to 33 frames a second at 10 ns/div and 16 to 21 at 1 µs/div, with a fast sine 18 to 25 at 2 ns/div, and 5 to 15 when the traces cover the whole screen
  ([all numbers](docs/BENCHMARKS.md#0150-against-0140-a-real-scope-2026-12-21), [how](docs/PERFORMANCE.md#what-phoenix-wasted)). Smooth no longer stops at 30: it takes what 80 % of the processor gives, up to 60. What a frame no longer costs:
  * only the parts of the wave area that changed are copied, not the whole picture twice;
  * dsomod's traces are drawn in pieces that fit into the processor's cache, with the same pixels;
  * the FPGA's registers are read and written without the kernel, each status checked;
  * phoenix's capturing thread naps between its questions "is the capture there?";
  * in the stock look libanolis worked out every pixel of a dense trace in floating point, now in integers with the same result (measured in the emulator only: 15 to 40 frames a second with a band of noise).
* **Pieces → Gapless** in the receiver: AM, USB, LSB, CW and narrow FM without gaps, and FM radio. The scope runs in roll mode at up to 1.6 MSa/s, for FM radio at up to 10.4 MSa/s, a thread in phoenix reads the FPGA's ring as it is written, and the web page joins the pieces to the sample.
  On a real DSO2D15 with about a metre of wire the strongest station of a full FM band went on for 95 s without a gap at 10 MSa/s, 99 % of the time heard; four more places did as well. By calculation [a tuned antenna](docs/SDR.md#fm-radio-without-gaps) brings nearly all of them (not built yet) ([what it took](docs/SDR.md#fm-radio-the-fast-stream)).
  On a real DSO2D15 narrow FM went on for more than a minute at 1.24 MSa/s without a gap ([what was tried](docs/SDR.md#how-it-was-tested), [step by step](docs/SDR.md#gapless-step-by-step), [how](docs/SDR.md#gapless-the-ring-in-roll-mode)).
* **FM radio without gaps for most stations, with short parts left out** ([docs/SDR.md](docs/SDR.md#fm-radio-with-parts-left-out)). Where others cover a station at 10 MSa/s, the scope samples at 13 to 28 MSa/s, more than its wire carries, and reads runs of half a millisecond with holes between them; the web page works out what is missing.
  On a real DSO2D15 with a plain wire 22 stations of a full band went on without a gap, five before. 30 to 72 % of the sound is received then: a voice and the low tones come through, high tones are rough, and a weak station has noise.
  * The sound decides which rate is used: up to four are tried, and the cleanest is kept. A rate at which FM ticks (the station less than 10 dB over the rest) counts for less than one with a little more left out.
  * The fast mixer takes 18 to 19 ns a sample, 24 before, and the receiver draws less: the card with the sound says in words how it goes.
* **Pieces → Smooth** in the receiver: a lower rate and no RDS, for a larger share of the time heard, much less clean.
* **The mixer of long records is about twice as fast** (`ddc.h`: its first stage in assembly with the sums in registers, the second in 32 bits). In the receiver on a real DSO2D15 a piece of sound now comes every 2.05 s instead of 2.8 s:
  44 % of the time heard instead of 32 % with Long, 51 % instead of 41 % with Smooth, at the same level and signal-to-noise. The receiver measures the pilot in one block of four and the envelope in every 16th pair, which costs less and tells the same.
* **Sample rates between the scope's own** for the receiver: the FPGA takes any whole divider of 250 MHz, so there is a rate for nearly every station where no other one falls onto it ([docs/SDR.md](docs/SDR.md#which-rate)).

### Documentation

* The [README](README.md) is written anew: shorter, with photos and short instructions for each instrument. Its long parts are pages of their own now: the [guides](docs/README.md#guides), [all features](docs/FEATURES.md), [what was new in each version](docs/WHATS_NEW.md), [gallery](docs/GALLERY.md), [building](docs/BUILDING.md) and others.
* The mouse pointer of 0.14.0 has been used on a real DSO2D15.

### Fixed

* The receiver's choice of the sample rate for narrow channels left out one of the two bins of the spectrum around the station, so its own strength was taken too low. It is also counted in integers now: with thousands of places at a low rate it took seconds.
* The web server sent a piece of sound in one go; the scope's network code then kept everything else waiting for up to 10 ms. While the receiver runs it sends 4 KB every 8 ms.
* The spectrum analyzer's plan for a record knew two sample rates wrong: 40K points at 5 µs/div are 500 MSa/s, and 8M at 5 ms/div 50 MSa/s (both seen on a real scope).

### Tested

* On a PC and in the emulator: [the list in SDR.md](docs/SDR.md#how-it-was-tested). On a real DSO2D15 (2026-12-20): FM stations with names and sound over the web page ([what was measured](docs/SDR.md#how-it-was-tested)).

## 0.14.0 (2026-12-20, pre-release): impedance graph, part tester, spectrum zoom

### Added

* **Utility → Apps → Impedance** (D models): the impedance of a part from 20 Hz to 10 MHz as a graph, with the LCR meter's circuit and calibration. Four views (Z and phase, R and X, C and ESR,
  L and R), a cursor, zoom, 25 to 193 points, up to three resonances with their Q, a CSV file ([docs/METER.md](docs/METER.md#impedance-graph)).
* **Utility → Apps → Part Tester** (D models): names the part between the leads by itself, with its voltage-current curve: resistor, capacitor with ESR, coil, silicon and Schottky diode, LED, zener to
  about 3 V, crossed diodes. Transistors in three steps: which pin is which of an NPN, PNP, MOSFET or JFET, then the gain or the threshold ([docs/METER.md](docs/METER.md#part-tester)).
* **Spectrum: a narrower span shows more.** The analyzer reads the record in the FPGA's memory itself, up to 4 million points, and chooses time base and memory depth for the span. In the emulator the
  RBW is 15.3 kHz at a span of 20 MHz, 127 Hz at 10 kHz and 24 Hz at 500 Hz; it was 125 kHz in all three
  ([docs/SPECTRUM_ARCHITECTURE.md](docs/SPECTRUM_ARCHITECTURE.md#zoom-a-narrower-span-shows-more)).
* **Spectrum menu: Auto, Harmonics, Zoom.** Auto puts the signal in the middle, pressed again it shows the signal with its harmonics.
* **The spectrum's scale fits the signal**: the highest peak near the top, the noise low on the screen, 5, 10 or 20 dB/div. After Auto, and when the analyzer opens with a saved scale that does not suit the signal
  ([docs/SPECTRUM_ARCHITECTURE.md](docs/SPECTRUM_ARCHITECTURE.md#the-scale-fits-the-signal)).
* **Logic Analyzer: the buffer up to the scope's free memory, and keys to go through it** (asked for by a follower). Buffer: 10k to 20M samples or max, about 30M in the emulator. F1 and F2 move back and
  forward (held: they go on), F3 and F4 jump to where something changes, F5 goes to the trigger, F6 gives the traces the whole width. A bar under the traces shows the whole capture. Pushing T/DIV shows all of it and goes
  back. RUN/STOP ends a running capture and keeps it ([docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#the-screen)).
* **A mouse pointer on the scope's screen** (USB mouse on the front port): clicks, wheel and drags work in the logic analyzer, the meters, the spectrum, the dsomod menu and the Terminal, and on phoenix's own
  screen in the side menu, its lists and the boxes at the top and the bottom. The right button is Menu. `MOUSE_POINTER=0` gives the old behaviour back ([docs/USB_INPUT.md](docs/USB_INPUT.md#mouse),
  [step by step](docs/guides/mouse.md#the-mouse-step-by-step)).
* `dsomod meter sweep`, `dsomod meter part`, `dsomod meter do save|again|zoom-in|zoom-out` on the console.

### Changed

* **The spectrum follows the signal and not its 2nd harmonic**, also when a harmonic is higher than the signal, and when the sampling has folded harmonics to a place below the signal.
  What leaks from inside a generator at a part of its frequency, 25 dB and more below it, is not taken for the signal.
* **The spectrum is faster on a real scope**: 3 to 4 pictures a second in place of 0.6 to 2.7, for spans down to 1 MHz with a 100 MHz signal. A narrower span needs a longer record, and reading
  that is the limit: 1 a second at 100 kHz, one every 2 s at 10 kHz ([what it costs](docs/SPECTRUM_ARCHITECTURE.md#what-a-spectrum-costs)).
* **Harmonics are counted in order from H1**, each with frequency and level over its peak, or in a list where there is no room. Harmonics that the sampling has folded down have their number in brackets.
* **MEASURE** in the meters now goes round all four: LCR Meter, Impedance, Part Tester, Voltmeter.
* **Logic Analyzer:** no limit of 20,000 decoded bytes any more, also in `dsomod la decode`. A new capture keeps the zoom and the place. Remaining time while it captures, a percentage while it saves. When the analyzer stops because
  the scope reads too slowly, what came before is shown.
* On a USB keyboard **Up and Down** go up and down in phoenix's lists too. They went the wrong way there.
* The LCR meter says so when CH2 carries more than the generator's sine (a diode, or another signal).
* LCR Meter, Impedance, Part Tester and the calibration tell a wrong signal on CH1 from none: `CH1 has another signal. Only Gen Out and the resistor belong there`. It was `No signal on CH1` for both.

### Fixed

* **The voltmeter read fast signals far too low**: 0.31 V AC for a 100 MHz signal of 1.6 V. It always had the 20 MHz limit of the channels on, which keeps noise out of small voltages but also takes a third off at 20 MHz and
  four fifths at 100 MHz. Now the limit is on only where the wave is small on the screen ([docs/METER.md](docs/METER.md#voltmeter)). 0.13.0 has this fault. The frequency beside it could be a wrong one for a second, too: now it
  stays empty until the counter has counted.
* **All voltages ten times off, or `No samples from the scope`, after a late answer.** The meters, the Bode plot, the curve tracer and `dsomod cal check` and `resp` ask for the Probe setting when they start. No answer in time was taken for 1X. Now
  they ask up to four times, before they change anything, and stop with a message if there is none.
* **The scope no longer noticed a USB stick** once dsomod had restarted phoenix: after the dsomod menu, the logic analyzer, the Terminal, another theme, or a restart by the watchdog. No stick sign, and
  Utility → Update and phoenix's Save to USB did nothing until the next power-on. Every version before this one has it ([docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#phoenixs-message-bus-hwc)).
* **dsomod's screens stood still after a USB keyboard or mouse was pulled out** while one of them was open: a capture of the logic analyzer stayed at 0 %, until the next key or mouse click. On the normal screen
  dsomod's watcher used all the free time of the processor until the next key. Every version before this one has it. Now a device that is gone is dropped; `make test-mouse` tries it.
* **A knob step went two lines in an open list** when it came from the web page or from a USB keyboard or mouse
  ([docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc)).
* **The first digit of the sample rate was missing** in the stock look after each start, `00.00KSa/s` for `500.00KSa/s`, until something else painted that place. A text at the edge of the part that is painted lost the letter there
  ([docs/PERFORMANCE.md](docs/PERFORMANCE.md#what-phoenix-wasted)).
* **phoenix's box with the delay** stayed on the screen when SCPI, or a meter that puts the settings back, had changed the delay. Now it goes after 8 s.
* **phoenix's dB grid over the spectrum screen.** With Math → FFT on, phoenix drew its own grid and labels over the analyzer's picture, and they stayed there.

### Tested

* On a PC: the 24 test groups; `make test-mouse` is new (4000 movements and paintings in random order, no wrong pixel). `make test-meter` has 510 checks of the arithmetic, 4291 of the part tester, and 55 screens in each of the ten themes.
  `make test-spectrum` looks for the fundamental of square waves, sawtooths and pulses with folded harmonics at seven sample rates: 327 of 327 found.
* Logic Analyzer, in the emulator: [the list in LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#results-long-captures-2026-12-20). One owner of a real Kingst LA1010 reported a triggered capture at 4 MHz with I2C decoded, with 0.12.6.
* In the emulator (2026-12-19 and 20): [the list in METER.md](docs/METER.md#how-it-was-tested). With 1X and with 10X probes, and with Display → Refresh on Stock and 4M points too. All settings of the scope equal before and after.
* The mouse, in the emulator with a USB mouse and a USB tablet: the pointer over the running scope (in all of 141 readings of the framebuffer), phoenix's and dsomod's lists, the boxes in the stock look and with a theme, the
  logic analyzer, the four meters, the spectrum, the dsomod menu, the Terminal.
* The USB stick, in the emulator: plugged and unplugged after `dsomod phoenix-restart`, the dsomod menu, the logic analyzer and a killed phoenix. The sign came and went each time, and Update opened.
* The package over the published 0.13.0 in the emulator: the user's settings and calibration files are the same to the byte. After it every item of dsomod in the scope's menus was pressed.
* **On a real DSO2D15 (2026-12-20)**, the files put on over the network on top of 0.13.0: it starts, all hooks are on, phoenix's settings and all settings files are the same as before. The spectrum with a 100 MHz signal: what stood out there,
  the speed and the scale, is corrected above and was measured again there. The logic analyzer's screen opens and closes, without an analyzer. LCR Meter, Impedance and Part Tester, with nothing on Gen Out and
  the 100 MHz signal on CH1: they open, say that CH1 has another signal, and close; every setting and the meters' calibration are the same after it, and Gen Out is off again. The voltmeter reads that signal as 1.58 to 1.69 V AC, the spectrum
  as 1.59 V. **Not tried there yet:** a part in the impedance graph or the part tester, long captures, a USB mouse, and the package itself from a stick.

## 0.13.0 (2026-12-20, pre-release): LCR meter and voltmeter

### Added

* **Utility → Apps → LCR Meter** (D models): C, L, R and Z of a part, with D, Q, ESR and phase, through a known resistor, at six
  frequencies from 100 Hz to 1 MHz. On the whole screen, in every theme. The estimated error of each reading is shown beside it
  ([docs/METER.md](docs/METER.md)). Swapped channels and a foreign signal are told, not shown as a value.
* **The LCR meter names the better setting**: another frequency or another resistor, when the reading would be clearly closer with it; the Short step,
  when a part is as small as its leads.
* **Utility → Apps → Voltmeter**: DC, AC or DC+AC of both channels, frequency, minimum, maximum, mean, difference.
* **Their own calibration**: how CH2 differs from CH1 at each V/div and frequency, the known resistors, the open and the shorted leads, the
  voltmeter's zero and gain. One for each Probe setting. Hantek's calibration is neither changed nor needed.
* `dsomod meter` on the console; `Save to USB` writes the readings to `dsomod_meter.csv`.
* Opening one of dsomod's measuring screens closes the others, these two included. While they are open nothing of phoenix reaches the
  screen and no key reaches phoenix.

### Fixed

* **Settings of a measurement stored as the user's.** The scope stores its settings 3 s after a key. With the Bode plot or the curve tracer running, it stored
  what those had set. When the scope was switched off then, it came up with the generator on and another V/div. Now phoenix
  waits until the settings are back ([docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#settings-that-are-only-lent-pkeyc)).

### Tested

* On a PC: the 23 test groups; `make test-meter` is new (the arithmetic with noise, 8 bits and channels that differ; every screen in every theme).
* In the emulator (2026-12-19), whose FPGA model can now have an LCR circuit with cables on its channels, and channels and a generator that are wrong on
  purpose ([docs/emulator.md](docs/emulator.md)): 25 parts within 1.5 % and within the error shown; the voltmeter from DC to 15 MHz; all ways of
  closing, also with the job killed, with the settings equal before and after.
* The package over 0.12.6 in the emulator, with the first build of 2026-12-19, and every menu item after it. What the real scope brought up was then
  corrected there; the emulator's menu test was not repeated with the last build.
* On a real DSO2D15 (2026-12-19), the last build's files put on over the network: both meters open, find their range and close, with every setting equal
  before and after, with 10X probes and Refresh on Stock too. Its channels were calibrated twice, with results
  within 0.25 % of each other. A 100 nF capacitor read 102.6 nF (a handheld LCR meter: about 102 nF); a coil that the handheld meter showed as about
  24.4 µH read 25.4 µH at 100 kHz and 22.5 µH at 1 MHz. Not done there: a known voltage, and the calibration steps Short, Resistors, Zero and Gain.

## 0.12.6 (2026-12-19, pre-release): Auto no longer pauses a filter that fits

### Fixed

* **After Auto, Smooth stayed paused with signals that the filter lets through.** Seen on a real scope with 0.12.5: a square
  wave of 20 MHz with much ringing and Low-pass 3 (up to 29 MHz). The filter keeps 85 % of the 20 MHz, but 0.12.5 looked at the power
  of the whole trace, and 53 % of that was the ringing that the filter is there to remove. Now a setting is paused only if less
  than a fifth of the signal's height would be left
  ([docs/SMOOTHING.md](docs/SMOOTHING.md#after-auto)).
* The corner's warning `cuts the signal` came up in the same case. It now needs two thirds of the power gone, not half.

### Changed

* **A paused setting comes back by itself** when the signal has become one that the filter leaves. Before, it took another
  Auto or a change of the setting.

### Tested

* On a PC: the 22 test groups; new in `make test-smooth` are the 20 MHz wave and its ringing, and the way back.
* In the emulator (2026-12-19): 20 MHz, 50 MHz, then 12 MHz without another Auto, and 5 Hz, on both channels; the package
  installed over 0.12.5.
* On a real scope, a DSO2D15 (2026-12-19), over the network: the 20 MHz wave from above with Low-pass 3, 4 and 5. After Auto, 3 is on,
  4 is on with the warning, 5 is paused.

## 0.12.5 (2026-12-19, pre-release): Auto keeps the smoothing settings

### Changed

* **Auto no longer switches Smooth and Spikes off.** Asked for in GitHub issue #1. Since 0.12.1 the Auto key set both
  of them to Off on both channels, whatever the signal was, because a low-pass can make a fast signal a flat line. Now Auto
  finds and locks the bare signal, then the settings are tried on copies of the next ten captures, each channel on its
  own, and come on again by themselves. Only a setting that would take more than half of the signal's power away is
  **paused**: a message and the line in the corner say which one, the menu keeps its value, and the next Auto tries it
  again. Cancel or a new setting ends the pause
  ([docs/SMOOTHING.md](docs/SMOOTHING.md#after-auto)).

### Tested

* On a PC: the 22 test groups; `make test-smooth` has the new behaviour with slow and fast signals on both channels.
* In the emulator (2026-12-19): Auto with 1, 2 and 5 Hz, 10 kHz and 50 MHz on both channels, with 1 kHz on CH1 and
  20.3 MHz on CH2, Cancel, `:AUToset`; the package installed over 0.12.4. Also the other complaint of the same comment, that setting one channel reset the other:
  Smooth, Level and Spikes set on CH1, then on CH2, then read again in CH1's menu. Each channel kept its own. That
  was the menu fault of 0.12.2 and 0.12.3, fixed in 0.12.4.
* On a real scope, a DSO2D15 (2026-12-19), its files put there over the network on top of 0.12.1: it starts, all hooks are
  on, the CH1 and CH2 menus show each channel's own settings, and with a 500 kHz square wave the smoothing is on again
  after Auto. With 50 MHz (tried after the release) Low-pass 3 is paused, Spikes stays on, and Cancel brings everything back.

## 0.12.4 (2026-12-19, pre-release): menu items work again, LA1010 setup on the scope

### Fixed

* **Most of dsomod's items in phoenix's menus did nothing in 0.12.2 and 0.12.3.** They were shown, but pressing them
  had no effect, in 21 of the 24 menus: CH1 and CH2 (Smooth, Spikes, Level), Trigger (Auto Level, Sensitivity, Align,
  On V/div, Qualify, the pattern codes), Decode (**Logic Analyzer**, **D0-D7**), Display (Theme, Wave Look, Grid
  Style, Effects, Refresh), Wave Gen (Bode Plot, the Arb items), Measure (Logger), Math and FFT (Harmonics, Spectrum).
  Utility with Apps and System, and Quick Save, worked. The count of phoenix's own items that came with "Apps on page
  1" in 0.12.2 left out those that open a list (`<sub_menu>`), and dsomod leaves a menu alone whose count is wrong.
  Now everything that stands directly in a menu file counts (`menuxml.h`), and where dsomod's items are the last ones
  a wrong count no longer matters. If you have 0.12.2 or 0.12.3, please update.
* A stick pulled out right after Kingst's files were copied could be left with a half-deleted file.

### Changed

* **Kingst LA1010: no PC tools needed.** Copy Kingst's download *KingstVIS for Linux* to a USB stick, open Decode →
  Logic Analyzer with it in, and dsomod takes the LA1010's files out of it, showing how far it is; then swap the stick
  for the analyzer. sigrok's script still works ([step by step](docs/guides/kingst-la1010.md#kingst-la1010-step-by-step)). An
  LA1010 without its files says at once what it needs, not only after RUN. `kvis.c` reads `.tar.gz`, the program in
  it, and Qt's resource tables in that; nothing of Kingst's is executed or included.

### Tested

* On a PC: the 22 test groups; new are `make test-menu` (3663 menu files of Hantek's firmware counted as an XML parser
  does) and the KingstVIS tests in `make test-la` (3072 checks, with made-up files in programs made by Qt's own tool). The files
  from KingstVIS 3.6.6 compared with what a separate script finds in it: the same.
* In the emulator (2026-12-19): a new test, `suniv/tests/all_menus.py`, opens every menu that has items of dsomod's
  and presses Logic Analyzer. The released 0.12.3 fails it in 21 menus; 0.12.4, installed over it through Utility →
  Update, passes. The LA1010's setup from the menu to a capture, with Kingst's real download (KingstVIS 3.6.6).
  **Not with a real LA1010, and not on a scope.**

## 0.12.3 (2026-12-19, pre-release): Kingst LA1010, experimental

### Added

* **Kingst LA1010 logic analyzer, channels D0–D7. Not tried on a real one.** Asked for in the same GitHub issue as
  0.12.2's changes. It works wherever the FX2 analyzers do: Decode → Logic Analyzer, the lanes beside CH1 and CH2,
  the web page's Logic tab, `dsomod la capture`. Written from what sigrok's `kingst-la2016` driver documents (our own
  code, `la_kingst.h` and `la.c`). Kingst's firmware and FPGA file are not included: you extract them from Kingst's
  KingstVIS with sigrok's script and bring them on a USB stick once
  ([LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#kingst-la1010-experimental)).
* `dsomod la kingst` copies and lists Kingst's files; `dsomod la kingst threshold VOLTS` sets the input threshold.
* `GET /api/la`: `kingst` for each device, and only the rates the analyzer plugged in can do.
* Emulator: a virtual LA1010, `KINGSTLA=1`.

### Changed

* A capture reports the rate it used. If the analyzer cannot do the one set, the next lower one is taken, and the
  screen, the console and the file say so (only the LA1010 so far; the FX2 analyzers do every rate on the list).

### Fixed

* Closing the Logic Analyzer screen no longer resets the settings of the D0–D7 lanes (`dsomod la lanes set …`): the
  screen wrote its settings file anew and left out every key that was not its own (since 0.9.0).

### Tested

* On a PC: `make test-la`, with a new test of the LA1010's sample stream and registers (574653 checks).
* In the emulator (2026-12-19) against the virtual LA1010: 1.2 million samples at five rates and 150000 over the web,
  0 wrong; trigger, decoders, screen, lanes, web page; three model bytes and the error messages
  ([results](docs/LOGIC_ANALYZER.md#results-kingst-la1010-suniv-emulator-2026-12-19)).
* The package installed over 0.12.2 through Utility → Update in the emulator; its `dsomod` and `nograb.so` were the
  built ones. The virtual FX2 analyzer still worked after the capture code was rearranged: 620000 samples at 500k,
  1M, 3M and 24M, 0 wrong; trigger, I2C, screen, lanes, web.
* On a real LA1010 or on the scope: not yet.

## 0.12.2 (2026-12-19, pre-release): follower requests

What a user of a first-revision DSO2D15 asked for in a GitHub issue after using 0.10 to 0.12, with a screenshot of the
smoothing note over the measurement table.

### Changed

* **Notes at the bottom of the wave area stand above phoenix's measurements**, as high as they are: the row of boxes
  (25 px), **Statistics** (30 px for each box and the heading) or one channel's table (**All Measure**, 200 px). The
  height comes from phoenix's own state (`pmeas_panel()`, the same rule as phoenix's drawing at 0x66a20), so every
  note at the bottom corners follows: the smoothing note, a plugin's measure lines. Until 0.12.1 they kept 30 px and
  covered the table's and the statistics' lower rows.
* **Measure → Statistics shows the digits the values hold.** phoenix wrote every column with two decimals at most and
  dropped the zeros at the end (a steady 10 kHz was `10KHz`). Now each number goes down to its own uncertainty, from
  the spread phoenix keeps for the box: Rmse or half of Max − Min (the larger) for Cur, Max and Min, Rmse / √Count
  for Avg; never fewer digits than phoenix, at most 6 significant ones for times and frequencies and 4 for volts and
  percents
  ([MEASUREMENTS.md](docs/MEASUREMENTS.md#statistics-the-digits-the-values-hold)). One rule for every item; `dsomod
  report` shows `stat_digits`.
* **Utility: Apps and System on page 1**, after Language and Sound; Update stays on page 1, Pass/Fail and System Info
  go to page 2. Menu files have a new key, `after = N`: an item goes after phoenix's own N-th item, and phoenix's
  items behind it get their stock numbers back, so phoenix finds each one as before
  ([NATIVE_UI_INTEGRATION.md](docs/NATIVE_UI_INTEGRATION.md#adding-an-item)).

### Not done

* **Kingst LA1010** (16 channels): it needs Kingst's own FX2 firmware and FPGA bitstream, which dsomod cannot ship,
  and sigrok lists it as untested with its driver. Without an analyzer to test on, nothing was written; what it would
  take is in [LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#not-done-yet).

### Tested

* On a PC: `make test-meas` (11163 checks: the statistics' digits and each column's uncertainty, among them 20000
  random values checked to show the uncertainty's first digit last).
* In the emulator (2026-12-19, screenshots): the package installed over 0.12.0 through Utility → Update, and its
  `nograb.so` and `dsomod` were the built ones. Utility page 1 Language, Sound, Apps, System, Update and page 2
  Pass/Fail, System Info, Calibrate, FrontPanel Selftest, Legal Information; each of phoenix's items still did its
  own job (Update asked for the stick, Calibrate opened its prompt without starting, Sound switched, Language and
  Pass/Fail opened their menus) and Apps and System opened dsomod's. The smoothing note stood above the boxes, above
  Statistics and above the All Measure table. Statistics with a steady test signal: phoenix's text in every column;
  with the frequency stepped between 999 and 1001 Hz: Avg `999.996Hz` (1774 values) and `1.00007KHz` (831 values),
  Max `1.001KHz`, Cur `999Hz`.
* On the scope: not yet.

## 0.12.1 (2026-12-18, pre-release)

The faults found in the first hours of 0.12.0 on a real scope, a DSO2D15 with a 50 MHz signal on both channels, then
with 10 to 300 MHz from an Si5351 and the scope's own generator, and a trigger engine for two signals that are not in
step. Every fix was tried on that scope over the network; the packages themselves were built from the same commit.

### Added

* **Display theme Amber Phosphor** (`amber-phosphor`, Display → Theme → Amber/Green): an old bench scope on graphite,
  CH1 orange amber, CH2 phosphor green, a classic graticule with ticks and soft solid 2 px traces
  ([docs/THEME_SPECIFICATION.md](docs/THEME_SPECIFICATION.md)).
* **Trigger → Edge → Align Independent.** Two signals that are not in step both stand still: the channel that is not the
  trigger's source is drawn from its own edge next to the trigger, found in software between the samples, with its own level
  (or its middle), the slope set and a band from its noise. With **Average** each of its records is moved to its own edge
  first. The samples themselves are not changed, and the delays between the channels are worked out from the edges put back
  where they were captured, so they read as with Hardware (with Average they have no value). The time between the channels on
  the screen is not real in this mode; Hardware, the default, is phoenix's way. On a DSO2D15 with 10 MHz on CH1 and 7 MHz on
  CH2 the second's edge stood within 0.1 px from shot to shot, against 29 px with Hardware, also with Average, Normal, Single,
  other horizontal positions and slower time bases ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md)).
* **A trigger in software** (`strig.h`) for it: rising, falling or either edge, hysteresis, a band from the noise, glitch
  rejection, slow edges placed by a straight line through up to 64 samples, the place between the samples by a line or a sinc,
  a level that misses the signal moved to its middle. Tested on made-up records (`make test-trig`).
* **Sensitivity Auto also for the other channel's counter.** The channel that is not the trigger's source counts with a
  band of its own (FREQ, `:MEASure:CHANnel<n>:FREQ?`), which dsomod keeps at 15 codes at most; ±0.3 V of another signal on
  a 1 kHz sine made it count 495 to 522 kHz on a DSO2D15. With Auto that band goes past the noise on its edges, and further
  while the counter says more than the frames' frequency: 1000 to 1005 Hz after about 10 s
  ([docs/TRIGGER.md](docs/TRIGGER.md#auto)).
* `ALIGN_STATS` gives where each channel is drawn, frame by frame (`drawn=`): on a DSO2D15 the source sat within 0.03
  points (1 ns each) with Hardware and with Independent, and CH2 within 0.5 to 0.7 with Independent.
* `ALIGN_STATS` (`/tmp/dsomod-align.stats`) counts which way the trigger's source goes through the level at the trigger
  in each frame (`slope=up,down,neither`): a capture half a period off counts as down. On a DSO2D15 a 1 kHz sine with
  ±0.3 V of another signal on it was half a period off in about half of the classified frames with phoenix's band, and in
  none of them with Trigger → Sensitivity → Noise Rej.; 7 MHz, 1 MHz and 100 kHz were (nearly) all right
  ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md#jitter-wrong-triggers-and-traces-that-jump-by-half-a-period)).
* **Trigger → Sensitivity → Auto** (`dsomod trig sens auto`): the source's band is phoenix's until the signal needs
  more, then as wide as the noise on its edge asks, from the frames and from the trigger's own results (captures half a
  period off, a counter above the frames' frequency), at most 0.8 of the signal past the level and 60 codes. On a DSO2D15 a
  1 kHz sine with ±0.3 V of a 10 MHz square on it went from 10 to 16 captures of 21 to 27 half a period off to none,
  and a 1 Vpp one counted 1.000 kHz in place of 135 to 207 kHz; 100 kHz, 7 MHz and a clean square kept their band
  ([docs/TRIGGER.md](docs/TRIGGER.md#auto)).
* An analysis of the trigger path and of holdoff, with the measurements on a DSO2D15 and the tests still to be done
  ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md)).

### Fixed

* **FREQ of a slow wave with less than a period on the screen** (a 10 kHz sine at 5 µs/div) showed
  `*****`, and the counter counted the noise of another signal on it (0 to 308 kHz). One rule for all
  frequencies now checks the counter against the frame's own crossings of the counter's level:
  Sensitivity Auto widens the band when the counter counts more than the frame allows, and FREQ and
  PERIOD show the counter when the frame agrees with it, also where a ripple's crossings were taken for
  the period ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#the-counter-against-the-frame)).
* **Holdoff past 147.6 ms.** phoenix works out the FPGA's count as picoseconds times 125 MHz in 64-bit integers, which wraps
  round there: 1 s became 115 ms and 5 s 130 ms (read back from the scope), so a long holdoff did nothing useful. dsomod
  writes the right count, up to 34 s; on a DSO2D15 1 s gave 1.0 captures a second and 5 s 0.22 in Normal (6.5 before).
  `HOLDOFF_FIX=0` in `dsomod.conf` leaves phoenix's own ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md#holdoff)).
* **Align Independent: half of a trace drawn from nothing.** With CH2's coupling switched to GND and back, its level was
  above its signal, and its middle was worked out over the whole 4064-sample buffer, of which only the first 864 hold the
  capture: its "edge" was where the empty part starts, and the right half of the trace was flat. Only the samples that hold
  the capture are looked at now, as phoenix works them out.
* **Measurements phoenix did not work out read 0 on the web page.** `#MEAS` (the web page's Measure panel and Logger tab,
  the scope's logger, MQTT) passed on every item asked for, also those phoenix had not worked out for that frame, as 0. It now
  passes on only those whose bit phoenix set for the frame, which the screen's boxes check too; the rest have no value. Seen
  with Align Independent and Average, where the delays between the channels have no value: the screen showed none, the web
  page FRR 0.00 ns.

* **Align Independent at slow time bases: a flat line at 0 V.** Where the channel's segments are moved (no points between
  the samples, for example a 1 kHz signal on CH2 at 200 µs/div while CH1's 10 MHz is the source), moving it to the right
  showed the empty rest of the buffer (4000 of 4064 samples hold the capture there) as a line at 0 V. Its crossing is now
  looked for, and it is drawn, only within the capture's samples.
* **The trace stands still at the trigger.** Every record is placed by where the signal crosses the level
  between two samples. For a 50 MHz signal the edge at the trigger moved by 0.43 ns rms at 50 ns/div, 0.09 at 10 ns/div
  and 0.48 with **Average**, which shook five times more than Normal; now by 0.01 ns or less in all three. Hantek's software
  tries the same, but it does not work at 50 ns/div, and for Average it comes after adding up. `dsomod trig place stock` brings its way back
  ([docs/TRIGGER.md](docs/TRIGGER.md#horizontal-jitter)).
* **The curve between the samples is right**: libanolis's table drew a 50 MHz sine up to 3.3 % too high or
  too low, the new one 0.2 %. Each point now comes from 16 samples instead of 8, so this holds up to 190 MHz at 500 MSa/s.
* **Auto locks with two different signals.** It took the first channel for the trigger, so a slower signal on CH2 ran across the
  screen. Now the slowest signal is the trigger's source and decides the time base. A wave with a second hump in each period is
  no longer counted twice, and the level goes where the wave has no hump
  ([docs/TRIGGER.md](docs/TRIGGER.md#auto-with-two-signals-dsomod)).
* **Auto switches the smoothing off**, and Cancel brings it back (0.12.5 does this another way). A low-pass left on for an earlier signal made
  a 50 MHz signal a flat line without a frequency, on one channel only. The note in the corner now also
  says when a filter cuts the signal
  ([docs/SMOOTHING.md](docs/SMOOTHING.md#a-filter-that-takes-the-signal-away)).
* **The frequency is right at every time base, on both channels.** With 50 MHz, 10 µs/div and slower
  showed values such as 10.85 kHz, and no note. The FPGA's frequency counters, which should have corrected that, did not run on a
  real scope: Hantek's software starts them only with the DVM or Auto, and counts the channel that is not
  the trigger's source at an old level, so `:MEASure:CHANnel2:FREQ?` answered 0. Both counters now run all the time
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#what-was-wrong-on-a-real-scope)).
* **VTOP, VBASE, VAMP, VMID, RISE and FALL are right for waves with overshoot.** Hantek's software takes the fifth highest
  point for the top, which is the overshoot itself. **OVERSHOOT and PRESHOOT** no longer jump (0 to 19 % for a
  steady 50 MHz signal), and **FOV and FPRE** are no longer swapped
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#top-base-overshoot)).
* **WiFi comes back** when the adapter was gone for a second. The scope joined the network again, but had no
  address until the adapter was pulled or the network switched off and on. Each restart of the scope's software can do that.
* **FREQ stands still** at fast time bases: the last digits come from the counter, which looks at a whole second.
* **The generator's box** in the status bar follows changes from SCPI, the web page and the Arb editor; it kept the
  old frequency and voltage.
* **Wrong values from the FPGA are gone.** About one in fifteen reads of an FPGA register lost its first bits: the frequency
  counter said 808 or 936 instead of 1000. No wrong one in 1000 reads now
  ([docs/STOCK_ISSUES.md](docs/STOCK_ISSUES.md#wrong-values-from-the-fpga)).
* **RISE and FALL of fast and small signals.** They were 0 for a wave below 1.8 divisions, so from about 5 MHz up with the scope's own
  generator. Now from 16 steps of the converter (0.64 divisions) on.
* **The delays between the channels** (FRR, FFF, FRF, FFR) no longer jump by a whole period: two identical
  20 MHz signals read −2 or 48 ns, now 0.2. They are also worked out between the samples, and FRF and FFR of the
  channel that is not the source are no longer each other's
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#delays-between-the-channels)).
* **Signals near 200 MHz are measured right.** With 180 MHz on both channels FREQ jumped from 170 to 189 MHz, RISE up to 7.6 ns, and the
  counter of the trigger's source said 109 MHz. Now 180.00 MHz at every time base, RISE 1.7 to 2.05 ns. The trigger band was wider than the samples of
  so fast a wave reach, so edges were missed, for the trigger as well; and one uneven period decided the result. This also holds right after
  switching on, after another time base, and for waves only 7 steps of the converter high
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#180-mhz-on-a-real-scope)).
* **Above 200 MHz with two channels on** a note says what FREQ cannot know: "CH1: 240 MHz, or 260 MHz. Two channels cannot tell: switch one
  off". A wave too small or too fast to be read shows `*****` instead of a chance value
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#260-mhz-on-a-real-scope)).
* **A wave with another signal on it** (180 MHz with 50 MHz from the next probe) had RISE up to 7.9 ns for 2.2, a DUTY from 14 to 81 % and, at slow
  time bases, a frequency of the folded wave; with both equally high FREQ jumped between 47 and 100 MHz. Now right, or `*****`. When
  the wave repeats with the counter's period, FREQ is the counter's
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#two-different-signals-on-a-real-scope)).
* **The DVM's frequency** below 2 kHz came from one single period: 985 to 1002 Hz for a 1 kHz sine or ramp. Now it is the mean of two
  seconds: 1.000 to 1.001 kHz.
* **Slow signals with noise are triggered and counted once per edge.** At 100 mV/div Hantek's software uses a very narrow trigger band; a
  1 kHz sine was counted as up to 1027 Hz. A signal that is large enough gets the band of the other ranges
  ([docs/TRIGGER.md](docs/TRIGGER.md#sensitivity)).
* **Numbers stand still.** A value that changes keeps its decimals, its unit and its place: measurement boxes, the table, statistics,
  cursors, the DVM's frequency, the status bar, the generator's box and the web page's Measure panel, Analyzer and Logger. Hantek's
  software drops zeros at the end, so the text moved to and fro
  ([docs/UI_ARCHITECTURE.md](docs/UI_ARCHITECTURE.md#values-that-stay-in-their-place)).
* **The trigger level in the status bar** follows changes over SCPI and from the web page, and so do the **zero and trigger markers**
  at the left edge after `:CHANnel<n>:OFFSet`; they stayed at the old place.
* **The time in the status bar** stood still for minutes (since 0.12.0).
* **Measurement boxes and the table** no longer show `*****` after `:MEASure:ADISplay OFF` or `ON`, and the Measure key says when it
  switches all measurements off ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#when-nothing-is-measured)).
* **The trigger level's marker** at the left edge was drawn in CH1's yellow also for CH2, and over a channel's marker it hid the
  number: a yellow disc on the blue 2 read as a 1. It is now a ring with T in the colour of its source, and where it meets a channel's
  marker one mark shows both, `2T` ([docs/UI_ARCHITECTURE.md](docs/UI_ARCHITECTURE.md#cards-bars-and-badges-puic)).
* **50 MHz with a second hump showed 100 MHz** when the trigger's level went through the hump, as the counter counts the hump too.
  Now 49.7 to 50.2 MHz there, and 50.00 MHz at the level Auto chooses
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#when-the-triggers-level-goes-through-the-hump)).

### Found

* The generator's output falls with the frequency: 62 % of the voltage at 10 MHz and 30 % at 25 MHz, on the scope
  measured ([docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md#what-the-hardware-does)).
* The scope's sampling clock itself moves by ±0.26 ns at about 1.48 MHz, and CH2 passes half of what CH1 does at
  150 MHz and 40 % at 180 MHz, on the scope measured ([docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md#what-the-hardware-does)).

## 0.12.0 (2026-12-15, pre-release)

Written by an AI, as the whole `slop_firmware` branch it is on. The parts that can run on a
PC are tested there, and the whole was run in the emulator; not on a real scope yet.

### Added

* **Smoothing in the CH1 and CH2 menus** (page 2): `Smooth` (Low-pass, Peaks, Edges),
  `Level` 1 to 5 and `Spikes` (Low, Medium, High). The trace and the measurements see the
  smoothed points, the record, Math and the spectrum do not; the corner of the wave area
  says what is on and which bandwidth is left. `dsomod smooth`.
  See [docs/SMOOTHING.md](docs/SMOOTHING.md).
* **Spectrum analyzer up to 500 MHz from the scope's menu**: Apps → Spectrum → `Range`. It
  sets the span, a fast time base and the one-channel sample rate. Above the bandwidth the
  levels read low ([docs/SPECTRUM_ARCHITECTURE.md](docs/SPECTRUM_ARCHITECTURE.md#native-and-extended)).
* **Display → Refresh** (Smooth, Economy, Stock): how often the scope captures and draws
  ([docs/PERFORMANCE.md](docs/PERFORMANCE.md#even-frames)).

### Changed

* **Menu items with three values or more open a list.** The V0 knob moves the mark, a push
  takes the value, any other key closes the list. Before, each press went to the next value
  and ran its command ([docs/NATIVE_UI_INTEGRATION.md](docs/NATIVE_UI_INTEGRATION.md#lists)).
* **Much less work for the same picture** (emulator, against 0.11.0, two measurements on the
  screen): 30 captures a second in place of 19, 22 ms of CPU time for each in place of 50, and
  29 % of the CPU free where there was nothing left; without measurements the gain is small. Four
  wastes in Hantek's software are gone: the FPGA's chip select went through 18 file operations
  a transfer, a program was started ten times a second for a USB pin, every small repaint
  painted the whole screen, and pictures were filled pixel by pixel
  ([docs/PERFORMANCE.md](docs/PERFORMANCE.md#what-phoenix-wasted)).
* **The spectrum analyzer is faster**: 14 spectra a second in place of 2, the waterfall 11 in
  place of fewer than one (emulator). The waterfall starts empty when its screen is opened.
* **SCPI, the web page and the Logger get their answers in milliseconds**: a question no longer
  waits for the user interface thread's turn (emulator: 20 questions in 0.4 s, 20 s before;
  [docs/PERFORMANCE.md](docs/PERFORMANCE.md#a-question-takes-milliseconds-not-a-tenth-of-a-second)).
* A step of the time base knob shows after about 0.1 s (0.3 s before).
* **Frames come at even intervals.** Hantek's software draws three frames at once and then
  stands still for a tenth of a second; `Refresh` = Stock brings that back.
* **Nothing runs under a screen that covers it**: while the spectrum analyzer, the Bode plot
  or the curve tracer is shown, the scope no longer draws its traces or works out its
  measurements and Math underneath.
* **One dsomod screen at a time**: opening one closes those that would disturb it.
* Web page: a knob has a `‹` and a `›` beside it, further from the middle than the old halves;
  a click in the middle pushes. Moving, dragging or the wheel over a knob does nothing any more.
* Web page: new pictures for all screens under **Screens**.

### Fixed

* Snow on the screen at power-on with dsomod's first network kernel: it is now blacked out
  as soon as the start scripts run. The network kernel package of 0.11.0 removes the cause
  ([docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md#boot-pictures)).
* Renderer Stock with a coloured theme: the box behind the logo had red and blue exchanged.

## 0.11.0 (2026-12-13, pre-release)

Use this one in place of 0.10.0, which has the USB keyboard fault below.

### Added

* **Terminal**: a root shell on the scope's own screen with a USB keyboard (Ctrl+Alt+T, or the
  dsomod menu → Terminal; US, Turkish Q, German, French and UK layouts) and a **Terminal** tab
  on the web page. The tab follows SSH: no password login over SSH, no terminal on the page.
  `WEB_TERMINAL=0` in `dsomod_wifi.txt` takes it away. See [docs/TERMINAL.md](docs/TERMINAL.md).
* `dsomod top`: the processes with their processor time and memory, and a way to end one, as `htop`
  does. In the Terminal, over SSH, and as **Tasks** on the web page's Terminal tab.
* `dsomod fetch`: the scope in one picture, as `neofetch` does (without the serial number).
* **Web Server** Off/On in Utility → System and in the dsomod menu → Network: stops only the web
  page and SCPI over the network; WiFi and SSH stay. `dsomod-net web 0|1`.

Written by an AI, as the whole `slop_firmware` branch it is on; the `main` branch stays at
0.1.0, the network firmware. Tested in the emulator. It is installed on one real DSO2D15,
where WiFi, the web page, its Terminal, a display theme and the spectrum screen were seen
working. The update from 0.10.0, the uninstall and an install on the stock firmware with the
network kernel ran on a copy of a real DSO2D15's flash; its calibration files stayed the same
to the byte.

### Changed

* USB keyboard: a key pressed with Ctrl or Alt held no longer works as a panel key.
* `dsomod watch` takes about half the processor time while nothing happens (1.2 % in place of 2.5 % in the
  emulator): it no longer goes through all processes twice every 2 s to find phoenix.

### Fixed

* **USB keyboards and mice did not work at all in 0.10.0** after a normal start: `dsomod usbkeys`
  started before the folder `/dev/input` existed, could not watch it, and never saw a
  keyboard, whether plugged in before or after the start. Found in the emulator with a copy of a real
  scope's flash.
* Web page, Scope tab: the key **X** no longer presses Default Setup. One wrong key reset
  the scope's settings without a question. The button on the page is still there.

## 0.10.0 (2026-12-13, replaced by 0.11.0)

The first version after 0.1.0 meant to be installed. It holds everything listed under 0.2.0
to 0.9.0, which were never released on their own. Tested in the suniv emulator only: on a
real scope, begin with the
[short first run](docs/HARDWARE_TEST_PLAN.md#the-short-first-run). Never published.

### Added

* **Spectrum analyzer**: spectrum with density,
  waterfall and ACPR/channel power, a tracking generator (D models), an EMI pre-scan
  (pre-compliance only, not a compliance measurement), VSA; `:SPECtrum` SCPI commands.
  Utility → Apps → Spectrum, Math → Spectrum. Live only while the screen holds 4000 samples or
  fewer. See [docs/SPECTRUM_ARCHITECTURE.md](docs/SPECTRUM_ARCHITECTURE.md) and
  [docs/SPECTRUM_KNOWN_LIMITATIONS.md](docs/SPECTRUM_KNOWN_LIMITATIONS.md).
* Web API for the spectrum analyzer: `GET`/`POST /api/spec` (settings, results, start
  and stop, actions) and `GET /api/spec/trace` (the display traces, binary).
  See [docs/WEB_API.md](docs/WEB_API.md#spectrum-analyzer-apispec).
* Web page, **Spectrum** tab: the scope's spectrum analyzer in the browser, with its
  settings, markers, waterfall and results, and the screens of the tracking generator, EMI
  and VSA ([docs/SPECTRUM_ARCHITECTURE.md](docs/SPECTRUM_ARCHITECTURE.md#the-web-pages-spectrum-tab)).
  The Python SDK has it too (`spectrum_set`, `spectrum_trace`, ...).
* `dsomod bench spectrum`: phoenix and the spectrum analyzer's job (CPU time, memory)
  with the analyzer off and on. See [docs/BENCHMARKS.md](docs/BENCHMARKS.md#dsomod-bench).

* **Own menus**: Utility → **Apps** (the instruments), Utility → **System** (the scope
  itself: network, clock, health, the dsomod menu) and Apps → **Spectrum** (everything of
  the spectrum analyzer). Utility has two pages again instead of five, and the spectrum's
  settings are no longer spread over eight menus. A menu file or a plugin can add its own
  ([docs/NATIVE_UI_INTEGRATION.md](docs/NATIVE_UI_INTEGRATION.md#the-apps-spectrum-and-system-menus)).

* **Clock**: time zone in Utility → System → Zone East / Zone West and on the web page (Info →
  Clock), which gives the scope your computer's zone if none is set; a DS3231 or DS1307
  module on the scope's I2C bus is found by itself, read at start and set with the clock.
  `dsomod clock`, `/api/clock`. See [docs/CLOCK.md](docs/CLOCK.md).
* **Web page, Scope tab**: drawn like the scope's front panel, with working knobs and keys
  in their real places. Its **Screens** panel opens every screen and function with one
  click and has a search. Also: `GET`/`POST /api/menu`, the menu items dsomod and plugins
  add ([docs/WEB_API.md](docs/WEB_API.md#menu-items-apimenu)).
* Trigger → **Auto Level**: in Auto mode, a trigger level that misses the signal goes to the
  signal's middle by itself (off by default). Trigger → **Sensitivity**: High for small
  signals, Noise Rej. for noisy ones ([docs/TRIGGER.md](docs/TRIGGER.md#auto-level)).
* Spectrum analyzer: **Screen** (Apps → Spectrum) and Math → Spectrum open any of its nine
  screens in one step.

* Web page, Scope → Generator (D models): a **frequency sweep**, which Hantek's menus do not
  have, and bursts of 1 to 1024 periods. See
  [docs/AWG.md](docs/AWG.md#sweep-modulation-and-burst-web-page).
* **Measurements**: FREQ, PERIOD, the widths, the duty cycles, RISE and FALL are taken
  between the samples and over all periods on the screen: within 0.1 % from 50 to 449 MHz in
  the emulator, where phoenix alone is up to 26 % off. When the sample rate is too slow for
  the signal, or a long record is on the screen, FREQ and PERIOD come from the FPGA's
  counter, and a note says when the wave on the screen is not the real one
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md)).
* Emulator: the generator's AM, FM and burst modes, from the registers phoenix writes
  ([docs/FPGA_INTERFACE.md](docs/FPGA_INTERFACE.md#modulation-and-burst));
  `check_screens.py generator` checks every wave, AM, FM, the sweep and a burst.

* Spectrum analyzer: the **peak table** (Screen → Peaks) lists the peaks with
  frequency, level and dBc. It was empty unless Spurs was the measurement.

### Changed

* **One look from the splash on**: the boot splash shows dsomod's mark and wordmark
  ([docs/BRAND.md](docs/BRAND.md)) in the theme's colours, and the dsomod menu's title and
  the status bar use the same mark. With a theme, the status bar shows the logo again
  while the whole record is on the screen; the overview of the record takes its place only
  when there is something to overview. `make kernel LOGO=dsomod` builds the (separate,
  manual) kernel with the same picture; the default stays Hantek's.
* Themes: the channel cards' AC, GND and BW signs are in the channel's colour; they were
  black on dark.
* Spectrum analyzer: another unit keeps the reference, the peak threshold and
  the trigger level where they are (100 dBµV becomes 0.1 V rms, not 100 V), and volts and
  watts are shown with mV, µV, µW. The waterfall works in volts and watts, and starts again
  when the frequency range changes, so that no row is drawn under a wrong axis. The EMI and
  generator screens no longer leave their scale behind in the spectrum.
* Themes with Renderer dsomod need about 40 % less CPU time per capture (emulator: 35.3
  → 20.6 ms; Hantek's own firmware 16.5 ms), and the scope answers its keys and knobs
  sooner. The traces, icons and colours are the same as before. With dsomod's default
  settings the scope was and is as fast as with Hantek's firmware. Both were measured in
  the emulator only. See
  [docs/BENCHMARKS.md](docs/BENCHMARKS.md#is-dsomod-slower-than-hanteks-firmware-emulator-2026-12-12).
* The web page's knobs turn about four times as fast (60 ms a step, was 250 ms).
* Utility → Apps also has Curve Tracer and Segments while those features are on.
* The spectrum analyzer is on by default; the other optional features stay off. The dsomod
  menu's and the web page's list of them is now called Features.
* **Leaving the dsomod menu no longer reboots the scope**: it starts the scope application
  again (about 10 seconds), and reboots only after a change that needs it.
  `EXIT_ACTION` in `dsomod.conf` is `auto` now; an update changes it only if it still was
  the old default.
* Web page, Live screen: about 8 pictures a second instead of 4.6, with two thirds of the
  CPU time (emulator, instruction-counted, wired).

* The clock is set from the network by itself after a connection; `NTP=0` turns that off.
  The default server is your router's own or `time.cloudflare.com`, no longer
  `pool.ntp.org`. See [docs/CLOCK.md](docs/CLOCK.md).
* The dsomod menu begins with Tools; Overclock, the one risky entry, is the last before Exit.

### Fixed

* Status bar with a theme: the sample rate (125.00MSa/s) ran into the time base and the
  memory depth beside it. It is written without needless zeros now (125MSa/s).
* C models: the items that need the signal generator (Bode Plot, TG Sweep, Gen Cal and
  others) are no longer in the menus; they could only answer that there is no generator.
  Menu files can say `needs = generator`.
* A menu item with several `feature =` lines (a plugin's own and PLUGINS) followed only the
  last one; all must be on now.
* Math → Harmonics: "no periodic signal" above about a third of the sample rate (397 MHz at
  1 GSa/s); it works up to 0.45 of it now. Bode Plot and `dsomod cal resp` use the same
  frequency estimate.
* Keys that did nothing: Hantek's software loses a key press that ends while its screen
  stands still, and 3 s after every key it stood still to write all its settings files
  again. No press is lost now, and only settings that changed are written, which also
  saves flash writes. Found and tested in the emulator. See
  [docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc).
* **A freeze in Hantek's own software**: with a Normal trigger, Stop while the scope waits for
  the next trigger, then save the waveform or read the record: the screen and the keys were
  dead until the watchdog restarted the scope's software a minute later. Such a read now
  ends with "no record". Found and tested in the emulator. See
  [docs/QUICK_FETCH.md](docs/QUICK_FETCH.md#file-format).
* **The scope no longer stays in STOP, and no longer restarts, after a record read that was
  cut off**: Harmonics turned off, a web download left, a killed `dsomod wave`. Hantek's
  software waits for the rest of the record for ever; going on with Run then crashed it.
  See [docs/QUICK_FETCH.md](docs/QUICK_FETCH.md#file-format). The web page and other
  commands also get their answers while a long record is read.
* **A wrong sample rate, or a restart, after a setting changed while a record was read**: the
  time base, the memory depth or a channel changed during a web download, `dsomod wave` or
  with Harmonics on could leave the scope at its old sample rate (5 µs/div with 25 kSa/s),
  or make Hantek's software crash. The change is now made at once and the read is given up.
  See [docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#calls-into-phoenix-pscpic).
* Bode Plot, Curve Tracer and the spectrum's tracking generator gave no points, or wrong ones,
  when the generator's modulation or burst was on. They switch it off and back on.
* Spectrum analyzer: levels and frequencies were wrong for one reading after a V/div or
  time base change, and at 100 and 200 ns/div (a 4 MHz sine read 50 times too low). Peak
  frequencies and levels are now corrected for the window (the flat top's were off by up to
  0.17 bins). The alias check no longer narrows the span. Switching off and on again
  quickly works, and the screen is back at once. The duty cycle stays at or under 100 %.
* Harmonics: THD+N was wrong by up to a factor of 2 for clean signals, or 0.00 %.
* Boxes in the wave area (Harmonics, the logger, the ARB preview, messages) no longer cover
  each other, and with Zoom on they are drawn once. The zoomed plot keeps the theme's grid
  after Zoom was used a few times.
* `dsomod spectrum set` takes several KEY VALUE pairs; more than one were ignored.
* With the Spectrum Analyzer feature on, Network, Net Info, Time Sync, Hook Report and the
  whole Apps menu were missing: dsomod's menu items were more than the limit of 64.
* A menu item that answered with one character (a plugin, for example) could make the
  scope app hang for a minute, until the watchdog restarted it.
* Spectrum analyzer, the span knob: from the whole range it narrowed about a centre that was
  not the one shown, so the first turns lost the signal; now they keep the marker or the
  strongest signal in view. After a narrow span it could not go wide again, because the time
  base never got faster. A press shows the whole range and puts the time base back.
* Menu choices whose state file did not exist yet showed the first choice, not the one in
  use: after a start, Spectrum → Window said Rect (it is BH4) and Average 1 (it is 8).
* Spectrum analyzer: switched on and off again within a second or two, its job could stay
  behind and keep setting the time base for the span (5 ms/div), so Harmonics and the
  measurements found no signal.
* Spectrum analyzer: settings sent while it was still starting (a few seconds) were saved
  but not used until the next change.
* Spectrum analyzer: the header gives the centre and span of the graph, not the ones asked
  for when the samples or the nominal bandwidth do not reach that far. Its texts no longer
  run into each other with many badges (CH1+CH2, SYNTHETIC SIGNAL).
* Boxes at the top of the wave area (Harmonics, measurements, messages) stay below the
  spectrum's header while it is shown.
* EMI pre-scan: the table's frequency and peak no longer touch, the pre-compliance note is
  readable, the level knob also reaches the signals after the fifth, and the reason why a
  signal has no quasi-peak value is shown.
* VSA: the symbol rate reads "250 kBd"; a missing character in the header is gone.
* Spectrum analyzer: the Synthetic source's tones are at 40.1 and 70.3 MHz (they were above
  the 100 MHz that Native shows on the 2x10 models).
* A package installed after phoenix had been restarted from an SSH session (`dsomod
  phoenix-restart`) ended at "Rebooting..." and did not restart the scope: the session's
  PATH has no `/sbin`, and phoenix and the package script inherited it. Both `dsomod` and the
  packages now add the missing directories. The install itself was complete.

## 0.9.0 (never released on its own; in 0.10.0)

Phase 7 of the [roadmap](docs/ROADMAP.md): experiments. Every feature of this phase is off
until turned on, and was tested in the suniv emulator only. See
[docs/EXPERIMENTAL.md](docs/EXPERIMENTAL.md), which also explains what this hardware does
not allow (live SDR or TV, the scope as a USB sound card) and why.

### Added

* **Experimental feature flags**: dsomod menu → Tools → Experimental, the web page's
  Info tab, `dsomod feature on|off NAME`, `GET`/`POST /api/features`. Kept in
  `/etc/dsomod/features.conf`. A `menu.d` item with `feature = NAME` follows the flag;
  `/api/status` lists the flags that are on.
* **Audio analyzer** (feature `AUDIO`): Save/Recall → **Save WAV** writes the record to the
  USB stick as a 16-bit WAV file (CH1 left, CH2 right; also `dsomod wave --wav`); the web
  Analyzer's **Audio** pane gives level, THD, THD+N, SNR, SINAD, ENOB, H2–H5 and CH2
  against CH1 (level, phase, correlation) for the samples in view, and saves them as WAV.
* **SDR receiver** (feature `SDR`): the web Analyzer's **SDR** row demodulates AM, FM, USB
  and LSB from the samples in view of one record (not live): tune by typing or by
  clicking the FFT; carrier level and AM depth, FM carrier and deviation; a spectrogram
  of the band and the demodulated signal; play it, save it as WAV, save the band as I/Q.
* **Curve tracer** (feature `CURVE`, D models): Wave Gen → **Curve Tracer** and **Curve R**
  draw the current-voltage curve of a part in series with a resistor on the generator,
  live in the wave area (rising and falling halves apart), with the resistance or the
  voltage at 1 mA; the settings go back and the last curve goes to the USB stick at Off.
  `dsomod curve`.
* **Segmented memory** (feature `SEGMENTS`): Acquire → **Segments** keeps 10 to 500
  records, one per trigger, with their times (in software: Single again and again, with
  dead time between records; 4K or 40K memory). Progress at the top of the wave area; a
  press stops it; the records go to the USB stick. The web Analyzer's **Segments** pane
  lists them, starts and stops a capture, and shows any record in the Analyzer.
  `dsomod segments`, `GET`/`POST /api/seg`, `GET /api/wave?seg=N`.
* **Trigger additions** (see [docs/TRIGGER.md](docs/TRIGGER.md)):
  * Trigger → Pattern → **CH1 Code** and **CH2 Code** (page 2) set the pattern codes that
    phoenix's own item hides: X, H, L, R, F, D. Experimental: whether the FPGA acts on R,
    F and D is not known.
  * Trigger → **Qualify**, in every trigger type's menu, keeps pressing Single until a
    capture passes a software test, then stops on it. The tests are: the trace enters
    or misses the box of the manual cursors, or a measurement moves 5 % or 20 %. The
    trigger is not changed. There is dead time between captures (about 2 s each in the
    emulator).
  * `dsomod trig`.
* **Analog TV** (feature `TV`): the web Analyzer's **TV** row turns a record of composite
  video (PAL, SECAM, NTSC) into its picture, black and white: a frame (two fields), one
  field or the lines in order; line standard found from the line length; a colour
  filter; a click on a line shows it in the waveform plot; PNG.
* **Several scopes** (SDK): `dsomod_multi.py HOST,HOST status|same|single|read`: set the
  scopes alike, arm them all and read every record; `--align CH` puts the records on one
  time axis by cross-correlating a signal every scope sees (no shared clock or trigger:
  no sample-exact synchronization). `make test-sdk`.
* **External module** (feature `EXT`): an ESP32 or RP2040 board on the front USB port
  (CDC-ACM or FTDI, driven through usbfs: the kernels have no USB serial drivers) or on
  Wi-Fi (`EXT_LINK=tcp:HOST:PORT`). Utility → **Ext Module** shows its readings in the
  wave area every second; the web page's Info tab shows them and sends commands; `dsomod
  ext status|read|ask|devices|show`; `GET`/`POST /api/ext`. A line protocol (GPIO, PWM,
  frequency, pulses, readings) with a reference Arduino firmware and a Python simulator
  in `workspace/ext`; `make test-ext`. See [docs/EXT_MODULE.md](docs/EXT_MODULE.md).
* **Plugins** (feature `PLUGINS`): a folder with a manifest (`plugin.conf`: name,
  version, the dsomod version and the plugins it needs, the events it wants) and any of:
  items for phoenix's menus, an `event` program (boot, phoenix-start, network-up,
  usb-in, usb-out, saved), an `scpi` program for `:PLUGin:NAME:...` commands, a
  `measure` program whose readings Measure → **Plugin Meas** shows in the wave area, and
  `www/web.js` for the web page (`dsomod.register()`: functions for the virtual channels,
  measurements and decoders in the Analyzer's **Plugins** pane, a card on the Info tab).
  Installed from a checked `.tar` (or a folder), turned on and off, removed: dsomod menu
  → Tools → **Plugins** (from the USB stick), the web page's Info → **Plugins**, `dsomod
  plugin`, `/api/plugins`. Programs run in a sandbox (own user id, no network or USB
  stick unless `NEEDS=` asks, no access to settings, passwords or hardware, limits on
  memory, processes, files and time). Plugins must be signed (Ed25519, `plugin.sig`)
  with a trusted key unless Utility → System → Unsigned allows others; `make plugin-sign`
  builds the PC's signing tool, `make plugins PLUGIN_KEY=` signs. Two examples in
  `workspace/plugins`, `make plugins`, `make test-plugins`. See
  [docs/PLUGINS.md](docs/PLUGINS.md).
* Emulator: `DUT_DIODE=<ohms>`, a silicon diode in series with a resistor on the
  generator, for the curve tracer. `EXTSERIAL=<port>`, an FTDI USB serial adapter whose
  other end is a socket (QEMU now builds `usb-serial`: `make suniv-qemu` again).
* Overlay text boxes can sit at the top in the middle (`dsomod overlay text -c tc`).
* Native menu: up to 64 items in 16 menus (was 32 in 8), room for the plugins' items.
* Overlay text boxes at the bottom corners sit higher, clear of phoenix's row of
  measurements.
* Native menu: a background job can make choice items show their state file again
  (`/tmp/dsomod-menusync`), so an item goes back to Off when its job ends by itself. The
  menu is drawn again then, so an open menu shows the change at once.
* **Display themes** ([docs/THEME_SPECIFICATION.md](docs/THEME_SPECIFICATION.md)): Neon
  Lab, Ocean Blue, Candy Scope, Retro CRT, Amber Classic, Daylight, Spectrum HD and
  Stacked MSO, plus your own (`custom`, import, export). A theme sets colours of the
  traces, widgets and menus, a background gradient, a grid style, a trace look (classic,
  soft, glow, phosphor with intensity grades), card corners and the logo. Display →
  **Theme**, **Wave Look**, **Grid Style**, **Effects**; `dsomod theme`. Stock stays the
  default until a theme is picked. Each theme also has its own panel style. The keys
  `panels` (gradient, flat, soft, glass), `icons` (mono, color), `card_tint` (measurement
  cards in their channel's colour) and `scanlines` shape cards, menus, dialogs and bars
  alike. `grid_style = crt` gets ticks on the centre lines. `lane_colors` and
  `lane_height` style the logic analyzer's lanes, in the wave area and on its own screen.
* **dsomod's graphics engine** ([docs/UI_ARCHITECTURE.md](docs/UI_ARCHITECTURE.md)):
  with a theme, nograb.so draws the screen itself inside phoenix's own frame. Traces are
  anti-aliased lines of any width with glow and persistence from phoenix's own samples
  (nothing interpolated). Text everywhere uses anti-aliased Inter faces with tabular
  digits ([docs/FONTS.md](docs/FONTS.md)). Channel and generator boxes become cards
  with original waveform icons. The status bar gets a gradient, a state badge and H/D/T
  badges. Measurement and cursor readouts become caption-and-value cards. Display →
  **Renderer** (Theme, dsomod, Stock) switches live; Stock is phoenix's own drawing.
  Timings from the emulator only ([docs/GRAPHICS_BENCHMARKS.md](docs/GRAPHICS_BENCHMARKS.md)).
  The side menu gets item cards, value pills and an accent focus; the level markers at
  the wave area's edge become discs with the channel's number. phoenix's FFT view
  draws its dB grid and labels in the theme's colours instead of the stock blue. The
  trigger's marks and level lines take the theme's accent colour, the cursor lines and
  cursor marks its text colour (readable on Daylight too). phoenix's dialogs, popups,
  toasts, message boxes and file browser become cards with a title band, sunken tracks
  and the theme's text colour; the delay/offset popup a small pill. Positions, text and
  keys stay phoenix's.
* The overlay's panels follow the theme too ([docs/OWN_SCREENS.md](docs/OWN_SCREENS.md#the-overlays-panels)):
  the Bode plot, the Harmonics box, the logger's line, the ARB preview, the curve tracer
  and `dsomod overlay`. They become rounded cards with a title line, Inter text (column
  text in JetBrains Mono), a shaded plotting area and anti-aliased curves, in the
  theme's colours. Positions and values are unchanged; with `THEME=stock` they look as
  before.
* **Record bar and a compact status bar** (with the theme's cards): where the logo was,
  an overview of the record as bench scopes show one (the record, the part on the screen
  and the trigger), from the H, D, sample rate and record length phoenix shows; it
  follows zoom and position when the scope is stopped. The status bar's values sit
  closer, so all of them stay visible beside an open side menu.
* **D0–D7 in phoenix's wave area**: the USB logic analyzer's lanes drawn next to CH1/CH2
  ([docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#d0d7-in-the-scopes-wave-area)).
  **EXT sync** (experimental, emulator only): with a wire from the analyzer's PA1 to the
  scope's EXT trigger input the lanes line up with CH1/CH2 (`dsomod la lanes set sync
  ext`); nograb.so tags phoenix's frames so each capture is drawn only on its own frames
  ([docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#ext-sync-lanes-aligned-with-ch1ch2-one-wire-experimental)).
* **The dsomod menu's own screens in the theme's style**: cards, title bar, anti-aliased
  text, closer rows that scroll, ellipsis for long labels ([docs/OWN_SCREENS.md](docs/OWN_SCREENS.md)).
* Measurements without a value (`Freq=*****`) are shown as readout cards too.
* **Clock** in the compact status bar (with the theme's cards): the time of the scope's
  clock at the right end, `--:--` while it is clearly not set.
* **Network sign**: while the scope is on Wi-Fi, its own access point or a wired/USB
  network, a small sign next to the USB sign in the bottom bar (Wi-Fi arcs by signal
  strength; a green dot when there is a default route). With or without a theme.
* **Boot guard and safe mode** (anti-brick): starts that never become stable are counted;
  after 3 in a row the scope starts in safe mode (phoenix without dsomod, no dsomod
  services), after more all mods are off for a start. Hold Help (or F12 on a USB keyboard)
  while the scope starts for a boot menu (normal / safe mode); a `dsomod_safe` file on a USB
  stick also gives safe mode. `dsomod safe`, `dsomod boot`; a blocking boot script is
  stopped. See [docs/RECOVERY.md](docs/RECOVERY.md#safe-mode-and-the-boot-menu).
* **Kept kernel** (anti-brick): before `dsomod kernel flash` writes a kernel (kernel
  packages, restore package), it keeps a kernel that booted in the upper 3 MiB of the
  kernel partition, which U-Boot does not read. The scope's own kernel stays there once it
  is there. If a new kernel does not boot, the kept one boots from U-Boot's prompt on the
  internal UART. A kernel package then repairs the partition: the flasher accepts a
  damaged kernel when the kept one is valid. `dsomod kernel info` shows it. The UART step
  was not tried, because the emulator does not run U-Boot. See
  [docs/RECOVERY.md](docs/RECOVERY.md#booting-the-kept-kernel).
* **Watchdogs** (anti-brick): the phoenix watchdog now also sees a hung phoenix (its
  main thread has not worked for `HANG_SECS`, 60 s), ends it and restarts it. After 4
  failures in a row (quick deaths or hangs) it goes to safe mode at once, without
  `nograb.so` and dsomod's services, and gives up only after 2 more there. An optional
  hardware watchdog (`HWWD=1`, off by default) restarts the scope when Linux stops running
  for 16 s; it runs only after a confirmed start and is off while something installs or
  writes the flash. See [docs/RECOVERY.md](docs/RECOVERY.md#the-watchdogs).
* **Restore without FEL**: the restore package and menu item can put back the root file
  system (`rootfs`, file by file from the backup's `fs_rootfs.tar.gz`; each file is either
  the old or the new one) and the device tree partition (`dtb`, written, read back, the
  old one written back on a failure). Both only from a backup of this scope with the same
  flash layout. `DRYRUN=yes` runs every check and writes nothing. The boot loader is
  still never written (FEL only); the plan only compares it. New commands: `dsomod
  rootfs`, `dsomod dtb`, `dsomod part`. See [docs/RESTORE.md](docs/RESTORE.md).
* **USB fix package** (`dso3kb_dsomod_usbfix.upk`): the narrow version of Hantek's
  `dso3kb_usb_fix.upk`. It removes only `/dso/app/Square_cusp.tmp` (phoenix's factory-mode
  file), after saving it to the stick, and `ACTION=undo` puts it back; saved waveforms and
  settings stay. Tested in the emulator only. See
  [docs/COMMUNITY_MODS.md](docs/COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090).
* **Firewall kernel package** (`dso3kb_dsomod_kernel_fw.upk`, `make kernel-fw`; manual,
  like the network kernel's): the network kernel plus netfilter and the RTL8188EU(S)
  driver `r8188eu` with its firmware, and its own module set, which
  `/etc/init.d/S01kmodset.sh` mounts while it runs. **`FIREWALL=1`** in `dsomod_wifi.txt`
  then lets in only the services, DHCP, mDNS and ping, from `NET_ALLOW`'s addresses when
  set, and at most 6 new SSH connections a minute from one address (`dsomod-firewall`).
  Tested in the emulator only
  ([docs/kernel.md](docs/kernel.md#the-firewall-kernel), [docs/SECURITY.md](docs/SECURITY.md#the-firewall)).
* **Apps menu**: Utility → **Apps** (page 2) opens one side menu with Logic Analyzer, Bode
  Plot, Harmonics, Logger, Log Every, Quick Save and dsomod, and phoenix's Return. phoenix
  keeps running behind it, and its menu keys and page memory work as in its own
  sub-menus. A `.menu` file can add items with `menu = apps`. With a phoenix build whose
  menu functions do not match, the item is left out (the log says why). USB Devices and
  Time Sync each move one Utility page later. See
  [docs/NATIVE_UI_INTEGRATION.md](docs/NATIVE_UI_INTEGRATION.md#the-apps-spectrum-and-system-menus).
* **Network access list**: `NET_ALLOW=` in `dsomod_wifi.txt` (IPv4 addresses and
  `a.b.c.d/N` blocks, up to 32) limits who reaches the web page, SCPI over TCP and SSH;
  connections from other addresses are closed before anything is read. While a list is
  set, SSH (dropbear) runs behind `dsomod net-gate`, one `dropbear -i` per allowed
  connection. Empty means
  everyone; the scope itself is always allowed; a list with no valid entry allows only
  the scope. `dsomod net-allow`; the Info tab and `/api/status` show the list. See
  [docs/SECURITY.md](docs/SECURITY.md#who-may-connect-net_allow).
* **SCPI password** for port 5025: Utility → System → **SCPI Lock** (Off, Web Login, or Own: a
  new random password shown on the screen for 60 s), `dsomod scpi-password`. A connection
  starts locked until `:SYSTem:PASSword "pw"`; wrong passwords are slowed down and lock
  the address out for a while. An own password is kept only as a hash. The Python SDK's
  `ScpiSocket` sends it. See [docs/SECURITY.md](docs/SECURITY.md#scpi-over-tcp-password).
* **HTTPS** for the web page and its API (off by default): `dsomod web -t PORT` (`-r`
  sends `http://` browsers there), TLS 1.2 with BearSSL (MIT). The scope makes an EC P-256
  key and a self-signed certificate on first use, or uses your own; `dsomod web --cert`
  prints its SHA-256 to compare with the browser's. The Python SDK pins it
  (`fingerprint=`). SCPI over TCP and SSH are not changed. About 88 KB more in the
  `dsomod` program. See [docs/WEB_API.md](docs/WEB_API.md#https).
  * Turned on with `HTTPS=1` in `dsomod_wifi.txt` (`HTTPS_PORT`, default 443;
    `HTTPS_REDIRECT=1`). `https.crt` and `https.key` next to it install your own
    certificate, which is checked first. mDNS announces `_https._tcp`. Net Info and
    the dsomod menu's Network screen show the `https://` address, and the Network screen
    also shows the start of the fingerprint. See
    [NETWORK.md](workspace/custom_fw/docs/NETWORK.md#https-090).
* The main package ships the third-party licence texts (BearSSL, the Inter and JetBrains
  Mono fonts) in `/usr/share/dsomod/licenses/`.
* **dsomod's own mark and logo**: the mark, the wordmark, logo and splash artwork and
  favicons in `workspace/custom_fw/assets/brand`, made by `scripts/brand/mkbrand.py`;
  rules in [docs/BRAND.md](docs/BRAND.md). The web page's header shows the mark, and the
  page has a favicon.
* **The web page's Logger tab**: log the scope's measurements from the browser (0.5 to
  60 s), with a chart, per-column statistics, CSV and PNG; beside the scope's own logger.
  See [docs/WEB_ANALYZER.md](docs/WEB_ANALYZER.md#the-logger-tab).
* **Live view in the Logic tab**: capture, decode and draw again and again with the page's
  settings and trigger, with the capture rate and the dead time (scope, network,
  browser) shown. See [docs/WEB_ANALYZER.md](docs/WEB_ANALYZER.md#the-logic-tab-live-view).
* **More decoders in the Logic tab**: CAN 2.0A/B (bit stuffing, CRC-15), LIN, DMX512,
  1-Wire (ROM CRC-8), I2S/left-justified/TDM, Manchester and PWM, in the browser. See
  [docs/WEB_ANALYZER.md](docs/WEB_ANALYZER.md#the-logic-tab-more-decoders).
* **Boot splash**: early in the boot, before phoenix, dsomod draws its own picture once
  (its mark, the name, the version and a status line) in the colours of the display
  theme; phoenix draws over it when it starts. In safe mode it says so and how to leave
  it. `SPLASH=0` (`dsomod splash off`) turns it off; `dsomod splash show TEXT`. Hantek's
  U-Boot and kernel logos before it stay as they are. See [docs/SPLASH.md](docs/SPLASH.md).
* **MQTT client** (feature `MQTT`, needs the network mod): the measurements on the screen
  (`TOPIC/meas`, JSON, every 1–3600 s), the scope's state (`TOPIC/state`, retained) and
  `online`/`offline` (`TOPIC/status`, with a will) to an MQTT 3.1.1 broker. QoS 0 or 1,
  login, TLS with a CA file (BearSSL), reconnects. Optional commands on `TOPIC/cmd`: run,
  stop, single, meas, state (off by default; retained ones ignored). Utility → **MQTT**
  and **MQTT Info**; settings from `dsomod_mqtt.txt` on a USB stick or `dsomod mqtt set`.
  See [docs/MQTT.md](docs/MQTT.md).
* **Boot report**: every hook in phoenix writes whether it is on, turned off by a setting,
  or left out because phoenix or libanolis is not as expected (`stock`), with the
  reason, to `/tmp/dsomod-report.hooks`. `dsomod report` adds the SHA-256 of phoenix and
  libanolis and a check that libanolis has all the functions `nograb.so` looks up.
  Utility → **Hook Report** shows one line; dsomod menu → Tools → **Boot report** shows
  all of it. The check list and the file's format are in
  [docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#check-list-and-boot-report).
* **Power-cut-safe installs**: the main package puts Hantek's files and the mods' files in
  place with `dsomod-switch`: files that are already the same are skipped, the others are
  written next to the old ones, synced, and renamed only after a journal is on the flash.
  `S03dsomod-switch.sh` finishes a switch that a power cut interrupted. The package
  checks the free space first and stops with nothing changed. Hantek's `do_update.sh`
  and its `do_other_update` hook on the stick are no longer run. The mods' edits of
  `inittab`, `mdev.conf`, `passwd` and `shadow` are checked and synced before the
  rename. See [docs/RECOVERY.md](docs/RECOVERY.md#the-file-switch).
* **A kept device tree and a power-cut-safe restore**: `dsomod dtb flash` keeps the
  present device tree at flash 0xE00000 before it writes a new one; after a power cut
  the scope boots with it from the UART and the restore package repairs the partition.
  The restore's settings, identity, calibration and app files go in through
  `dsomod-switch`. See [docs/RECOVERY.md](docs/RECOVERY.md#booting-the-kept-device-tree).
* **One package at a time, and only on a DSO2000**: every package takes a lock first
  (waits up to 10 minutes for another one, then changes nothing), as do the recovery
  scripts and the commands that write the flash or the EEPROM (`dsomod lock`). Before
  writing, every package checks for a suniv DSO2000 with its flash layout and a DSO2C10,
  2C15, 2D10 or 2D15, and for room on the flash and the stick (`dsomod preflight`). See
  [docs/RECOVERY.md](docs/RECOVERY.md#one-package-at-a-time-and-the-board-check).
* **Overclock profiles**: dsomod menu → Overclock → **Profile** (stock, mild = CPU 552 MHz,
  strong = CPU 648 MHz; the RAM stays at stock in all three) and **Stability test (60 s)**
  (CPU results with known answers, RAM patterns read back; an error puts the stock clocks
  back). A new setting for every start gets 3 trial starts: a stability test after
  applying, then 10 minutes; a trial start that fails the test, crashes or is switched
  off sooner turns overclocking off and the menu shows why. The overclock now waits for
  the boot counter's confirmation of the start. `dsomod oc profile`, `dsomod oc test`.
  Not tested on a scope. See [the safe limits](docs/OVERCLOCKING.md#overclocking-safe-limits).
* [docs/FPGA_INTERFACE.md](docs/FPGA_INTERFACE.md): the measurement FPGA as phoenix uses it,
  from phoenix's and the drivers' code (nothing measured): bitstream loading, front panel,
  board ID, versions, the register port and register map (acquisition, trigger, front
  end, generator), defects found in phoenix's FPGA layer, and what is still unknown.
* [docs/ACQUISITION.md](docs/ACQUISITION.md): memory depth, phoenix's capture loop, and why
  this FPGA has no segmented memory in hardware.
* [docs/TRIGGER.md](docs/TRIGGER.md): phoenix's trigger types and their settings, what the
  FPGA's trigger cannot do, and dsomod's additions.
* [docs/RECOVERY.md](docs/RECOVERY.md): every known way the scope could be left
  unbootable or in a loop, and what helps in each case.
* Emulator: the FPGA model gives every memory depth, 4K to 8M points, with the right
  sample spacing (40K, 400K, 4M and 8M records checked; reads are slow in QEMU: 400K
  about 44 s, 8M about 4.4 min). The UI freeze after 400K → 4K → 40K and a record read
  came from the old model and was not seen any more. `make suniv-qemu` again.
* Emulator: the U-Boot step shows the logo stored in the flash image (NAND 0x200000) for
  the first seconds of a boot, as the scope does. `run.sh` `QEMU_BIN=` runs another QEMU
  build.
* `make test-la`: the logic analyzer's decoders, the scope's and the web page's, against
  generated test vectors for UART, I2C, SPI, CAN, LIN, DMX512, 1-Wire, I2S, TDM,
  Manchester and PWM. See
  [docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#decoder-test-vectors).
* Emulator: `suniv/golden.py` installs the current network kernel and main packages on a
  fresh copy of the stock dump through the Update menu and copies that image to every
  instance; `suniv/tools/upkrun.py` installs one package through the Update menu. See
  [docs/emulator.md](docs/emulator.md#one-current-image-for-every-instance).
* Emulator test `suniv/tests/logger_usb.py`: the measurement logger with a USB stick (rows,
  a new file when the measurements change, the stop when the stick is pulled). See
  [docs/LOGGER.md](docs/LOGGER.md#test). `native_menu.py` presses the Network item up to
  three times when the emulated panel loses a press.
* `dsomod bench`: phoenix's CPU time, memory and paint times with Display > Renderer
  Stock and dsomod, one `KEY=VALUE` line per run; the renderer is put back after.
  nograb.so writes `/tmp/dsomod-ui.stats` (phoenix's window paints with dsomod's hooks
  inside them, both renderers). See [docs/BENCHMARKS.md](docs/BENCHMARKS.md#dsomod-bench).
* Emulator tests `suniv/tests/models.py` (dsomod as DSO2C10, DSO2C15, DSO2D10 and DSO2D15
  in turn) and `suniv/tests/all_on.py` (phoenix's own menus, knobs and Run/Stop with every
  feature on at once). See [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md#features-by-model).
* `dsomod cal` and Utility → **Cal Info**: phoenix's channel calibration, read only. When
  `/cache/cali.dat` was stored, its flags, whether phoenix applies its gains, whether it is
  still the shipped default, whether `gnd.dat` is there when it is needed, and whether the
  EEPROM's factory gains equal the file's. Prints no calibration values. `make test-cal`
  runs it on made-up files. See [docs/CALIBRATION.md](docs/CALIBRATION.md#dsomod-cal).
* `dsomod cal check CH REF [sine]`: a channel against a reference the user connects (a DC
  level, a sine's peak-to-peak, or 0 V for the offsets), at every V/div step it fits on:
  the error at each step, a CSV on the stick, the settings put back after. Writes no
  calibration data. Emulator test `suniv/tests/cal_check.py`. See
  [docs/CALIBRATION.md](docs/CALIBRATION.md#dsomod-cal-check).

### Changed

* The rounded cards, badges and pills (`pdraw.c`) compute coverage only near their
  corners and fill the rest as spans: the same pixels, 2.9 times faster on a PC and
  4.2 times in `qemu-arm` with an ARM926 CPU. `make test-gfx` compares them with the old
  per-pixel versions on 200,000 random boxes. See
  [docs/GRAPHICS_BENCHMARKS.md](docs/GRAPHICS_BENCHMARKS.md#rounded-boxes).

* On a DSO2C10 or DSO2C15 the Bode plot, the curve tracer and an Arb slot write (menu,
  console, web page) are refused at once: "the DSO2C10 has no signal generator (D models
  only)". Before, nothing checked the model there. See
  [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md#features-by-model).

### Fixed

* Emulator: `suniv/golden.py` made images that ran as the dump's DSO2C10, so the generator
  features had no generator there. It now sets DSO2D15, as `suniv/README.md` describes.
* A power cut that left phoenix's start script cut short could keep phoenix from
  starting: the start check took any script that still named phoenix. It now wants the
  line that starts phoenix and a script that parses, and puts the stock one back
  otherwise.
* A restore whose USB stick was pulled could skip the calibration as "not in the backup"
  and report success. It now stops, and none of the files are changed.
* The full backup reported "Done" after a failed write. It now reads every file back and
  says "the backup is NOT complete", with what is missing.
* The SCPI socket inside phoenix answered any local program; it now serves root only, so
  a plugin cannot get past the SCPI password through it.
* Uninstalling dsomod syncs before it replaces phoenix's start script and keeps a checked
  copy, so a power cut cannot leave it empty.
* Menu items show a setting changed elsewhere (console, web page, a job that ended)
  within about a second while they are on screen, with the scope running or stopped.
* `dsomod toast` posts its message again (it exited with status 2).
* With a theme, a long toast wrapped in a box sized for one line: libanolis measured the
  text with phoenix's font, not the one it is drawn in.
* dsomod's lines in the kernel log (`dmesg`: overclock, generator calibration, EEPROM
  writes, the logic analyzer, plugins, the back USB port) were never written: the write
  failed on `/dev/kmsg` without an error. They are written now.
* A record read that was cut short (a reader stopped, a web client that went away) left
  phoenix half way through the record, and every later read could fail with "answer at
  position 0" until phoenix was restarted. Readers now skip the rest of such a record.
* Acquire → Segments could wait for ever for a record. phoenix answers a sweep change
  over SCPI before it applies it, and applying it undid the Single pressed right after;
  Segments now waits until the Normal sweep reads back. phoenix also drops a Single press
  now and then (seen after `:RUNning ON` over SCPI); a press that phoenix does not take
  within 2.5 s is made again (Trigger → Qualify does the same).
* The OOM killer could end `dsomod watch`, leaving the scope without its watchdog.
  `dsomod watch` now runs with `oom_score_adj` −900; phoenix and everything it starts
  keep 0.
* dsomod's toasts (menu command output, `dsomod toast`, the watchdog, Quick Save) were
  gone after a second, too soon to read an address: libanolis closes a toast after 1 s.
  They now stay 2 s plus 40 ms a character, 2.5 to 5 s; phoenix's own keep their second.
* Display > Renderer changed the status bar's layout only at the next phoenix restart:
  the wide bar stayed after Stock → dsomod, the compact one (with phoenix's logo cut)
  after dsomod → Stock. Its ten items now move at once. After a renderer change the
  screen could also keep the other look's status bar background or logo until something
  repainted it: libanolis copies only the changed part of its picture to the LCD, and the
  whole-screen repaint dsomod asked for could be lost. It is asked for again until a
  fresh picture has been copied whole.
* Emulator: the FPGA model read the trigger source from 2 bits instead of 3, so source
  codes 4 to 6 acted as CH1, CH2 or EXT. They now give no trigger, as codes above EXT
  did before.

## 0.8.0 (never released on its own; in 0.10.0)

Phase 6 of the [roadmap](docs/ROADMAP.md): the web analyzer. Tested in the suniv emulator
only, not yet on a real scope.

### Added

* **`GET /api/wave`**: the record in phoenix's memory in one binary answer ("DSOW": a
  64-byte header with the record length, window, sample rate, time base, V/div and
  offsets, then int8 samples per channel). Whole, a window (`a`, `b`), or a min/max
  overview of `pts` points when the window is longer than `max`; `fmt=raw` gives phoenix's
  own Quick Fetch file. Reads are at least 0.5 s apart. See
  [docs/WEB_API.md](docs/WEB_API.md).
* **The Analyzer tab** of the web page: a waveform view that zooms to single samples (a
  zoomed overview is read again as samples), values and cursors, an FFT with five windows,
  averaging, max hold, a log axis, a peak table and a waterfall, four virtual channels
  (expressions of CH1 and CH2 with d/dt, integrals, moving averages and filters), CSV,
  `.bin` and PNG export, a one-file HTML report, and a read every 2, 5 or 10 s. See
  [docs/WEB_ANALYZER.md](docs/WEB_ANALYZER.md).
* **The Arb tab** (D models): a waveform editor for the generator's ARB1–ARB4. Draw with the
  mouse; start from a slot, a built-in shape, a formula (made on the scope), a CSV or
  `.arb` file, or the samples between the Analyzer's cursors (with the generator's
  frequency, amplitude and offset to match); normalize, invert, reverse, smooth, remove
  DC, shift, scale, undo; harmonics and THD of the wave; export CSV or `.arb`; write to a
  slot. **`/api/arb`** reads the slots, makes shapes and formulas, and writes a slot. See
  [docs/AWG.md](docs/AWG.md#web-editor).
* **The Logic tab**: the USB logic analyzer from the web page. Capture with a trigger
  per channel (edges and levels, all of them must hold), stop a capture that waits for
  its trigger, zoom, cursors, edge counts; UART, I2C and SPI (MOSI and MISO) decoded in
  the browser, with a table that zooms to each item; `.sr` (PulseView), `.vcd` and `.bin`
  export. **`/api/la`** lists the analyzers and takes a capture, sent run-length coded
  ("DSOL"). See [docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#web-page).
* **A Python SDK**, `workspace/sdk/python/dsomod_web.py` (standard library only): records,
  screenshots as PNG, SCPI, measurements, keys, the Arb slots, logic analyzer captures; a
  command line tool and three examples. See [workspace/sdk/python/README.md](workspace/sdk/python/README.md).
* `make test-web`: unit tests of the web page's pure functions (node).

### Changed

* Every reader of the record (Quick Save, Math → Harmonics, the Bode plot, CH1 to Arb, the
  web) holds `/tmp/dsomod-wave.lock` while it reads: phoenix keeps one read position, and
  two readers at once would mix their parts.
* Bytes 31–38 of the record's header are the time base in picoseconds as one 64-bit
  number (10 ms/div does not fit in 32 bits). `dsomod_wave.py` and
  [docs/QUICK_FETCH.md](docs/QUICK_FETCH.md) are corrected.
* A console or web write of an Arb slot starts the menu's job afterwards if a menu
  request came in meanwhile; before, that request waited for the next one.
* The overlay shows one `?` for each character outside ASCII, not one per byte.
* The web server takes requests of up to 16 KB (was 8 KB).

## 0.7.0 (never released on its own; in 0.10.0)

Phase 5 of the [roadmap](docs/ROADMAP.md): more instruments. Tested in the suniv emulator
only, not yet on a real scope.

### Added

* **Overlay**: dsomod can draw text boxes and graphs into phoenix's wave area, under
  phoenix's menus (`nograb.so` hooks `anolis_wave_plot_foregroud`). It stays off if
  libanolis is not the expected one. `dsomod overlay text|clear|show|selftest` for scripts.
  See [docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#the-overlay-povlc).
* **Measure → Logger** and **Log Every** (second page of the Measure menu): the
  measurements on the screen, a CSV row every 1–60 s, to `dsomod_log_NNN.csv` on the USB
  stick. Rows only while the scope runs (one more when it stops); a new file when the
  measurements change; the overlay shows the file and the rows; a pulled stick ends the
  logger at once so that phoenix can unmount it. `dsomod logger` from a console. See
  [docs/LOGGER.md](docs/LOGGER.md).
* **Wave Gen → Bode Plot** and **Bode Range** (D models): sweeps the signal generator
  (100 Hz–100 kHz, 10 Hz–10 kHz, 1 kHz–1 MHz or 10 Hz–1 MHz, 10 points per decade) and
  plots the gain and phase of CH2 against CH1 in the wave area. Each point sets its own
  time base and V/div, and is measured with a DFT at the generator's frequency. Every
  setting the sweep changes is put back at the end, also after Off. The points go to
  `dsomod_bode_NNN.csv` on the USB stick. `dsomod bode` from a console. See
  [docs/BODE.md](docs/BODE.md).
* **Math → Harmonics** (page 2 of the Math menu, page 3 with the FFT operator): THD,
  THD+N and the harmonics 2–10 of CH1 or CH2 in dBc, with the fundamental's frequency and
  RMS voltage, live in a box at the top left of the wave area, every 2 s. Harmonics within
  6 dB of the noise floor are shown as `<` the floor. It warns about clipping, too few
  periods, harmonics above half the sample rate, and records over 40K points (not read).
  `dsomod harmonics` from a console. See [docs/HARMONICS.md](docs/HARMONICS.md).
* **Arbitrary waveforms** (D models): Wave Gen → **Arb Slot**, **Arb Shape**, **CH1 to
  Arb** and **USB to Arb** (page 3) fill the generator's ARB1–ARB4 slots from the scope:
  12 shapes (Sinc, Gauss, Lorentz, Exp Fall, Half Rect, Full Rect, Trapezoid, Stairs,
  Damped, Cardiac, AM, Sine+H3), one period of CH1 (the generator's frequency, amplitude
  and offset follow it), or `arbN.csv` from the USB stick. A preview of the slot is shown
  in the wave area. `dsomod arb` from a console also takes a formula, a CSV file, CH2 or
  several periods, and exports a slot as CSV or as phoenix's `.arb` file. See
  [docs/AWG.md](docs/AWG.md).
* The emulator can put an RC low-pass between the generator and CH2 (`DUT_FC=<Hz>`). Its
  FPGA model now follows the generator's frequency, amplitude and on/off registers, and
  plays the generator's wave table when it is not a sine (on CH1, and through the RC on
  CH2).

### Changed

* The Bode plot and Harmonics share one record reader (`wave_record` in `wave.c`) and the
  frequency estimate (`dsp.c`). The Bode plot measures the same as before (checked
  against the emulator's RC low-pass).

* `#MEAS` (`nograb.so`'s fast measurement command) ends its answer with the list of
  measurements on the screen. The web page ignores the extra bytes.
* `nograb.so`'s SCPI passes binary blocks (`#<d><len>...`) to phoenix, up to 16 KiB a
  command. A `:DDS:ARB:DAC16:BIN` block is checked first: phoenix copies it into an
  8192-byte buffer without checking its length, so a longer or malformed one is refused.
  `#CAPS` tells which of these the running `nograb.so` can do.
* After a menu command, the other choice items of the same menu show their state file
  again. A choice item may have up to 16 choices (was 8).

## 0.6.0 (never released on its own; in 0.10.0)

Phase 4 of the [roadmap](docs/ROADMAP.md): the logic analyzer. Tested in the suniv
emulator with a virtual analyzer, and with a real "Saleae Logic" clone on a PC and passed
through to the emulator; not yet on a real scope.

### Added

* **Decode → Logic Analyzer**: 8 digital channels, D0–D7, from a USB logic analyzer with
  the Cypress FX2 on the front port ("Saleae Logic" and USBee AX clones, bare FX2 boards).
  The item is on the last page of every decode type's menu. It opens a screen of its own
  (phoenix stops while it is open): 20 kHz – 24 MHz, up to 20M samples, a trigger on a
  rising or falling edge with pre-trigger, zoom with T/DIV, move with LEVEL, capture with
  RUN/STOP or SINGLE. See [docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md).
* **UART, I2C and SPI decoding** of the captures, drawn under their channel.
* **Save to USB**: `dsomod_la_NNN.sr` on the stick, a sigrok session for PulseView.
* `dsomod la` from a console or SSH: list analyzers, `capture` (triggers with several
  conditions, `.sr`, `.vcd`, `.csv`, raw, stdout), `decode`, `screen`.
* The analyzers need no firmware of their own: dsomod loads sigrok's **fx2lafw** 0.1.7
  (GPL; source included under `workspace/custom_fw/firmware/fx2lafw/`) each time one is
  plugged in. A sample rate the scope cannot keep up with ends the capture with a message;
  a capture never has silent gaps.
* `dsomod la` also builds for a Linux PC (`-DSHARE_DIR=` for the firmware path), to try an
  analyzer there.
* Emulator: a virtual FX2 analyzer (`FX2LA=1` or `realtime`) with a known test pattern,
  `emu/suniv/tools/fx2la_check.py` to check captures against it, and `sunivctl.py pull` to
  copy files out of the guest.

## 0.5.0 (never released on its own; in 0.10.0)

Phase 3 of the [roadmap](docs/ROADMAP.md): USB and networking. Tested in the suniv
emulator only, not on a real scope yet. The network kernel did not change.

### Added

* **Time from NTP.** `NTP=1` in `dsomod_wifi.txt`: the clock is set soon after the
  connection comes up, then every 6 hours. `TIMEZONE` takes an offset (`+03:00`) or a POSIX
  TZ string with summer time (`CET-1CEST,M3.5.0,M10.5.0/3`); `NTP_SERVER` another server.
  Answers that do not match the request, from an unsynchronised server, or with a
  kiss-of-death code are refused. `dsomod ntp` does the same from a console.
* **Utility → Time Sync**: asks the NTP server now; a second message gives the result.
* **mDNS**: the scope answers to `<hostname>.local` and announces its web page, SSH and
  SCPI port (DNS-SD), using its own `avahi-daemon`. `MDNS=0` turns it off. Hantek's
  service files for SSH and SFTP (there is no SFTP server) are set aside while 70-network
  is installed.
* **USB keyboard and mouse** on the front port work the front panel, in phoenix and in
  the dsomod menu: F1–F5 the side keys, letters for the menus, arrows and the wheel for
  the knobs, Esc held 3 s opens the dsomod menu. `/etc/dsomod/usbkeys.conf` changes keys;
  `USB_KEYS=0` turns it off. See [docs/USB_INPUT.md](docs/USB_INPUT.md).
* **Network over the back USB port** (`USB_NET=ecm` or `rndis`, `USB_NET_IP`): the PC
  gets a network adapter next to USBTMC, and an address from the scope. Not tested with
  a PC. It cannot run together with the USB serial console (the USB controller has too
  few endpoints for both), so turning one on turns the other off.
* dsomod menu → Tools → **Back USB port** replaces *USB serial console*: USBTMC with the
  serial console, with network (ECM or RNDIS), or alone. `dsomod usbport` does the same
  from a console. `USB_NET=ecm|rndis` in `dsomod_wifi.txt` turns the console off by
  itself; a file without a `USB_NET` line keeps the setting.
* **More WiFi drivers**: `rtl8xxxu` (RTL8188CUS, RTL8192CU/EU, RTL8723AU/BU) and
  `mt7601u` (MT7601U), with their firmware from linux-firmware. They load, but no such
  dongle has been tried. RTL8188EUS (TL-WN722N v2/v3, TL-WN725N) still does not work.
* Emulator: QEMU is built with USB keyboard and mouse support;
  `emu/suniv/tools/usbinput.py` and `emu/suniv/tools/mdns.py`.

### Fixed

* Turning the USB serial console **off** in the dsomod menu now really keeps it out of
  the USB gadget. Before, only the login prompt was removed: the scope's `rcS` runs
  `S30_usb_serial.sh` whether or not it is executable.
* A USB serial console that was turned off stays off when the dsomod package is installed
  again. Before, the package put back its files and the console was on again.

## 0.4.0 (never released on its own; in 0.10.0)

The rest of phase 2: restore and the generator calibration. Tested in the suniv emulator
only, not on a real scope yet.

### Added

* **`dso3kb_dsomod_restore.upk`**: puts parts of a full backup back: `settings`
  (`/data`, `anolis.conf`), `identity` (`system.inf`, `board.data`), `calibration`
  (`cali.dat`, `gnd.dat`, `dds_calbration.dat`), `eeprom`, `app` (`/dso`) and `kernel`. The first run only checks and writes a plan
  (`dsomod_restore.txt`, `dsomod_restore_plan.txt` on the stick). It restores what you
  then list, all or nothing, after saving the present state to
  `dsomod_backup/<serial>_<date>_prerestore/`. Identity, calibration and EEPROM data are
  taken only from a backup of the same scope, with correct checksums. The scope is
  recognised by the serial number in `system.inf` or in the EEPROM, so this also works
  after a FEL recovery has reset `/cache`. See
  [docs/RESTORE.md](docs/RESTORE.md).
* dsomod menu → Tools → **Restore from USB backup**: the same, with the plan on the screen
  and a confirmation.
* **`dso3kb_dsomod_gencal.upk`**: signal generator calibration for DSO2D models, step by
  step through `dsomod_gencal.txt`: reset to neutral values, measure, compute, write.
  Saves the present values first. The method is DavidAlfa's. See
  [docs/GENCAL.md](docs/GENCAL.md).
* **Utility → Gen Cal**: shows the generator's coefficients and whether the file and the
  EEPROM agree.
* `dsomod gencal [show|short|compute|set|reset]`.
* `dsomod eeprom-write FILE [--check]`: writes an EEPROM image back, only if its serial
  number is the scope's own; only the changed bytes, then reads the chip back.

## 0.3.0 (never released on its own; in 0.10.0)

Phase 2 of the [roadmap](docs/ROADMAP.md): stability, recovery and security. Tested in
the suniv emulator only, not on a real scope yet.

### Added

* **Phoenix watchdog** in `dsomod watch`. If phoenix (the scope application) disappears
  and was not stopped on purpose, it is started again after 10 s, and a message on the
  screen says so. If it dies again within 60 s twice in a row, it is started in safe
  mode, with dsomod's hooks off except the keypad fix. After two more quick deaths the
  watchdog gives up until the next boot. Every restart is logged in
  `/etc/dsomod/watchdog.log`. Settings: `WATCHDOG=0` (off), `WATCHDOG_DELAY=10`. "On
  purpose" means stopped by dsomod (`dsomod phoenix-stop`, the dsomod menu, the web
  page), by an update package (stock or community), or by Hantek's screen test.
* **Messages on phoenix's screen from any program**: `dsomod toast 'TEXT'`, or write
  `/tmp/dsomod-toast`. `nograb.so` shows it as phoenix's own message.
* **Quick Fetch**: Save/Recall → **Quick Save** writes the whole waveform record to the
  USB stick as `dsomod_wave_NNN.bin`. `dsomod wave` does the same from a console or over
  SSH (`ssh admin@SCOPE dsomod wave - > rec.bin`). `workspace/tools/dsomod_wave.py`
  turns the file into CSV (time, volts per channel). See
  [docs/QUICK_FETCH.md](docs/QUICK_FETCH.md).
* **Utility → Flash Health** (`dsomod native flash`, `-v` per partition): NAND bad
  blocks, ECC errors and corrected bits since boot, UBI erase counts.
* `dsomod native usb` also counts USB errors in the kernel log (enumeration failures,
  over-current, transfer errors).
* `dsomod password [NEW|-]`: state of the login, or set a new password for the web page
  and SSH user `admin`.
* `dsomod phoenix-stop`, `dsomod phoenix-start`, `dsomod watchdog` (settings and log).
* [docs/SECURITY.md](docs/SECURITY.md): what protects the network services, item by
  item.

### Changed

* **The default password `admin` is no longer a working login.** While it is in use, the
  web page only offers a "set a new password" form, and every other request gets 403.
  SSH accepts no password for `admin` until a new one is set (keys still work). Set it on
  the web page, with `WEB_PASSWORD=` in `dsomod_wifi.txt`, or with `dsomod password`.
* Passwords need 6 to 63 printable ASCII characters and must not be `admin` (was: 4 or
  more characters). A `dsomod_wifi.txt` with a shorter `WEB_PASSWORD=` is now refused
  with a message in `dsomod_wifi.txt.failed`.
* The web server reads the password file again when it changes, so a new password
  applies without a restart.
* The Info tab of the web page can change the password.
* Every dsomod installer and update script now tells the watchdog that phoenix is
  stopped on purpose.

### Fixed

* Web login failed for every password whose length is a multiple of 3. The decoder read
  past the end of the `Authorization` value when it had no `=` padding.

## 0.2.0 (never released on its own; in 0.10.0)

New features live in the scope's own menus from now on; see
[docs/NATIVE_UI_INTEGRATION.md](docs/NATIVE_UI_INTEGRATION.md). Everything here is
tested in the suniv emulator only, not on a real scope yet.

### Added

* **dsomod items in phoenix's side menus.** Any mod can add buttons and choice items to
  phoenix's menus with a small `menu.d` file. `nograb.so` adds them to a copy of the menu
  file while phoenix builds the menu, and runs their command when pressed. The command's
  output is shown as phoenix's own toast message. Only exported libanolis functions are
  used. Anything unexpected leaves the menu stock.
* Utility menu, page 2: **dsomod** (opens the dsomod menu) and **USB Devices**.
* Utility menu, page 3 (with 70-network): **Network** Off/On and **Net Info**.
* `dsomod native open-menu | usb | net-info | network 0|1`: the commands behind these
  items. They also work from a console.
* `dsomod phoenix-restart`.
* Settings in `/etc/dsomod/dsomod.conf`: `NATIVE_MENU=0` (all items off),
  `NATIVE_MENU_DEBUG=1` (log to `/tmp/dsomod-menuext/log`), `FEATURE_<NAME>=1`.
* Emulator regression test `emu/suniv/tests/native_menu.py`.
* `make release`: `out/SHA256SUMS` and `out/compatibility.json` for the packages.
* Documentation:
  * [NATIVE_UI_INTEGRATION](docs/NATIVE_UI_INTEGRATION.md),
    [PHOENIX_HOOKS](docs/PHOENIX_HOOKS.md);
  * [IMPLEMENTATION_STATUS](docs/IMPLEMENTATION_STATUS.md), [ROADMAP](docs/ROADMAP.md);
  * [COMPATIBILITY](docs/COMPATIBILITY.md), [COMMUNITY_MODS](docs/COMMUNITY_MODS.md),
    [KNOWN_ISSUES](docs/KNOWN_ISSUES.md), [BENCHMARKS](docs/BENCHMARKS.md).

### Unchanged

* The kernel packages are the same as in 0.1.0. No new kernel needs to be flashed. This
  is still true in 0.3.0.

## 0.1.0 (2026-12-07, pre-release)

First release:

* main package with phoenix 20250418 and the mods;
* full backup and uninstall packages;
* network kernel and stock kernel packages.

Features:

* dsomod menu: overclock with failsafe, tools, display colors, network, system info;
* WiFi (TL-WN722N v1 tested on a real DSO2D15), USB Ethernet, SSH;
* web page with live screen and keys;
* SCPI over the network;
* DavidAlfa's community mods;
* the suniv QEMU emulator.
