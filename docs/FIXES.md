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
| Freezes and random crashes | the watchdog starts the scope application again after a crash, or after a hang of one minute. This does not remove the cause ([docs/RECOVERY.md](RECOVERY.md#the-watchdogs)) |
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
| Normal trigger, Stop before the next trigger, then save the waveform: screen and keys are dead | the save ends without samples, and the scope goes on |
| Reading a record over SCPI and stopping half way: the scope stays in STOP, or crashes at the next Run | the rest of the record is dropped, and the scope goes on |
| A setting changed while a record is read: a wrong sample rate afterwards, or a crash | the change is made at once and the read is given up |
| An arbitrary waveform that is too long overwrites the software's memory | refused, when it comes over the network or from dsomod; not over Hantek's own USB path ([docs/AWG.md](AWG.md#how-it-works)) |
| Newer scopes have a flash chip that the kernel source Hantek published does not know, so a kernel built from it does not start there | the network kernel carries the driver, and a package without it cannot be built ([docs/kernel.md](kernel.md#patches)) |

**Gone by itself:** some old reports no longer happen in 20250418 in the emulator, such as the freeze
when both channels are off. **Not fixed:** decoding still uses a record of 4K points only, and some reports
could not be checked without a scope. The trace's jitter by a sample is fixed in 0.12.1.
