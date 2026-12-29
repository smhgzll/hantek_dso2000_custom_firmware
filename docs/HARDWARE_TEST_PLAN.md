# Hardware test plan

Most of dsomod has run only in the suniv emulator (QEMU). The emulator models the SoC, the
flash, the keypad and a simplified FPGA. It cannot show the real FPGA's behaviour, real
timings, the real flash chip or real USB devices
([IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md) says what was tested where). This
page is a checklist for a first run on a real scope: a DSO2C10, 2C15, 2D10 or 2D15 with
phoenix 20250418, which the main package installs.

The steps go from the safest to the riskiest:

1. read-only checks on the scope as it is;
2. packages that leave the kernel alone;
3. the kernel packages;
4. the packages that write calibration, the EEPROM or the root file system, and
   overclocking.

Each step says what to back up first and what counts as a pass.

## The short first run

The whole plan takes a day or more. These nine steps, from stages 0 and 1, take about half
an hour plus the time of the backup. They tell whether dsomod is usable on your scope at
all, and none of them touches the kernel, the calibration or the clocks of the chip. Stop at
the first one that fails, and report it.

| | Step | Pass |
|---|---|---|
| 1 | [Full backup](#02-full-backup), copied to the PC and checked | every line of `md5sum -c` says `OK` |
| 2 | [Install the main package](#11-install) | the scope reboots by itself and phoenix starts |
| 3 | [Safe mode](#12-the-ways-back-before-anything-else), so that you know the way back: switch on with the `dsomod_safe` stick, then without it | without dsomod the first time, with it the second |
| 4 | Utility → System → Hook Report | none stock, phoenix known |
| 5 | Utility → System → Flash Health and Cal Info | an answer, no error. Note the numbers |
| 6 | Use the scope for ten minutes: probe on the compensation output, Auto Set, V/div, time base, trigger level, Run/Stop, Single, a measurement, Save/Recall | as before the install: no freeze, no lost key, no restart |
| 7 | Display → Theme: Ocean, then Stock | both readable; with Stock the scope looks as Hantek made it |
| 8 | Utility → Apps → Spectrum → Screen: Spectrum, with the probe still on the compensation output and 500 µs/div. Turn the time base knob to the right until Span says 10 kHz or so, then press it. Then Screen: Waterfall, and Off | lines at 1, 3, 5, 7 and 9 kHz, each lower than the one before; the press shows the whole range again; after Off the waves are back with the time base you had |
| 9 | Utility → System → dsomod Menu, then Exit | phoenix is back within about 15 s, without a reboot ([1.4](#14-the-dsomod-menu) says what to do if not) |

If all nine pass, use the scope as usual for a few days before you go on with the stages.

## Rules

- **Do the stages in order.** A stage assumes that every earlier one passed.
- **Stop at the first failure.** Note what happened, collect the logs (below) and go back
  to a known state. Do not go on to a riskier stage with an open problem.
- **Never cut the power while a package runs.** The scope reboots by itself when it is
  done.
- **The logs:** `dsomod_install.log` and `dsomod_kernel.log` on the stick, and dsomod
  menu → Tools → **Logs + system info -> USB**. These files and every backup hold your
  scope's serial number and calibration. Keep them private, and remove the serial number
  before you share any of them.
- **Ways back**, from easy to hard ([RECOVERY.md](RECOVERY.md)):
  1. safe mode and the boot menu;
  2. `dso3kb_dsomod_uninstall.upk`;
  3. `dso3kb_dsomod_kernel_stock.upk`;
  4. `dso3kb_dsomod_restore.upk`;
  5. FEL and a PC. FEL may not work on scopes with the GigaDevice GD5F1GQ5 flash chip:
     see the [README's warnings](../README.md#-warnings-and-risks-read-this-first).

**What you need:**

- a FAT32 USB stick with at least 1 GB free;
- a PC;
- BNC cables, and for the Bode test a resistor and a capacitor.

For some steps you also need:

- a USB keyboard;
- an FX2 logic analyzer that runs fx2lafw (a "Saleae Logic" clone), or a Kingst LA1010 with its files
  ([how to try it](LOGIC_ANALYZER.md#trying-it-and-reporting)), or a Sipeed SLogic8 U2
  ([how to try it](guides/slogic8-u2.md));
- a supported WiFi dongle or USB Ethernet adapter
  ([NETWORK.md](../workspace/custom_fw/docs/NETWORK.md)).

## Stage 0: the scope as it is, nothing changed

### 0.1 Note the starting point

- **Do:** Utility → System Info. Write down the model and the firmware version (keep the
  serial number to yourself).
- **Pass:** you have the notes.

### 0.2 Full backup

- **Do:** install `dso3kb_dsomod_backup.upk` (works on a stock scope). Copy
  `dsomod_backup/<serial>_<date>_full/` to your PC, twice, on two disks.
- **Pass:**
  - the scope shows the progress and reboots by itself;
  - on the PC, `md5sum -c MD5SUMS` in the folder ends every line in `OK`;
  - `eeprom.bin`, `mtd0_boot.bin`, `mtd2_dtb.bin` and `mtd3_kernel.bin` are there
    ([Backups](guides/backup-and-recovery.md#backups)).
- **Also note:** the kernel build (the `#` number) in the backup's `info/` folder.
  [kernel.md](kernel.md) explains what #127, #146 and #156 mean for the flash chip.

Do not go on without a good backup on the PC.

### 0.3 Stock behaviour (optional)

Problems others reported with the stock software ([STOCK_ISSUES.md](STOCK_ISSUES.md)).
None of these needs dsomod; each tells what dsomod should fix.

- **Do:** the trigger test in [TRIGGER.md](TRIGGER.md#a-test-on-the-real-scope).
  - **Report:** whether it locks at each step, and the level readout after each V/div step
    in step 4.
- **Do:** spin the time base knob and a V/div knob as fast as you can for a few seconds,
  with the scope running.
  - **Report:** whether the scope locks up, and how many steps it seems to skip. If it
    locks up, switch it off and on: nothing is being written then.
- **Do** (D models, only with another scope or a meter on the generator's BNC): power the
  scope on and watch the generator output until phoenix's screen appears.
  - **Report:** whether a voltage appears at power-on, how large and for how long.

## Stage 1: the main package (the kernel is not changed)

**Back up first:** stage 0.

### 1.1 Install

- **Do:** install `dso3kb_dsomod_<version>.upk`.
- **Pass:**
  - the scope reboots by itself;
  - `dsomod_install.log` on the stick reports no error;
  - the dsomod boot splash shows before phoenix ([SPLASH.md](SPLASH.md));
  - phoenix starts;
  - Utility, page 1, has **Apps** and **System** after Language and Sound (page 2 until 0.12.1), and both open.

### 1.2 The ways back, before anything else

**a) The boot menu with the Help key.** Follow
[RECOVERY.md: The boot key on a real scope](RECOVERY.md#the-boot-key-on-a-real-scope).

- **Pass:** the boot menu appears, and "normal start" goes on to phoenix.
- **Report:** whether a key held from power-on is seen when the FPGA starts. This is not
  known yet.

**b) Safe mode from a stick.** Start with an empty file `dsomod_safe` on the stick.

- **Pass:** the safe mode notice shows, then phoenix without dsomod. Take the stick out
  and switch off and on: dsomod is back.

**c) The boot menu from a USB keyboard** (if you have one). Hold F12 together with Help.

- **Pass:** the boot menu.

### 1.3 phoenix still does its own work

This is the most important check of the stage.

- **Do:** use the scope as usual for half an hour: channels, time base, triggers,
  measurements, cursors, FFT, decode, Save/Recall, and the generator on D models.
- **Pass:** everything works as before the install, with no freeze and no reboot.

### 1.4 The dsomod menu

- **Do:** Utility → System → **dsomod Menu**. Open each screen, then leave with Exit. Do it
  three times.
- **Pass:** each screen opens, and phoenix comes back within about 15 s without a reboot,
  with its settings, triggering and drawing as before. This is also the first check that
  phoenix can be started again on real hardware: the themes, the logic analyzer and the
  watchdog need it too. If the screen stays black or the traces do not move, power-cycle the
  scope, put `EXIT_ACTION=reboot` into `/etc/dsomod/dsomod.conf` and report it.
- **Note:** System info and Network show the serial number and nearby networks. Keep
  them out of screenshots you share.

### 1.5 Native items that only read

| Item | Pass |
|---|---|
| Utility → System → Hook Report | `Hooks N on, N off, none stock; phoenix known`. Any `stock` or `UNKNOWN`: copy the dsomod menu → Tools → Boot report into the report ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#check-list-and-boot-report)) |
| Utility → System → USB Devices | lists the stick |
| Utility → System → Flash Health | shows bad blocks, ECC errors and erase counts. Note the numbers. |
| Utility → System → Gen Cal (D models) | reports whether the calibration file and the EEPROM agree |
| Utility → System → Cal Info | one line: when Self Cal was stored and whether the gains equal the EEPROM's. Then run Utility → Self Cal; Cal Info must show the new time. `dsomod cal` (console or SSH) gives the whole report; it holds no calibration values, so it can go into the test report ([CALIBRATION.md](CALIBRATION.md#dsomod-cal)) |
| `dsomod cal check 1 0` with the CH1 probe tip on its ground clip, then the same for CH2 | 12 steps, every offset small (a fraction of a division). Then, if a known DC source is there (read with a multimeter at the probe tip): `dsomod cal check 1 VOLTS`. Note the largest error ([CALIBRATION.md](CALIBRATION.md#dsomod-cal-check)) |
| `dsomod cal resp 1` with a sine from an external generator on CH1 (a few volts, a 50 Ω feed-through at the input if there is one); then 1 kHz, 10 kHz, 100 kHz, 1 MHz and up in steps to the model's bandwidth, Ctrl-C | a line per frequency; first check that the frequencies match the generator's. Note the −3 dB frequency, the V/div and the generator's model. With 20 MHz limit on, −3 dB should come near 20 MHz ([CALIBRATION.md](CALIBRATION.md#dsomod-cal-resp)) |
| Utility → System → Net Info | "No TCP/IP in this kernel: install the network kernel" (the stock kernel has no network) |
| Save/Recall → Quick Save | writes the record to the stick; `dsomod_wave.py` turns it into CSV on the PC ([QUICK_FETCH.md](QUICK_FETCH.md)) |
| **Is 1 GSa/s real?** CH2 off, 20 MHz limit off. A sine of 10 to 100 MHz on CH1 from an external generator, or on a D model the scope's own generator (Sine, 10 to 25 MHz, its BNC to CH1), 1 to 3 divisions high at a sensitive V/div, so its noise shows, at a frequency that is not a round fraction of 1 GHz (23.4567 MHz, not 25 MHz). Memory 40K or more, and a time base at which `dsomod_wave.py --info` gives `srate 1000000000.0`. Quick Save, then on the PC `workspace/tools/dsomod_rate.py FILE`. Again at another frequency or V/div | a verdict for each record: *measured*, *pairs* (copies, or two samples of one moment) or *computed* (one sample in two made from its neighbours). Measured: the ADC interleaves its two converters as the FPGA asks it to ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#what-the-fpga-writes-into-the-adc)). Pairs or computed: one channel gets 500 MSa/s of measured samples, so the ADC does not interleave, and it is not the part it is taken for ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#which-chip-is-which-inferred)). For measured samples the *even/odd* lines give the two converters' offset, gain and timing mismatch and the image (fs/2 − f) and fs/2 tone it makes; a *careful* line means too little noise or a frequency locked to the sample clock. The same lines with two channels on (500 MSa/s, one converter per channel) are the reference: they should show no mismatch. Also try CH1 off and CH2 on, which uses the ADC's other input. *No answer* says why (too slow, too small, clipped, too little noise). Report the whole output with the settings |
| Fast signals ([MEASUREMENTS.md](MEASUREMENTS.md)). CH2 off, 4K memory, 20 ns/div; a sine of known frequency on CH1 from an external generator, several divisions high: 50, 100, 150, 200, 250 MHz, as far as the generator goes. Read FREQ, PERIOD and VPP | FREQ within the two clocks' error of the generator, and steady from frame to frame. VPP falls with the frequency (a review saw about half at 200 MHz); note it. If FREQ is wrong only above some frequency, note also phoenix's own on-screen counter there |
| The same signal (100 MHz or more) at 5 µs/div with 4K memory, then with 400K memory at 200 ns/div; then no signal and the probe tip open, for a few minutes, at several time bases | within about 4 s the note "Not the real wave: CH1 has …" with the right frequency, and FREQ the same; no note at a fast time base with 4K memory. With the open input there must be no note that stays |
| 40K and 400K memory, 50 µs/div, 1 MHz and 10 MHz | FREQ right for both (phoenix alone would show 2.5 MHz for the second, if the real FPGA's min/max pairs are as the emulator guesses) |

### 1.6 The watchdog

- **Do:** open a root shell: the USB serial console on the back USB port (CDC-ACM; a
  terminal on the PC, for example `/dev/ttyACM0`; dsomod menu → Tools → Back USB port
  turns it on if it is off). Then run `kill -9 $(pidof phoenix)`.
- **Pass:** phoenix comes back after about 10 s with a message, and
  `dsomod watchdog` logs the restart.

### 1.7 The display: themes, renderer and record bar

- **Do:**
  - Display → Theme: try each theme with the scope running, then stopped.
  - Display → Renderer: switch between Theme, dsomod and Stock.
  - Watch the record bar, where the Hantek logo was ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)),
    while you change the horizontal position and the memory depth.
- **Pass:**
  - each theme is readable, and Stock looks like the stock scope;
  - the renderer switches live;
  - the record bar shows the record, the part on the screen and the trigger, and follows
    the changes.
- **Report:**
  - whether a theme feels slower than Stock at 4K and at 40K memory. The timings in
    [GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md) come from QEMU only;
  - the output of `dsomod bench` (USB console or SSH, CH1 and CH2 on, a moving signal;
    about a minute, the renderer is put back after): phoenix's CPU time, memory and paint
    times with each renderer ([BENCHMARKS.md](BENCHMARKS.md#dsomod-bench));
  - whether the record bar stays empty for a while after phoenix restarts. This was seen
    in the emulator.

### 1.8 The instruments

Bode and Arb need a D model.

| Step | Do | Pass |
|---|---|---|
| Logger | Measure → Logger with a stick in ([LOGGER.md](LOGGER.md)) | the CSV file grows, and its values match the screen |
| Harmonics | the generator's 1 kHz square wave into CH1; Math → Harmonics ([HARMONICS.md](HARMONICS.md)) | H3 is about a third of H1 (−9.5 dB) and H5 about a fifth (−14 dB); even harmonics are low |
| Spectrum zoom (0.14.0, never on a real scope) | a steady signal of 1 to 50 MHz into CH1; Apps → Spectrum → Screen: Spectrum, **Auto**, then the time base knob to the right step by step; **Auto** twice for the harmonics | the RBW in the header gets smaller at each step, the line stays in the middle and gets thinner; H1 is on the signal, H2, H3 … on its multiples. Report span, RBW and the reading time of each step: the times were never measured on a scope |
| Spectrum analyzer | the generator's 1 kHz square wave, or the compensation output, into CH1; Utility → Apps → Spectrum: each Screen in turn, then Off ([SPECTRUM_KNOWN_LIMITATIONS.md](SPECTRUM_KNOWN_LIMITATIONS.md)) | a line at 1 kHz and at its odd multiples, the third 9.5 dB below the first; after Off the waves are back with the time base you had. Report the output of `dsomod bench spectrum` and `dsomod spectrum bench` |
| Bode plot | generator → R → C to ground, CH1 at the generator, CH2 across C. For example 1.6 kΩ and 100 nF, so fc ≈ 1 kHz. Then Wave Gen → Bode Plot ([BODE.md](BODE.md)) | about −3 dB and −45° near fc; the gain falls by about 20 dB per decade above it |
| LCR meter (new; Channels, Open, one capacitor and one coil done on a real scope) | [METER.md](METER.md#a-first-measurement): Channels, then Open and Short with 1 kΩ, then a 100 nF film capacitor and a resistor that a multimeter knows | within the estimated error on the screen. After Close every setting is as before, Gen Out too. Report the table of Channels, the readings with the parts' values, and which cables |
| Impedance (0.14.0, never on a real scope) | [METER.md](METER.md#a-first-graph): after Channels, Open and Short: the 100 nF capacitor from 100 Hz to 10 MHz, then a coil, and a crystal between 1 and 10 MHz if you have one, with Zoom In twice | the capacitor's line falls evenly, its values agree with the LCR meter's at 1, 10 and 100 kHz; the crystal's series resonance is within 0.1 % of what is printed on it. Report the seconds that the last line names, and the CSV file |
| Part Tester (0.14.0, never on a real scope) | [METER.md](METER.md#parts-with-two-leads): a resistor, a capacitor, a silicon diode both ways round, a red and a blue LED, a low zener; then an NPN and a PNP transistor with the [transistor steps](METER.md#transistors) | each named within 10 s, the anode on the right side, Vf within 30 mV of a multimeter's diode test; the pins as in the data sheet. Report what was in and what the screen said |
| Voltmeter (new, nothing measured on a real scope yet) | [METER.md](METER.md#voltmeter): Zero, then a battery and a multimeter beside it | within 1 % after Gain, within 3 % and a tenth of a division before it |
| SDR (0.15.0; FM radio done on 2026-12-20, the rest is open) | a metre of wire in CH1, 1X; [SDR.md](SDR.md#the-first-station-step-by-step): Utility → Apps → SDR, FM Radio; the web page → SDR → Play | the strongest local station within 10 s, speech or music in each piece, the station's name after a few; after Close every setting as before |
| RTL-SDR (0.16.0; FM radio done on 2026-12-23) | an RTL-SDR stick with its antenna; [RTLSDR.md](RTLSDR.md#plug-it-in). First [`dsomod rtl test wait`](RTLSDR.md#dsomod-rtl-test): how much of the samples came at 960,000 a second, and how busy the processor is. Then the screen, FM Radio, Gen Sound | 99 % or more, no bad blocks; the station's name after some seconds; `gapless` without gaps for minutes |
| Arbitrary waveforms | Wave Gen → Arb Slot, Arb Shape; CH1 to Arb ([AWG.md](AWG.md)) | the generator plays the shape, and CH1 shows it |

Writing a slot replaces the waveform that was in it. The backup holds the old ones in
`fs_dso.tar.gz`.

### 1.9 The trigger additions

See [TRIGGER.md](TRIGGER.md).

- **Pattern codes:** Trigger → Pattern → CH1 Code, CH2 Code. Try R, F and D with two
  square waves.
  - **Report:** whether the scope triggers on them. Nobody knows yet whether the FPGA
    acts on R, F and D.
- **Qualify:**
  - **Do:** set up the manual cursors' box, then Trigger → Qualify → Zone In.
  - **Pass:** it stops on a capture whose trace enters the box.
  - **Report:** the time per try at 4K.
- **On V/div:**
  - **Do:** the trigger test in [TRIGGER.md](TRIGGER.md#a-test-on-the-real-scope) again,
    with Trigger → On V/div at Fix Band (the default), then at Keep Volts.
  - **Pass:** with Fix Band, step 3 locks without touching the level knob. With Keep
    Volts, step 4 ends at 20 mV again.
  - **Report:** both, and whether the level marker and readout agree after each step.
- **Auto Level, Sensitivity** ([TRIGGER.md](TRIGGER.md#auto-level)):
  - **Do:** a sine, two divisions high, trigger on it in Auto. Turn the level out of the
    signal: the trace wanders. Trigger → Auto Level → On. Then Auto Level → Off, a sine less
    than a division high at 20 mV/div, the level in its middle, Sensitivity Normal, High,
    Noise Rej.
  - **Pass:** with Auto Level the trace locks within about 2 s and the level is in the middle
    of the signal; it stays alone while you turn it and in Normal mode. High locks the small
    sine where Normal does not.
  - **Report:** how it behaves at 20 Hz and 1 Hz, and with nothing connected (the level must
    not move by itself).
- **Horizontal jitter** ([TRIGGER.md](TRIGGER.md#measuring-it-dsomod-segments-jitter)):
  - **Do:** a sine from an external generator (not the scope's own) on CH1, a few
    divisions high, 4K memory, a fast time base (for example 50 ns/div). Edge trigger,
    rising, the level in the middle of the sine. On the console: `dsomod segments run 50`,
    then `dsomod segments jitter`. Its output gives the sample rate; a sine
    whose period spans 20 to 50 samples is best (20 to 50 MHz at 1 GSa/s), a slower one
    works with more noise. Again at 2 or 3 other time bases.
  - **Pass:** it prints a spread for 50 records (or says which were skipped and why).
  - **Report:** the whole output at each time base, with the time base and the generator's
    frequency. About 1 sample peak to peak (0.29 rms) means the trigger is placed to the
    sample; the emulator gives 0, which says nothing about the scope. Done on a DSO2D15: 0.86 and 1.00
    ([TRIGGER.md](TRIGGER.md#horizontal-jitter)); other models are still open.

### 1.10 The experimental features

**Do:** turn on one feature at a time (dsomod menu → Tools → Features), try it as
[EXPERIMENTAL.md](EXPERIMENTAL.md) describes, and turn it off again.

The features that do not need the network:

- `AUDIO` (Save WAV);
- `CURVE` (curve tracer, D models; a diode and a resistor);
- `SEGMENTS` (Acquire → Segments);
- `EXT` (an ESP32 or RP2040 module, [EXT_MODULE.md](EXT_MODULE.md));
- `PLUGINS` ([PLUGINS.md](PLUGINS.md)).

- **Pass:** each feature does what its section says, and phoenix keeps working with it on.
- **Report:** the dead time between Segments' records; the emulator gave 0.7–2.0 s at 4K.

### 1.11 The logic analyzer

See [LOGIC_ANALYZER.md](LOGIC_ANALYZER.md).

- **Do:**
  - Plug the FX2 analyzer into the front port, and connect a known signal to D0, for
    example the probe calibration output or the generator.
  - Decode → Logic Analyzer: capture at 1 MHz and at 4 MHz; decode UART, I2C or SPI if
    you have a source; Save to USB.
  - Set Buffer to 10M and to max, capture at 1 MHz, and go through it with F1 to F5 and F6.
  - After 0.20.0: run Speed Test with Buffer at 1M and at max, then `dsomod la speed` in the Terminal.
  - Then show the D0–D7 lanes in the wave area.
- **Pass:**
  - the capture shows the signal at the right frequency;
  - the decoded bytes are right;
  - the `.sr` file opens in PulseView;
  - the lanes follow the scope's time base.
- **Report:**
  - the highest rate that works on the front port, with 100k samples and with 10M;
  - what `dsomod la speed` prints (after 0.20.0), and which of the two messages came when samples were lost;
  - the size that `max` shows, and how long decoding takes then;
  - EXT sync (experimental: a wire from the analyzer's PA1 to EXT): whether the lanes
    line up with CH1.

### 1.12 USB keyboard, mouse and the back port

- **Do:** see [USB_INPUT.md](USB_INPUT.md). Plug a keyboard and a mouse into the front
  port. Then try dsomod menu → Tools → Back USB port: USBTMC only, then back to the
  serial console. From 0.14.0: move the mouse over the normal screen, each menu and
  dsomod's screens, click and turn its wheel as in the [guide](guides/mouse.md#the-mouse-step-by-step),
  with the logic analyzer on the same hub too. From 0.11.0 also Ctrl+Alt+T ([TERMINAL.md](TERMINAL.md)): type `ls`, open
  `dsomod top`, leave with `q` and `exit`.
- **Pass:**
  - the keys work the front panel;
  - the pointer follows the mouse without a noticeable delay, does not flicker and leaves nothing
    behind where it was; the captures a second in `/tmp/dsomod-pace.stats` are about the same with
    and without a mouse;
  - the Terminal shows what you type without a noticeable delay, phoenix comes back after
    `exit`, and the keys work the panel again;
  - a PC sees each mode of the back port.

### 1.13 The quicker drawing, smoothing and the 500 MHz range (from 0.12.0)

dsomod now drives the FPGA's chip select itself, with shorter pauses between two transfers
than phoenix had. The emulator cannot show whether a relay, a DAC or the ADC needs more.

- **Do, the front end:** compensation output on CH1. Turn V/div through all steps and back,
  quickly and slowly; AC, DC and GND; the vertical position from edge to edge; the 20 MHz
  limit; the same on CH2. Then the signal generator (D models): shape, frequency, amplitude.
- **Do, the picture:** open and close every menu, a list (Display → Theme), the help; watch
  the clock and the network symbol for a minute.
- **Do, the new items:** CH1 → page 2 → Smooth, Level and Spikes; Apps → Spectrum → Range
  500 MHz with CH2 on, then back, then Screen: Off.
- **Measure:** `dsomod bench now 20` over SSH with the web page closed, with your usual
  theme.
- **Pass:**
  - every V/div step clicks and reads as before the update, no step is left out, and the
    offset follows the knob; `dsomod report` says `gpio on`;
  - nothing of a closed menu or list stays on the screen, and nothing is missing;
  - the corner of the wave area says what is smoothed; with Range 500 MHz CH2 goes off and
    Span says 500 MHz; after Off CH2 and the time base are back.
- **If a range or an offset is wrong:** `dsomod report`, note the step, and go back to
  0.11.0. Nothing is written to the calibration by any of this.

### 1.14 Uninstall and install again

This proves that the way back works before the kernel is touched.

- **Do:** install `dso3kb_dsomod_uninstall.upk`, use the scope a little, then install the
  main package again.
- **Pass:**
  - after the uninstall, the scope looks and works stock, and no dsomod item is left;
  - after the new install, 1.1 passes again.

## Stage 2: the kernel packages

The network kernel is the most dangerous step of all. If the scope does not boot after it,
the way back needs the UART or FEL.

**Read first:**

- the README's warnings;
- [kernel.md](kernel.md);
- [RECOVERY.md: Booting the kept kernel](RECOVERY.md#booting-the-kept-kernel).

On a scope with the GD5F1GQ5 flash chip, never write an older kernel such as #127.

**Back up first:**

- stage 0's backup, with `mtd3_kernel.bin`, on the PC;
- the stick in the scope (the package refuses to run without one).

### 2.1 The network kernel

- **Do:** install `dso3kb_dsomod_kernel_net.upk`.
- **Pass:**
  - the screen and `dsomod_kernel.log` say `OK - network kernel installed`;
  - `dsomod_backup/kernel/<serial>_<date>_kernel.uImage` is on the stick. Copy it to the
    PC;
  - the scope reboots, and phoenix starts.
- **If it says `CRITICAL`, do not switch the scope off.** Follow the table in
  [kernel.md](kernel.md).

### 2.2 Cold starts

- **Do:** switch the scope off and on five times, with a minute off each time.
- **Pass:** every start reaches phoenix.

### 2.3 The network and its security

See [NETWORK.md](../workspace/custom_fw/docs/NETWORK.md) and [SECURITY.md](SECURITY.md).

**Do:** put `dsomod_wifi.txt` on the stick, as the README shows. Then try:

- WiFi, and USB Ethernet if you have an adapter;
- the web page, which asks for a new password at the first login;
- SSH;
- SCPI on port 5025, with Utility → System → SCPI Lock;
- `NET_ALLOW`, from an allowed PC and from one that is not allowed;
- the `.local` name (mDNS);
- the clock after a restart with the network up, nothing pressed; Utility → System → Zone East/West;
  Utility → System → Time Sync;
- `HTTPS=1`;
- `MODE=ap`.

**Pass:**

- each works as its section says;
- a PC outside `NET_ALLOW` gets no answer;
- the web page refuses wrong passwords and slows down after five of them.

### 2.4 The web page and the network features

**Do:** see [WEB_ANALYZER.md](WEB_ANALYZER.md), [WEB_API.md](WEB_API.md) and the
[Python SDK](../workspace/sdk/python/README.md). Try:

- the live screen and keys;
- Analyzer (the record);
- Arb (D models);
- Logic (with the FX2 analyzer);
- Logger;
- `/api/wave` from the SDK;
- Terminal (0.11.0): `dsomod top` with the live screen open and closed (what the page costs);
- Utility → System → Web Server: off, then on.

Then the experimental features that need the network: `SDR` and `TV` (web Analyzer), the
several-scopes script, and `MQTT` with a broker on the network ([MQTT.md](MQTT.md):
`TOPIC/meas` matches the screen; Utility → System → MQTT Info).

**Pass:**

- the Analyzer shows the same record as the screen;
- the Arb editor writes a slot that the generator plays;
- the SDK reads a record.

### 2.5 Network over the back USB port

- **Do:** set `USB_NET=ecm` (or `rndis` for Windows). This turns the USB console off.
- **Pass:** the PC gets a network interface and reaches the web page through it.

### 2.6 The firewall kernel (optional)

This package has been tested in the emulator only.

- **Do:** install `dso3kb_dsomod_kernel_fw.upk`, then set `FIREWALL=1`
  ([kernel.md](kernel.md#the-firewall-kernel), [SECURITY.md](SECURITY.md#the-firewall)).
- **Pass:**
  - `dsomod-firewall status` lists the rules;
  - from the PC, a port that is not allowed gets no answer;
  - SSH stops answering after about 6 quick connections;
  - an RTL8188EU dongle, if you have one, connects.

### 2.7 Back to the stock kernel

- **Do:** install `dso3kb_dsomod_kernel_stock.upk`.
- **Pass:**
  - the scope starts with its original kernel;
  - Net Info says "No TCP/IP in this kernel" again.

After that, install the network kernel again if you want it.

## Stage 3: calibration, the EEPROM, the root file system, overclocking

### 3.1 Restore, checking only

See [RESTORE.md](RESTORE.md).

- **Do:** install `dso3kb_dsomod_restore.upk`, or dsomod menu → Tools → Restore from USB
  backup.
- **Pass:**
  - the first run changes nothing;
  - it writes `dsomod_restore_plan.txt` and `dsomod_restore.txt` to the stick;
  - the plan finds your backup and agrees with the scope.

### 3.2 Restore one small part

- **Do:** in `dsomod_restore.txt`, set `RESTORE=settings`. Run it once with
  `DRYRUN=yes`, then without.
- **Pass:**
  - the present state goes to `dsomod_backup/<serial>_<date>_prerestore/`;
  - the settings are as they were in the backup;
  - the scope works.

Restore the identity, calibration, EEPROM, root file system, device tree or kernel only
when you need to.

### 3.3 Generator calibration (D models)

Do this only if the generator's output is wrong.

- **Do:** follow [GENCAL.md](GENCAL.md).
- **Pass:**
  - the package saves the present calibration first;
  - afterwards the output amplitude and offset are right, measured on CH1.

### 3.4 The USB fix

Do this only on a scope that does not see a stick until you press Update.

- **Do:** install `dso3kb_dsomod_usbfix.upk`
  ([COMMUNITY_MODS.md](COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090)).
- **Pass:**
  - the stick is seen at once after the next start;
  - `ACTION=undo` puts phoenix's file back.

### 3.5 Overclocking

Do this last. Read the
[safe limits](OVERCLOCKING.md#overclocking-safe-limits) first.

- **Do:**
  - Raise the CPU one step at a time, up to 648 MHz at most. Leave the RAM at stock.
    The profiles mild (552 MHz) and strong (648 MHz) are two of these steps.
  - At each step: **Apply now**, then **Stability test (60 s)**, then use the scope for a
    while, as in 1.3.
  - Then **Save + enable at boot**, and keep the scope on for 10 minutes in each of the
    next 3 starts.
- **Pass:**
  - no freeze;
  - the stability test passes;
  - the measurements of a known signal are the same as at stock;
  - after the 3 trial starts, the Overclock page shows **confirmed**.
- **The failsafe:** in a trial start, a failed test, a crash or a power-off within
  10 minutes turns overclocking off, and the Overclock page shows why. Check it once:
  switch the scope off during a trial start; at the next start the page must show
  **Turned off by the failsafe** and the stock clocks.

## What to report

For each step:

- pass or fail, and what you saw;
- the dsomod version (shown in the dsomod menu's title bar);
- the model;
- which kernel package is installed;
- the output of `dsomod report` (or the Tools → Boot report screen);
- the logs of a failed step, with the serial number removed.

Open questions that only a real scope can answer:

- whether a key held from power-on is seen at the boot menu (1.2);
- whether the pattern codes R, F and D trigger (1.9);
- whether On V/div's band makes a hand-made setup lock after a V/div step (1.9);
- whether scopes other than the one measured have the same movement of the sampling clock, ±0.26 ns at
  about 1.48 MHz ([TRIGGER.md](TRIGGER.md#what-is-left-the-scopes-clock));
- whether CH1 and CH2 pass high frequencies alike: on the DSO2D15 measured, CH2 passes about half of what CH1
  does at 150 MHz ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#what-the-hardware-does));
- whether one channel really samples at 1 GSa/s (1.5, `dsomod_rate.py`), which tests whether the
  ADC interleaves as the FPGA asks, and how well its two converters match;
- the theme and renderer timings, and the empty record bar after a restart (1.7);
- the dead time of Segments and Qualify (1.9, 1.10);
- the logic analyzer's highest rate, and EXT sync (1.11);
- cold starts with the network kernel on each flash chip (2.2);
- the firewall kernel and the RTL8188EU dongle (2.6).
- the stock trigger, fast knobs and the generator at power-on (0.3).
