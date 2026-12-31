# Problems reported with the stock firmware

Reviewers and owners have reported many problems with Hantek's own software for the DSO2000
scopes. This page lists them, checks each one against phoenix 20250418 (the version dsomod
installs), and says what dsomod does or could do about it. Problems in dsomod itself are in
[KNOWN_ISSUES.md](KNOWN_ISSUES.md).

Most reports are from 2021 and 2022, on much older software. "20250418" below means what
phoenix 20250418's code shows, or what it did in the emulator. The emulator runs phoenix's
real code, so a menu or logic fault shows there, but its FPGA, ADC, generator and timing are
models: an emulator result is not a hardware result.

## Sources

Read on 2026-12-11.

* **Kerry Wong's review of a DSO2D10** (video, 2021), through a written summary on
  dianyuan.com: [Feiduo Academy, "Actual measurement with a 100 MHz oscilloscope: amplitude
  drops by half at 200 MHz"](https://www.dianyuan.com/eestar/article-13546.html) (Chinese,
  read as an English translation). Marked *review* below.
* **EEVblog forum** threads, marked *forum* with the year:
  [Hantek DSO2000 master thread](https://www.eevblog.com/forum/testgear/hantek-dso2x1x-models-master-thread/),
  [New Hantek DSO2X1X models?](https://www.eevblog.com/forum/testgear/new-hantek-dso2x1x-models/),
  [firmware updates and best use practices](https://www.eevblog.com/forum/testgear/hantek-dso2x1x-firmware-updates-and-best-use-practices/),
  [Does anyone have a Hantek DSO2D15?](https://www.eevblog.com/forum/testgear/does-anyone-have-a-hantek-dso2d15/),
  [Hacking the DSO2X1X](https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/),
  [My experience review: Hantek DSO2D10](https://eevblog.com/forum/testgear/my-experience-review-hantek-dso2d10),
  [Is my Hantek DSO2C10 bad/inaccurate?](https://eevblog.com/forum/testgear/is-my-hantek-dso2c10-badinaccurate).
  Not every page of the long threads was read. Single reports that nobody confirmed are
  marked *one report*.

The DSO2C10, 2C15, 2D10 and 2D15 run the same software; the D models add the generator.

## Summary

| Area | Problem | 20250418 | dsomod |
|---|---|---|---|
| Trigger | the level moves with the V/div | the knob keeps the level in volts while it fits on the screen, and a level held at the edge loses its value; `:CHANnel<n>:SCALe` keeps its place on the screen (emulator) | Trigger → On V/div → Keep Volts brings a held level back (emulator) |
| Trigger | poor locking at small V/div, a setup made by hand does not lock | the band is 0.6 to 1 division there, and after a V/div change it can stay that of the old step (code, emulator) | Trigger → On V/div → Fix Band, the default; Sensitivity → High; Auto Level (emulator) |
| Trigger | the trace jitters sideways | yes, most at 50 ns/div and with Average (real scope) | the trigger is placed between the samples ([TRIGGER.md](TRIGGER.md#between-the-samples-dsomod)); the rest is the scope's clock |
| Trigger | after Auto with two signals the slower one does not stand still | yes (code, real scope): the first channel becomes the source | the slowest signal is the source ([TRIGGER.md](TRIGGER.md#auto-with-two-signals-dsomod)) |
| Acquire | Average at fast time bases shakes more than Normal and flattens fast edges | yes (real scope) | each record is placed before it is averaged ([TRIGGER.md](TRIGGER.md#between-the-samples-dsomod)) |
| Measure | measurements show `*****` after `:MEASure:ADISplay OFF` or `ON` | yes (real scope) | the items on the screen are worked out again ([below](#a-measurement-shows--over-scpi)) |
| Measure | all measurements are gone | a second press of the Measure key switches them off without a word (code, real scope) | the same, with a message |
| Measure | the frequency counter of the channel that is not the trigger's source shows 0 or too little | yes (real scope) | its level follows its wave ([below](#the-frequency-counter-of-the-other-channel)) |
| Measure | VTOP, VBASE, VAMP, VMID, RISE and FALL are wrong for a wave with overshoot; OVERSHOOT jumps; FOV and FPRE are swapped | yes (code, real scope) | taken from where the wave rests ([MEASUREMENTS.md](MEASUREMENTS.md#top-base-overshoot)) |
| Measure | values from the FPGA are wrong now and then: 808 for 1000 | yes (real scope) | each register read is sent in two parts ([below](#wrong-values-from-the-fpga)) |
| Measure | RISE and FALL have no value for a wave below 1.8 divisions | yes (code, real scope) | from 0.64 divisions on ([MEASUREMENTS.md](MEASUREMENTS.md#frequency-period-widths-duty-rise-and-fall)) |
| Measure | the delays between the channels jump by a period; FRF and FFR of one channel are the other's | yes (code, real scope) | the nearest edge, each channel for itself ([MEASUREMENTS.md](MEASUREMENTS.md#delays-between-the-channels)) |
| Measure | the DVM's frequency below 2 kHz moves by 1 % | yes (code, real scope): one single period | the mean of two seconds ([MEASUREMENTS.md](MEASUREMENTS.md#the-dvms-frequency)) |
| Display | values jump sideways when their digits change | yes: zeros at the end are dropped, and zero has another unit (code) | fixed places ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md#values-that-stay-in-their-place)) |
| Trigger | a level set over SCPI far outside the screen triggers inside the signal | yes (code, real scope): the register has 8 bits and the value comes round | it stops at the register's end ([TRIGGER.md](TRIGGER.md#sensitivity)) |
| Measure | after Auto the second channel's frequency is not on the screen | yes (real scope): Auto leaves the boxes alone | a FREQ box for a channel that has none ([MEASUREMENTS.md](MEASUREMENTS.md#auto-and-the-boxes)) |
| Measure | `ITEM?` with an unknown name answers the frequency | yes (code, real scope) | answers 0 |
| Generator | the box in the status bar keeps the old frequency and voltage after a change over SCPI | yes (code, real scope): the change asks for a repaint under a wrong number | the box is painted after every change |
| Trigger | the level in the status bar keeps its old value after a change over SCPI | yes (real scope) | painted after every change; in Hantek's own look only since 0.22.0 |
| Trigger | false edges on slow signals at 100 mV/div and from 500 mV/div up | yes (real scope, 100 mV/div): the band is half of the other ranges' | the wider band when the signal is large enough ([TRIGGER.md](TRIGGER.md#sensitivity)) |
| Decode | the memory depth drops to 4K | yes (emulator) | research: decode the whole record |
| Generator | uploaded waveforms are lost at power-off | kept in files (emulator) | `Arb Slot` menu, web Arb editor |
| Files | the file browser reaches the whole system | no (code) | — |
| Measure | freeze with both channels off | no (emulator) | — |
| Measure | a wrong frequency without a word at slow time bases, with a long record, and for fast signals | yes (code, emulator) | right values and a note ([MEASUREMENTS.md](MEASUREMENTS.md)) |
| Keys | a key does nothing, most often a few seconds after the last one | phoenix loses a press that ends while its screen stands still, and 3 s after each key it stands still to save all its settings (code, emulator) | fixed: no key is lost, only changed settings are saved ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc)) |
| Knobs | the wave freezes while a position knob turns (*forum*, DavidAlfa 2026) | yes (code, emulator): no capture until the knob has rested for 0.2 s | captures go on ([PERFORMANCE.md](PERFORMANCE.md#a-position-knob-no-longer-stops-the-capture)) |
| Roll, Scan | everything is thrown away when a channel is moved (*forum*, DavidAlfa 2026) | yes (code, emulator) | the samples stay and move along ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#roll-and-scan-keep-their-samples-pkeepc)) |
| Scan | a black gap runs in front of the trace (*forum*, DavidAlfa 2026) | yes (code, emulator): 21 pixels | 3 pixels |
| Roll | the picture stutters (*forum*, DavidAlfa 2026) | not seen with dsomod's own drawing: a new picture every 18 ms, 4 to 5 pixels further each (emulator) | nothing to do |
| Sound | a beep when a USB stick is plugged in (*forum*, DavidAlfa 2026) | yes (code, emulator), also with Utility → Sound off | follows the Sound setting, and can be off alone (`pbeep.c`) |
| Display | persistence is gone at Stop (*forum*, DavidAlfa 2026) | yes (code, emulator) | it stays ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#persistence-at-stop)) |
| Knobs | lockups when knobs turn fast | not in the emulator | *scope* test |

The sections below have the details and the rest of the reports.

## Trigger

### The level moves when the V/div changes

*review* (2021): every V/div change dropped the trigger level to the bottom of the screen,
and the trace became unstable. *forum* (2022, a DSO2D15 with FPGA 3202, probe and channel
at 10X): the level fell when the V/div changed. Hantek answered the owner that this is the
design: the level value follows the V/div step, and the level marker stays within the
screen. A later update from Hantek fixed it for that owner; its version was not named.

**20250418 (emulator, 2026-12-11):** CH1 offset 0, level set to 20 mV at 20 mV/div (one
division above the middle). Then the V/div was changed with `:CHANnel1:SCALe` to 50 mV,
10 mV, 500 mV and back to 20 mV, without touching the level:

| V/div | `:TRIGger:EDGe:LEVel?` | W 0x13 / 0x14 (CH1's level codes) |
|---|---|---|
| 20 mV | 20 mV | `0x998a` / `0xa899` |
| 50 mV | 50 mV | the same |
| 10 mV | 10 mV | the same |
| 500 mV | 500 mV | the same |
| 20 mV | 20 mV | the same |

The level no longer drops to the bottom. Over SCPI it keeps its place on the screen (the
same codes, one division up), so its value in volts changes with every step, and phoenix
does not write the band again ([TRIGGER.md](TRIGGER.md#the-hysteresis)).

With the V/div knob it is different: phoenix keeps the level's value in volts while it
fits on the screen (±4 divisions). Three steps from 20 mV/div to 2 mV/div held it at the
top of the screen, 8 mV; three steps back left it at 8 mV, not 20 mV. Its band stayed
that of 5 mV/div, the last step at which its code changed
([TRIGGER.md](TRIGGER.md#the-level-when-the-vdiv-changes)).

What follows (inferred): after `:CHANnel<n>:SCALe`, or after the knob held the level at
the edge of the screen, the level can end up outside the signal. It then does not
trigger, Auto sweep free-runs, and the trace wanders until the level is moved or Auto Set
puts it in the middle. That fits the owner's report in roadmap goal 2.7.

**dsomod:** Trigger → On V/div → **Keep Volts** remembers the level asked for while only
the V/div knob turns, so a level held at the edge of the screen comes back
([TRIGGER.md](TRIGGER.md#on-vdiv-dsomod)). Emulator only.

### Poor locking at small V/div

*forum* (2022, several owners): the trigger works badly below 50 mV/div (1X) or 500 mV/div
(10X); spikes and noise at low V/div. One suggestion was to set the level a little away
from the bottom limit that Auto Set had left.

**20250418 (code):** the band around the level is 25 codes (one division) at 2 mV/div and
15 codes (0.6 division) from 5 to 50 mV/div. It is set when the level is written, from the
V/div of that moment. A signal smaller than the band never triggers in the emulator's model
([TRIGGER.md](TRIGGER.md#the-hysteresis)). A V/div change does not always write it again:
in the emulator, a sine of 100 mV peak-to-peak with the level in its middle locked at
20 mV/div, and after the V/div knob went to 100 mV/div it no longer triggered (`NOTRIG`
4 of 4): the band was still 15 codes, the sine swings 12.5 each side.

**dsomod:** Trigger → On V/div → **Fix Band** (the default) writes the band for the new
step after every V/div change; the same test then triggered 4 of 4
([TRIGGER.md](TRIGGER.md#on-vdiv-dsomod)). Trigger → **Sensitivity** → High halves the
band: 20 mV peak-to-peak at 20 mV/div then triggers, which it does not with phoenix's band
([TRIGGER.md](TRIGGER.md#sensitivity)). Trigger → **Auto Level** puts a level that misses the
signal in its middle ([TRIGGER.md](TRIGGER.md#auto-level)). Emulator only. A test that needs no dsomod is in
[TRIGGER.md](TRIGGER.md#a-test-on-the-real-scope).

### The trace jitters sideways

*review*: the jitter of the trace on screen comes from the scope, not from the generator
that fed it.

**20250418 (code, and measured on a DSO2D15 on 2026-12-17):** the FPGA starts a record at a whole
sample. phoenix moves the picture by the missing part when it draws points between the samples,
but that does not work at 50 ns/div (0.42 to 0.59 ns rms left, a sample is 2 ns), and with Average it
makes things worse than in Normal (0.40 to 0.50 ns against 0.10 to 0.13 at 10 ns/div)
([TRIGGER.md](TRIGGER.md#horizontal-jitter)).

**dsomod:** every record is placed by where the signal crosses the level between two samples,
also before it is averaged: 0.01 ns at the trigger for a 50 MHz signal at 10 and 50 ns/div, with and without Average
([TRIGGER.md](TRIGGER.md#between-the-samples-dsomod)). The review is right about the rest: the
scope's own sampling clock moves by ±0.26 ns at about 1.48 MHz, which no firmware can remove
([TRIGGER.md](TRIGGER.md#what-is-left-the-scopes-clock)).

### Other trigger reports

| Report | 20250418 | dsomod |
|---|---|---|
| *forum* (2022): software 20201118 triggers well before the level | not checked; only that version was named | — |
| *forum*: the EXT input takes 3.3 V logic levels only | hardware (*one report*) | — |
| *review*: an AM signal's envelope is not steady on screen | expected when triggering on a modulated signal | — |

## Time base, zoom and display

| Report | 20250418 | dsomod |
|---|---|---|
| *review*: the time base knob reacts more slowly at large time bases | phoenix keeps only the last knob step of what waits when it reads the keys, so steps are lost while its screen stands still or it switches the time base (seen in the emulator). That fits (inferred); whether a large time base makes it stand still longer on a real scope is not known | every step is handed over, one read at a time: 9 of 9 steps counted at any spacing in the emulator ([how](PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc)) |
| *forum* (2021): lockups when the controls are used quickly, for example the time base knob spun fast or ranges switched quickly; an unofficial build of 2021-05 was better | not in the emulator (2026-12-11): 40 steps of each knob written at once, then steps 10, 30 and 60 ms apart on the time base and CH1's V/div. phoenix kept answering and was not restarted; it dropped steps. The emulator's timing is not the scope's | a *scope* test; the watchdog restarts phoenix when its main thread stops for 60 s ([RECOVERY.md](RECOVERY.md#the-watchdogs)) |
| *forum* (2022): the zoom window cannot be moved left past the trigger point (software from 2021-02 on; 2021-01-05 was fine) | not checked | — |
| *forum* (2022): zoom with Track cursors froze the scope (software 20220105); Hantek sent an update | not checked | — |
| *forum* (2022): a 10 MHz signal looks wrong below 20 µs/div | aliasing: at slow time bases with a short record the sample rate falls below the signal's. The default memory depth is 4K (*review*) | a note on the screen says so, and FREQ and PERIOD show the real values, from the FPGA's counter ([MEASUREMENTS.md](MEASUREMENTS.md#when-the-points-cannot-show-the-signal), emulator) |
| *forum* (2021–2022): noise or a moving signal on CH1 at 400K points and more, worse when warm; an FPGA update for spikes with deep memory followed (2022-02) | not checkable in the emulator; 20250418 ships FPGA 3209 | — |
| *forum* (2021): CH1 yellow and CH2 green are hard to tell apart | — | trace colours and themes ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md#colours)) |
| *review*: the XY plot of two sines 90° apart is poor in shape and resolution, worse than much older scopes | not checked | idea: an XY view drawn from the record by dsomod's graphics engine or the web Analyzer |
| *review*: in the system pages' small font, the tail of a lowercase g sits too high | not checked | dsomod's renderer draws phoenix's text with its own faces ([FONTS.md](FONTS.md)) |
| *forum* (2025): Auto Set put two channels over each other and switched ROLL back to YT | the manual says Auto Set switches ROLL to YT (*forum*); Cancel undoes Auto Set | — |

## Measurements

### A measurement shows `*****` over SCPI

Seen on a real scope (2026-12-17): after `:MEASure:ADISplay ON` and `OFF`, the boxes of the
channel that is not Measure → Source show `*****` although there is a signal. phoenix works out only
the items in a list for each channel. Its menu fills that list for the table and for the boxes, but the
command only shows the one or the other (code). So after `OFF` the boxes have no values, and after `ON` most
of the table has none. Asking for the item over SCPI or choosing it again brings it back. **dsomod**
puts what is on the screen back on the list once a second.

### The zero marker after a command over SCPI

Seen on a real scope (2026-12-17): after `:CHANnel<n>:OFFSet`, so also from the web page, the trace moves, but the channel's zero
marker and the trigger marker at the left edge stay where they were until the V/div changes. The knob moves them. The command pauses the
drawing task while it changes the setting, and what is to be drawn again is asked for through the same task; libanolis drops such a request
without a word while the task is paused (code). **dsomod** keeps the request and repeats it when the task goes on.

### The frequency counter of the other channel

Seen on a real scope (2026-12-17) with the same 50 MHz signal on both channels:
`:MEASure:CHANnel<n>:FREQ?`, which reads the FPGA's counters, answered 0 for both. After Auto, CH1
was right and CH2 still 0; after CH2 had been the trigger's source once, both were right; and when
CH2's trace was then moved by one division, its counter read 49.98 MHz.

* The counters do nothing until their gate time is written. phoenix does that only in Auto Set and when
  the DVM is switched on (code).
* Each counter counts the crossings of its own channel's trigger level. phoenix writes only the level
  of the trigger's source (code), so the other channel is counted at the level of the last time it was
  the source, wherever its signal is now.

The DVM reads the same counters (code), so its frequency of the other channel can be wrong in the same way
(inferred). **dsomod** writes the gate if phoenix has not, and once a second looks whether the other channel's
level is inside its wave; if not, it writes the middle. The trigger does not use that level, and phoenix
writes its own when the source or the type changes. On the trigger types that look at two channels
(Pattern, SPI, I2C) and the serial ones it does not touch the levels.

### Wrong values from the FPGA

Seen on a real scope (2026-12-17): the counter of a steady 1 kHz signal read 1000, but 808 or 936 in 5 to 8 % of the reads. phoenix reads a
register in one SPI transfer, and the FPGA does not always have the first bits of the answer ready in time
([FPGA_INTERFACE.md](FPGA_INTERFACE.md#the-first-bits-of-a-register-read)). Found with dsomod's kernel and its faster chip select; whether it happens with
Hantek's own was not tried. **dsomod** sends the address and the answer as two transfers: no wrong value in 1000 reads.

Over SCPI, `:TRIGger:EDGe:LEVel` on an **inverted** channel sets a level on the wrong side (real scope,
2026-12-17): phoenix turns the sign for the knob but not for the command (code). dsomod leaves that as it is.

### Other reports

| Report | 20250418 | dsomod |
|---|---|---|
| *forum* (2021, DSO2D15, software 20210416): with both channels off, turning Measure → Source to a channel froze the scope | no (emulator, 2026-12-11): the list shows both channels greyed out, the knob does not select them, and phoenix kept answering | — |
| *forum* (2021): a freeze in the automatic measurements (software 20210416), gone in 20210714 | not seen | — |
| *forum* (2022): statistics are not reset when measurements are turned off and on | yes (emulator, code): only adding a measurement clears its numbers | fixed: they start again when they are switched on (after 0.21.0) |
| *forum*, *review*: voltages differ from a multimeter; the DVM is not zero with no signal | an 8-bit ADC has steps of 1/25 division; at 5 V/div that is 0.2 V. An offset with no signal is a calibration matter | `dsomod cal check` checks a channel against a known voltage ([CALIBRATION.md](CALIBRATION.md#dsomod-cal-check)); roadmap goal 2.5 |
| not reported; seen in the emulator: FREQ and PERIOD of a fast signal jump in steps of one sample (20 % at 200 MHz) | yes: whole points from the first to the third crossing (code) | crossings between the samples, and the mean over all periods: within 0.1 % up to 449 MHz ([MEASUREMENTS.md](MEASUREMENTS.md)) |
| not reported; seen in the emulator: with 40K memory or more, every signal above half the rate of the points on the screen has the same frequency (2.5 MHz at 50 µs/div) | yes: phoenix measures on the FPGA's min/max pairs (code; the pairs' format in the emulator is a guess) | FREQ and PERIOD from the FPGA's counter then |
| *forum* (2025): the frequency shows `***` below a few hundred Hz | phoenix needs one full period on screen (*forum*); not a fault | — |

## Decoding

| Report | 20250418 | dsomod |
|---|---|---|
| *review*: when decoding starts the memory depth drops to 4K, and the menu does not let it go higher | yes (emulator, 2026-12-11): opening Decode changed 40K to 4K. `:ACQuire:POINts 4000000` over SCPI was then accepted; the decode row was not shown at 4M (not conclusive: the measurements covered that part of the screen) | research: decode the whole record (up to 8M points, read as Quick Fetch does) with dsomod's UART, I2C and SPI decoders ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) |
| *review*: results vanish when the time base changes while running; the level must be set right | follows from decoding the 4K record (inferred) | as above |
| *forum* (2024): UART bytes are shown as hex only, not as characters; a community patch changes phoenix's format string (it broke I2C decoding for one owner) | not checked | candidate in-memory hook ([COMMUNITY_MODS.md](COMMUNITY_MODS.md#not-included-and-why)) |
| *forum* (2022): SPI decoding shows a symbol on every clock (FPGA 3102) | not checked | — |
| *forum*: decoding broken with FPGA 3204 | 20250418 ships 3209 ([COMMUNITY_MODS.md](COMMUNITY_MODS.md#forum-survey)) | — |

## Generator (D models)

| Report | 20250418 | dsomod |
|---|---|---|
| *review*: waveforms uploaded from the PC are lost at power-off | kept: phoenix saves each slot to `/dso/app/home/wave/N.arb` and loads it at start (emulator, after a phoenix restart; a power cycle on a scope not tried) ([AWG.md](AWG.md#shapes)) | slots written from the menu, a CSV file, a formula or the web Arb editor ([AWG.md](AWG.md)) |
| *review*: the frequency is set with the knob only, no number entry | yes | the frequency can be typed in the web page's SCPI tab (`:DDS:FREQ`), or set by `CH1 to Arb` and the Arb editor ([AWG.md](AWG.md)) |
| *review*: only the square has a duty cycle, and not with modulation | phoenix's design | an Arb slot can hold a pulse of any width (inferred) |
| *review*: the output shares its BNC with the EXT trigger input, and with a cable on it the baseline drops slightly even with the generator off | hardware | — |
| *forum* (2021–2022): the amplitude is wrong after a software change or a FEL recovery; some units keep the generator calibration only in a file | — | the gencal package measures it again ([GENCAL.md](GENCAL.md)); the restore package brings back the scope's own ([RESTORE.md](RESTORE.md)) |
| *forum* (2022, FPGA 3102): the amplitude comes out too high when the offset is set before it; the duty knob sticks at 10 % steps after a fast spin | not checked (the emulator has no generator output) | — |
| *forum* (2022, DSO2D15, *one report*): about 3.2 V on the output for a few seconds at power-on, while the relays click | not checked; before phoenix starts, the generator is not set up by software (inferred) | disconnect sensitive circuits while the scope starts |
| *forum* (2022, *one report*): DC output below about 10 mV unreliable; settles after hours of warm-up | hardware | — |
| *forum* (2021, *one report*): the scope hung when CH1's position was moved fast with the generator on | not checked | — |

## Files, USB and saving

| Report | 20250418 | dsomod |
|---|---|---|
| *review*: phoenix's file browser can go anywhere in the system | no (code): the browser starts at `home`, `/mnt/udisk` or `/mnt/sd`, offers `..` only below them, and skips names that start with a dot. Its Remove asks first. Not tried in the emulator | — |
| *forum*: a USB stick is not seen until Update is pressed | — | `dso3kb_dsomod_usbfix.upk` ([COMMUNITY_MODS.md](COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090)) |
| *forum* (2025, DSO2D15): saving a CSV seemed to hang for an hour, with no Cancel | a large CSV takes minutes (*forum*); not checked | Quick Save writes the record as a binary file; `dsomod_wave.py` turns it into CSV on a PC ([QUICK_FETCH.md](QUICK_FETCH.md)) |
| found by dsomod (2026-12): in a saved CSV file every line has the same time, and the lines end with a comma that the header does not have | yes (emulator) | fixed (after 0.21.0, [FIXES.md](FIXES.md#pictures-and-csv-files)) |
| found by dsomod (2026-12): "Save Successfully." although the USB stick was full | yes (code: no write is checked) | fixed (after 0.21.0): "Save Failed", and no half file |
| found by dsomod (2026-12): `:SAVE:CSV` over SCPI crashes phoenix now and then | yes (emulator, 2 of 3): two threads draw one picture | fixed (after 0.21.0) |
| *forum* (DavidAlfa, 2026): saving a picture stops the scope | yes (code): one write a pixel, eleven redraws, three shells for `sync` | fixed (after 0.21.0): in the background, as PNG |
| *forum* (2021): Hantek's backup stops at 35 % while a cable is in the back USB port | not checked | dsomod's backup package is separate |
| *forum*: the front USB port does not work while the back one is in use | hardware: one USB controller with few endpoints ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#usb-keyboard-and-mouse)) | — |
| *forum* (2025): no SCPI command saves a screenshot | **there is one** in 20250418 (emulator): `:SAVE:IMAGe`, onto the USB stick | the web page shows the screen and has a Screenshot button ([WEB_API.md](WEB_API.md#screen)) |

## Freezes and updates

| Report | 20250418 | dsomod |
|---|---|---|
| *forum* (DavidAlfa, 2026): Normal, Stop: the picture changes once more with the next trigger | yes, in Single that is given up as well (emulator): Stop does not tell the FPGA, and the stopped picture is worked out again with what it caught | fixed (after 0.21.0, [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#stop-pstopc)) |
| found by dsomod (2026-12): Normal from 100 ms/div on, Stop while it waits for a trigger: it goes on waiting, and every key is dead until a trigger comes | yes (emulator, code) | fixed (after 0.21.0) |
| *forum* (DavidAlfa, 2026): in Normal above 100 ms/div the trace changes between the wave and a flat line until the trigger is touched | the flat line itself was **not seen**, in the emulator or on a real DSO2D15 (four records). A fault that fits it is there on both: from 100 ms/div on phoenix goes on with the V/div and the time base from before (5 Hz read 500 kHz) | that fault is fixed (after 0.21.0, [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#stop-pstopc)) |
| found by dsomod (2026-12): Scan from 100 ms/div on: Vpp, frequency and the others jump | yes (real DSO2D15, emulator, code): only the samples of the last read are measured | fixed (after 0.21.0, [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#scan-and-roll-all-of-the-screen-is-measured-pmeasc)) |
| *forum* (DavidAlfa, 2026): a calibration that is given up is stored as good | yes (emulator): `cali.dat` is written | fixed (after 0.21.0, [CALIBRATION.md](CALIBRATION.md#given-up-or-failed)) |
| *forum* (DavidAlfa, 2026): setup files that were cut short are accepted | yes (code); a name longer than 512 bytes also writes past its buffer | fixed (after 0.21.0) |
| *forum* (DavidAlfa, 2026): Zoom on a stopped record stretches the picture's points instead of reading the memory | yes (emulator, code) | fixed (after 0.21.0, [FIXES.md](FIXES.md#zoom-of-a-stopped-record)) |
| *forum* (DavidAlfa, 2026): the FFT's centre frequency gets lost | yes (emulator): a slower time base limits it for good, or the FFT leaves the picture | fixed (after 0.21.0) |
| *forum* (DavidAlfa, 2026): the FFT has no vertical position of its own | yes (emulator, code) | fixed (after 0.21.0) |
| *forum* (DavidAlfa, 2026): the FFT has no 5 dB/div | **no** in 20250418: the steps are 1, 2, 5, 10, 20, 50 and 100 dB | — |
| *forum* (DavidAlfa, 2026): Average does not start again when the picture changes | **no** in 20250418 (emulator): after a change of V/div, position or time base the next picture is the new one. A signal that changes by itself moves the average slowly, as it should | — |
| found by dsomod (2026-12): Normal trigger, Stop while it waits for the next trigger, then Save → Wave, a CSV file or a record read over SCPI: screen and keys are dead for good | yes, for the record read (emulator; the two others use the same function, code) | fixed: the read ends without samples ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#calls-into-phoenix-pscpic)). Save → Wave then writes a file without samples, with no message |
| *forum* (2021, DSO2D10): freezes at fast time bases with 8M or 12M points | not checkable in the emulator; an older emulator freeze at deep memory came from its own model ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#quick-fetch)) | the watchdog restarts a phoenix whose main thread stops ([RECOVERY.md](RECOVERY.md#the-watchdogs)) |
| *forum* (2025, overclocked scopes): set 4K, FFT, cursors and zoom off before power-off, or the scope restarts after about 12 s | not checked | dsomod's overclock steps up with a failsafe ([README](../README.md)) |
| *forum* (2021–2022): each update fixed some things and broke others; one update broke USB on some boards; one lost values in `system.inf` | — | dsomod installs one known build (20250418) and its own packages check the model and keep the scope's identity ([RECOVERY.md](RECOVERY.md)) |

## Hardware notes

From the *review*'s teardown of a DSO2D10 (board DSO2015_V1.7, 2021-01-14) and the forum:

* **The two large chips:** one has its marking ground off, the other is marked
  `LEMONTREE 2090`; neither marking has public data. `LEMONTREE 2090` is most likely the
  FPGA, a Gowin GW2AR-18 with 64 Mbit of memory in the package, and the other the ADC.
  Both are 144-pin QFPs, which rules out the ADC08D500 guessed on the forum (128 pins).
  The ADC is a dual 8-bit 500 MSa/s converter that the FPGA programs as a TI ADC08D500,
  with the two converters interleaved on one input (DES) whenever only one channel is on:
  that is how one channel gets 1 GSa/s. Its 144 pins fit the Mxtronics MXT2002 from
  Beijing, a copy of the ADC08D500 with 16 unconnected pins added, so it is most likely
  that part (inferred; the evidence and a test for the real scope are in
  [FPGA_INTERFACE.md](FPGA_INTERFACE.md#which-chip-is-which-inferred)). Grinding a marking
  off hides the part; it does not protect the bitstream, which is a file on the flash.
  dsomod never changes it; it is only in Hantek's official update, which the main package
  carries unchanged. Decoded with Project Apicula, the bitstream
  agrees: it uses I/O sites of a memory inside the FPGA's package, receives the ADC's data
  on 32 differential double-data-rate lines with one data clock, and drives a 12-bit DAC
  bus from a 12-bit sine table, matching the DAC902E below. It holds no ADC set-up table:
  it builds the ADC's register words from phoenix's channel and gain settings
  ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#what-the-fpga-writes-into-the-adc)). phoenix's gain
  calibration factors become the ADC's analog full-scale adjust (560 to 840 mV). The FPGA
  turns on no automatic timing correction between the two interleaved converters, and it
  writes the ADC's Configuration register while interleaving is on, which TI's ADC08D500
  data sheet warns against (simulated from the decoded bitstream; its effect on this part
  is not known).
* The rest of the board: an Allwinner F1C200s with SPI flash runs Linux and phoenix; an
  unpopulated serial port with a missing transceiver chip (the internal UART used in
  [RECOVERY.md](RECOVERY.md)); a separate supply board with +5 V and ±8 V; per channel a
  mechanical relay, a solid-state relay, a 74HC4051 and an LMH6702 amplifier; the generator
  uses a DAC902E (12 bits, 165 MSPS). A place for a fan, but no fan.
* **Measured in the review:** about half the amplitude at 200 MHz (the −3 dB point near
  100 MHz), a 250 MHz sine still drawn and counted, rise time under 3 ns. Inputs are 1 MΩ
  only, with no 50 Ω setting. 1 GSa/s and 8M points with one channel, 500 MSa/s and 4M with
  two (Hantek's data sheet).
* *forum* (2025): knobs that stop working: on some units the encoder's metal case shorts a
  pin to the chassis.
* *review*, *forum*: only one probe in the box.

## What this adds to the roadmap

* Trigger (goal 2.7): Trigger → On V/div, Auto Level and Sensitivity, built and tried in the
  emulator; what is left is listed in
  [TRIGGER.md](TRIGGER.md#what-dsomod-could-change).
* Research: decoding the whole record instead of 4K; an XY view from the record. (The
  aliasing warning is built: [MEASUREMENTS.md](MEASUREMENTS.md).)
* Tests on a real scope (*scope*, the owner's decision): the knobs turned fast, the
  generator output at power-on, the trigger test in TRIGGER.md.
