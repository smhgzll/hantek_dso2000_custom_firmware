# Fixes for Hantek's software

[← Back to the README](../README.md) · [Warnings](../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Owners and reviewers have reported many problems with the stock software since 2021, most of
them in the EEVblog threads. We compared the reports with the present version, 20250418, where that
is possible without a scope, and fixed what can be fixed from outside. The full list, with the sources and what is still open, is in
[docs/STOCK_ISSUES.md](STOCK_ISSUES.md). **Most fixes were tested in the emulator only**; those of
0.12.1 (the trigger and the measurements below) on a real DSO2D15.
They work in memory and leave Hantek's program files as they are
([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md)); only the packages named below write to the
flash, each just what it says.

## Reported by owners and reviewers

| Problem | What dsomod does |
|---|---|
| Trigger holdoff has no effect on how often the scope captures | past 147.6 ms Hantek's arithmetic wraps round (1 s became 115 ms); dsomod writes the right count, up to 34 s ([docs/TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#holdoff)) |
| A sine jumps by half a period (180°), or two signals of different frequency cannot both stand still | **Sensitivity → Auto** sets the trigger band past the noise; **Align → Independent** draws the second channel from its own edge ([docs/TRIGGER_ENGINE.md](TRIGGER_ENGINE.md)) |
| The trigger loses the signal after a V/div change, or does not lock at small V/div | **Trigger → On V/div** sets the trigger's noise band for the new step, or keeps the level in volts; **Auto Level** and **Sensitivity** help with the rest ([docs/TRIGGER.md](TRIGGER.md#on-vdiv-dsomod)) |
| A fast signal looks wrong at a slow time base, without a word | a note on the screen says so, and FREQ and PERIOD show the real values ([docs/MEASUREMENTS.md](MEASUREMENTS.md#when-the-points-cannot-show-the-signal)) |
| The time base knob reacts slowly | Hantek's software drops knob steps while it is busy; now every step counts ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc)) |
| Freezes and random crashes | the watchdog starts the scope application again after a crash, or after a hang of one minute, and `dsomod crash` shows where it crashed. This does not remove the cause ([docs/RECOVERY.md](RECOVERY.md#the-watchdogs)) |
| A USB stick is not seen until you press Update | the `usbfix` package removes only the file behind it; the known fix also deletes your saved waveforms ([docs/COMMUNITY_MODS.md](COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090)) |
| Stuck at the boot logo after a settings problem | a reset of the saved settings from a USB stick, and a safe mode ([Uninstall and recovery](guides/backup-and-recovery.md#uninstall-and-recovery)) |
| Model, serial number or calibration lost after a FEL recovery | the `restore` package puts them back from your own backup ([docs/RESTORE.md](RESTORE.md)) |
| Wrong generator amplitude | the `gencal` package measures your scope again; it never uses another scope's values ([docs/GENCAL.md](GENCAL.md)) |
| Saving a long record as CSV seems to hang | **Quick Save** writes the record as it is, and a PC makes the CSV ([docs/QUICK_FETCH.md](QUICK_FETCH.md)) |
| The scope forgets the time | time from the network, or from an RTC module if you add one ([docs/CLOCK.md](CLOCK.md)) |
| The generator's frequency can only be set with the knob | type it on the web page |
| The colours of CH1 and CH2 are hard to tell apart | your own colours, and themes ([docs/THEME_SPECIFICATION.md](THEME_SPECIFICATION.md#colours)) |

## Found while building dsomod

| Problem | What dsomod does |
|---|---|
| FREQ and PERIOD of fast signals are up to 26 % off (50 to 449 MHz) | within 0.1 % ([docs/MEASUREMENTS.md](MEASUREMENTS.md)) |
| The frequency counters do not run unless the DVM or Auto started them, and one in fifteen FPGA reads loses its first bits | both counters run all the time, and the reads are made in two parts (real DSO2D15) |
| A key does nothing when it is pressed a few seconds after the last one: the screen stands still while all settings are written to the flash | no key is lost, and only settings that changed are written, which also saves the flash ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc)) |
| Zoom on a stopped record shows straight lines: the window stretches the picture's 4000 points, although the record may have 8 million | the window is read out of the FPGA's memory ([below](#zoom-of-a-stopped-record)) |
| Math and the FFT are slow: all in floating point, on a processor without a floating point unit | integers, with the same results; and an average for the FFT ([below](#math-and-the-fft)) |
| FFT: the centre frequency is lost when the time base is slow for a moment (FFT menu open), or the FFT disappears from the picture (another menu open) | it stays inside, and comes back with the sample rate |
| FFT: its vertical position is also that of A + B, A − B, A × B and A / B | it has its own; Default Setup clears both |
| Normal or Single, Stop while the scope waits for a trigger: with the next trigger, however much later, the stopped picture changes once more | the stopped picture stays ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#stop-pstopc)) |
| Normal from 100 ms/div on, Stop while the scope waits for a trigger: it does not stop, and all other keys are dead until a trigger comes | it stops at once |
| Normal from 100 ms/div on, after a faster time base or a change of V/div: the measurements go on with the old time base and V/div (a sine of 5 Hz reads 500 kHz after 2 µs/div) | they go by the settings in use ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#stop-pstopc)) |
| Scan (Auto from 100 ms/div on): the measurements jump, because only the samples of the last read are measured, 32 to a few hundred of 4000 | everything on the screen is measured ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#scan-and-roll-all-of-the-screen-is-measured-pmeasc)) |
| The wave stands still while a position knob turns: the capture stops with the first step and goes on 0.2 to 0.4 s after the last one | it goes on, the wave stays live ([docs/PERFORMANCE.md](PERFORMANCE.md#a-position-knob-no-longer-stops-the-capture)) |
| Roll and Scan (from 100 ms/div on): moving a channel freezes the picture, then all samples are thrown away and the screen fills again from empty | the samples stay and move with the channel, the capture goes on ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#roll-and-scan-keep-their-samples-pkeepc)) |
| Scan: a black gap of 21 pixels in front of the place where the trace is written | 3 pixels |
| The scope beeps when a USB stick comes or goes, also with Utility → Sound off | it follows Utility → Sound; **Utility → System → USB Beep** switches it off alone (`dsomod native usb-beep 0`) |
| Persistence is cleared at Stop, and with it the rare event one stopped for | it stays until Run, or until the stopped trace is moved or scaled ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#persistence-at-stop)) |
| A Self Cal that is given up half way is stored as a good one; one that fails leaves half-finished values in use until the next start | the old calibration stays, and the settings come back ([docs/CALIBRATION.md](CALIBRATION.md#given-up-or-failed)) |
| A setup file that was cut short (a USB stick pulled out too early) or damaged is loaded as far as it goes | "Recall Failed", and no setting changes ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#calibration-and-setup-files-psafec)) |
| The **Save to USB** key stops the scope for seconds: the picture is written one pixel at a time, the wave area is drawn eleven times for a progress bar, and three programs are started to finish it | the capture goes on, and a message says when the file is on the stick ([below](#pictures-and-csv-files)) |
| Save → CSV: every line has the same time, and one comma more than the header; saving takes minutes for a long record; "saved" is shown although the stick is full | the time counts on, no comma too many, quicker, and "Save Failed" when it failed ([below](#pictures-and-csv-files)) |
| `:SAVE:CSV` over SCPI crashes the software now and then | it does not draw from that thread any more |
| Measure → Statistics go on with the old numbers when they are switched off and on | they start again |
| Normal trigger, Stop before the next trigger, then save the waveform: screen and keys are dead | the save ends without samples, and the scope goes on |
| Reading a record over SCPI and stopping half way: the scope stays in STOP, or crashes at the next Run | the rest of the record is dropped, and the scope goes on |
| A setting changed while a record is read: a wrong sample rate afterwards, or a crash | the change is made at once and the read is given up |
| An arbitrary waveform that is too long overwrites the software's memory | refused, when it comes over the network or from dsomod; not over Hantek's own USB path ([docs/AWG.md](AWG.md#how-it-works)) |
| Newer scopes have a flash chip that the kernel source Hantek published does not know, so a kernel built from it does not start there | the network kernel carries the driver, and a package without it cannot be built ([docs/kernel.md](kernel.md#patches)) |

**Gone by itself:** some old reports no longer happen in 20250418 in the emulator, such as the freeze
when both channels are off. **Not fixed:** decoding still uses a record of 4K points only, and some reports
could not be checked without a scope. The trace's jitter by a sample is fixed in 0.12.1.

## Zoom of a stopped record

Hantek's software reads 4000 points a channel for the wave area, whatever the memory depth is, and the Zoom window
(HORIZONTAL knob pushed, or the horizontal menu → Zoom) stretches some of them. With 8M points at 1 ms/div and a window of 1 µs/div
that is 4 points from edge to edge.

Since 0.22.0 the window of a **stopped** record is read out of the memory for itself. The time base and the horizontal position move through
the whole record as before. References, Math, cursors and the grid stay as they are; a reference saved now is the same as without Zoom.

* While the scope **runs**, and in Roll, the window is Hantek's own: a second read for every frame would cost frames.
* If the code in the scope is not the one dsomod knows, Zoom stays Hantek's own, and `dsomod report` says so (line `zoom`).
* Tested in the emulator only: five zoomed windows against the main window at the same time base and position, with 100 kHz to 5 kHz signals; the traces lie
  1.5 of 396 pixels apart on average.

## Pictures and CSV files

**Pictures.** Press **Save to USB**, or Save/Recall → Save → Type **Picture** → **Save**, with a USB stick plugged in. The screen is copied at once and the capture goes on;
a moment later the scope says **Picture Saved to the udisk with name …**. Leave the stick in until then.

| Message | Meaning |
|---|---|
| `Saving …` | it takes longer than 0.4 s: a slow stick |
| `Picture Saved to the udisk with name …` | the file is complete and on the stick |
| `Picture save failed …` | the stick is full, write protected or was pulled out; no half file is left |

The file is a PNG of 10 to 80 KB. For a BMP (1.1 MB, as Hantek writes it): Save/Recall → Save → Type Picture → **Format** → **BMP**, or in the Terminal:

```
dsomod save                 # what is set
dsomod save picture bmp     # or png
```

**CSV.** Save/Recall → Save → Type **CSV**. The bar and the messages are Hantek's. In the file:

* the time counts on from line to line, with the sample rate of the record. Hantek's software writes the time of the second sample into every line;
* no comma at the end of the lines. Hantek's has one there but not in the header, and pandas and some spreadsheets take that for one more column;
* the voltages are the same, digit for digit.

Programs that skipped the last, empty column of Hantek's files have to be told. A whole record of 8M points is a very large text file: [Quick Save](QUICK_FETCH.md) is the way for those.

Tested in the emulator only, with a 9 MB disk in place of a USB stick; how quick a real stick is, is not measured.

## Math and the FFT

A + B, A − B, A × B, A / B and the FFT are worked out in integers since 0.22.0. `make test-math` compares them with Hantek's own function,
point by point: A + B and A − B are the same everywhere; A × B, A / B and the FFT are one step of 1/25 division beside it in up to 3 of 100 points, where the
exact value lies on the border between two steps.

**Average of the FFT:** MATH → Operator **FFT** → page 3 → **Average** (Off, 2 … 128), or in the Terminal:

```
dsomod fft                    # the settings, and how long Math takes now
dsomod fft average 16         # off, 2, 4, 8, 16, 32, 64 or 128 frames
dsomod fft math phoenix       # Hantek's own arithmetic, to compare; "integer" goes back
```

It is an average of powers: a steady line stays as high as it is, the noise becomes a smooth floor. After the chosen number of frames it goes
on as a moving one. Stop keeps it. It starts again with Run and with another source, window, V/div or sample rate.

For more than Hantek's FFT offers (longer transforms, markers, harmonics, waterfall) there is the
[spectrum analyzer](guides/spectrum.md).
