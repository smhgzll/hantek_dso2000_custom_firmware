# Experimental features

Phase 7 of the [roadmap](ROADMAP.md) looks at what this scope's hardware allows beyond a
scope: audio analysis, SDR, analog TV, a curve tracer, extra hardware on the USB port,
several scopes together, segmented memory, plugins. What turned out to be possible is
added as an **experimental feature**. This page explains how to turn one on, what was
found possible and what not (and why), and how each feature works.

Status: **every feature here was tested in the suniv emulator only, not on a real scope.**
The emulator's front end gives ideal test signals. Its FPGA model gives every memory
depth (4K to 8M points) since 0.9.0, but the features here were tested with 4K records
unless their section says otherwise ([emulator.md](emulator.md)).

## Turning a feature on

Every experimental feature is **off** until you turn it on. While it is off, its menu
items and web panels are not shown, and nothing of it runs. The spectrum analyzer
(`SPECTRUM`) is in the same list but is not an experiment any more: it is **on** until you
turn it off ([SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md)).

Turn one on or off in any of these places:

* dsomod menu (hold Menu) → **Tools → Features**: one line per feature, On or Off.
  V0 push toggles the line under the cursor. Below the list: where the feature shows.
  Leaving the dsomod menu starts phoenix again, so the menus change at once.
* The web page: **Info → Features**: a checkbox per feature. The web page
  shows or hides the feature's panels at once. The scope's menus change at phoenix's next
  start: **Restart the scope app** on the same card does it.
* The console: `dsomod feature` lists them, `dsomod feature on NAME` and
  `dsomod feature off NAME` change one, then `dsomod phoenix-restart`.

The flags are kept in `/etc/dsomod/features.conf` as `FEATURE_NAME=1`. A flag that is not
there is read from `/etc/dsomod/dsomod.conf`, so a line put there by hand also works.
Uninstalling dsomod removes both files with `/etc/dsomod`.

| Name | Feature | Where it shows |
|---|---|---|
| `AUDIO` | [Audio analyzer](#audio-analyzer) | Save/Recall → Save WAV; web Analyzer → Audio |
| `SDR` | [SDR receiver](#sdr) | web Analyzer → SDR, under the FFT |
| `CURVE` | [Curve tracer](#curve-tracer) | Wave Gen → Curve Tracer, Curve R (page 4; D models) |
| `SEGMENTS` | [Segmented memory](#segmented-memory) | Acquire → Segments; web Analyzer → Segments |
| `TV` | [Analog TV](#analog-tv) | web Analyzer → TV, under the FFT |
| `EXT` | [External module](#external-module) | Utility → System → Ext Module; web Info → External module |
| `MQTT` | [MQTT client](MQTT.md) | Utility → System → MQTT, MQTT Info; `dsomod_mqtt.txt` on a USB stick; needs the network mod |
| `PLUGINS` | [Plugins](#plugins) | the plugins' own items; Measure → Plugin Meas (page 3); dsomod menu → Tools → Plugins; web Info → Plugins, Analyzer → Plugins |

For developers:
* The list is `g_features` in
  [`features.c`](../workspace/custom_fw/src/dsomod/features.c).
* A native menu item is shown only while its flag is on when its `menu.d` block has
  `feature = NAME` ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#adding-an-item)).
* A web page element with `data-feat="NAME"` is shown only while the flag is on.
* `GET /api/features` lists them; `POST /api/features` with `name=NAME&on=0|1` changes
  one; `GET /api/status` has `"features"`, the names of those that are on
  ([WEB_API.md](WEB_API.md#experimental-features-apifeatures)).

## What the hardware allows

The scope digitizes two channels with an 8-bit ADC into a record of up to 4M points per
channel. The
record is read out over phoenix's SCPI path between acquisitions
([QUICK_FETCH.md](QUICK_FETCH.md)). These facts decide most of what follows:

* **Nothing is continuous.** A record is a short burst: 4K points at 1 GSa/s is 4 µs, and
  4M points at 1 MSa/s is 4 s. Reading it takes time while the scope does not acquire.
  So nothing that needs an unbroken signal (listening to a radio, watching TV, streaming
  audio) can work live. Analysing one record at a time works.
* **8 bits.** At most about 50 dB signal-to-noise. Audio measurements are limited to that
  (a sound card has 16 bits or more).
* **A slow CPU without an FPU** (408 MHz ARM926, soft float). Heavy signal processing
  belongs in the browser or on a PC, not on the scope.
* **One USB host port** (the front one) with 5 endpoints each way, programmed I/O, a few
  Mbit/s ([adding-drivers.md](adding-drivers.md#before-you-start)).
* **No USB serial, USB audio or audio gadget drivers** in either kernel. Adding a driver
  means a new kernel, which only a separate, manually installed package may write
  ([kernel.md](kernel.md)). A device can still be driven from user space through usbfs,
  as the logic analyzer and the [external module](#external-module) are.

| Item | Possible? | What dsomod does |
|---|---|---|
| Audio analyzer | yes, from records | done: [AUDIO](#audio-analyzer) |
| USB audio | as a USB sound card: only with a kernel package; as an audio stream from the scope: no | not done; see [USB audio](#usb-audio) |
| SDR | offline, on one record | done: [SDR](#sdr) |
| Analog TV | offline, one composite video frame from one record, black and white | done: [TV](#analog-tv) |
| Curve tracer | yes, with the generator (D models) and a resistor | done: [Curve tracer](#curve-tracer) |
| Segmented memory | in software: one record per trigger, with dead time between them | done: [SEGMENTS](#segmented-memory) |
| External ESP32 / RP2040 | yes, over TCP, or USB driven from user space (CDC-ACM and FTDI) | done: [EXT](#external-module), reference firmware and a simulator |
| Several scopes | yes, from a PC, without a shared clock | done: [SDK tool](#several-scopes), no flag (nothing runs on the scope) |
| Plugin platform | yes: separate programs and page scripts, run with full rights | done: [PLUGINS](#plugins), two examples |

### USB audio

Two meanings, neither done:

* **The scope as a USB sound card** (a PC records the scope's channels as audio): needs
  the audio gadget driver (`USB_F_UAC1/2`), which neither kernel has. Even with it, the
  channels come in records with gaps between them, not as a stream. And the back port's
  controller already cannot serve the USB console and the network together
  ([NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#network-over-the-back-usb-port-phase-3-050-not-tested-with-a-pc)),
  so audio would have to replace one of them. Not worth a kernel package.
* **A USB sound card on the scope's front port** (a 16-bit input and a clean generator
  for audio measurements): needs `snd-usb-audio`, which the kernels do not build. It
  could be built as a module of the network kernel like the WiFi drivers
  ([adding-drivers.md](adding-drivers.md)), but whether the front port's controller
  keeps up with isochronous audio transfers is not known, and the emulator cannot test a
  recording device (QEMU's `usb-audio` only plays). Left for later.

The [audio analyzer](#audio-analyzer) works from the scope's own records instead.

## Audio analyzer

Feature `AUDIO`. Two parts:

**Save/Recall → Save WAV** writes the record to the USB stick as a WAV file,
`dsomod_audio_NNN.wav`, to listen to or to open in an audio editor:
* 16-bit PCM at the record's sample rate. CH1 is the left channel and CH2 the right; a
  channel that is off is left out.
* One division is 3200 counts (an ADC step is 128 counts), so full scale is ±10.24
  divisions. The file's comment (`LIST/INFO/ICMT`) gives each channel's V/div.
* `dsomod wave --wav FILE` and `dsomod wave --wav --usb` do the same from the console.

**Web page: Analyzer → Audio** (next to Values and Virtual) analyses the samples in view:

| Value | How |
|---|---|
| Level | rms of the samples (with DC), also in dBV and dBu |
| Fundamental, Frequency | the strongest peak of the spectrum, its power and its frequency (interpolated) |
| DC, Peak, Crest factor | mean; largest absolute deviation from it; peak / rms |
| THD | the harmonics H2–H10 below half the sample rate against the fundamental, in % and dB |
| THD+N, SNR, SINAD | everything but DC and the fundamental, against the fundamental; the noise is what is left without the harmonics |
| ENOB | (SINAD − 1.76) / 6.02 |
| H2–H5 | each harmonic in dBc |
| CH2 against CH1 | level difference, phase at the fundamental, correlation |

The spectrum is a 4-term Blackman-Harris FFT of up to 262,144 samples, zero-padded to a
power of two. Each line's power is summed over the window's main lobe. The window's own
floor is about 87 dB down, so SNR and SINAD above about 80 dB cannot be measured, which
an 8-bit record never reaches anyway. The view must hold at least about 10 periods of
the fundamental; with fewer, the pane says how many are needed. The WAV button saves the
samples in view in the same format as Save WAV.

Tested in the emulator (1 kHz from the generator, CH2 through the emulator's RC low-pass
at 1 kHz, 1 V/div, 250 kSa/s):

| Signal | Result | Expected |
|---|---|---|
| Sine, 1.52 Vpp, CH1 | 536 mV rms, 1.000 kHz, THD 0.37 % (odd harmonics of the 8-bit steps, about −52 dBc), ENOB 5.3 bits | about 38 ADC codes are used at 1 V/div, so a few bits only |
| Sine, CH2 against CH1 | −3.04 dB, −45.1°, correlation 0.705 | RC at its corner: −3.01 dB, −45°, cos 45° = 0.707 |
| Triangle, CH1 | THD 12.1 %, H3 −19.0 dBc, H5 −27.8 dBc | −19.08 and −27.96 dBc |
| Triangle, CH2 | H3 −26.2 dBc | the RC takes 7.0 dB more off H3: −26.1 dBc |
| Save WAV | 2 channels, 250 kHz, 4000 frames, ±2432 counts (1.52 Vpp at 1 V/div), comment with the V/div | |

`make test-web` checks the analysis with synthetic signals: a pure sine, 10 % THD,
a known noise level, an 8-bit sine (ENOB 8.0), a record that is not a power of two long,
too few periods, two channels 6 dB and 30° apart, and the WAV layout.

Not done: a frequency sweep (that is [Bode Plot](BODE.md)), weighting filters (A, C),
averaging over several records.

## SDR

(Since 0.15.0 there is a [receiver in Utility → Apps](SDR.md) that tunes by itself and needs no feature flag. This one works on a record that you have taken.)

Feature `SDR`. The web page's Analyzer gets an **SDR** row under the FFT: a receiver for
AM, FM and single side band (USB, LSB) that works on the samples in view of one record.

It is not a live radio. A record holds a few milliseconds of signal at the rates that
radio needs (4M points at 250 MSa/s is 16 ms), and the scope does not acquire while the
record is read. So each record is demodulated on its own: you see and hear what was on
the air during that record, as often as you read one. There is no antenna input or
preamplifier: the signal must reach the 8-bit ADC at a few divisions to be demodulated
with little noise, which means a signal generator, a test transmitter or a strong local
source, not a weak station off an antenna. The front end's bandwidth and the sample rate
limit the frequency: below half the sample rate, and below the model's bandwidth.

**Use:**
1. Read a record whose sample rate is at least 2.5 times the frequency to receive, and
   which holds the samples, not a min/max overview (Samples: up to 1M, or zoom in).
2. Pick the source (CH1 or CH2), type the frequency (`455k`, `10.7M`) or click the FFT:
   a click tunes to the nearest peak, **Peak** to the strongest one. The FFT shows the
   tuned band in orange.
3. Pick the bandwidth and the mode. AM and FM take the band around the frequency, USB
   the band above it, LSB the band below it.

The row then shows what was measured:

| Mode | Values |
|---|---|
| AM | carrier level (rms), modulation depth (from the 1st and 99th percentiles of the envelope) |
| FM | carrier frequency and peak deviation. With one modulating tone: the mean frequency over whole periods of the tone and the tone's peak, so the result does not depend on where the record cuts the tone; otherwise the middle and half the width of the frequency's range (0.5th to 99.5th percentile) |
| USB, LSB | level of the demodulated signal (rms) |
| all | the strongest tone of the demodulated signal and its THD, when there are at least 256 samples; how many samples, at what rate, how long |

The plot shows the tuned band as a spectrogram (frequency across, time down; the band's
edges in orange) and the demodulated signal under it. **Play** plays the demodulated
signal (resampled to 48 kHz when its rate is outside 8–96 kHz; **loop** repeats it).
**WAV** saves it as a 16-bit mono WAV file. **I/Q** saves the tuned band as a 16-bit
stereo WAV file, I left and Q right, at the band's sample rate. Its name ends in
`_<centre>Hz_IQ.wav` and its comment gives the centre, the rate and the volts per count.

**How it works** (`sdrDdc`, `sdrDemod`, `sdrRun` in the page): the samples are multiplied by
a complex oscillator at the frequency (the middle of the side band for USB and LSB),
low-passed to half the bandwidth by a Blackman-windowed sinc of 32 × D + 1 taps (shorter
when the view is short) and every D-th sample is kept, D being the largest that keeps the
new rate at least twice the bandwidth. AM is the magnitude of the result, FM the phase
difference of successive samples, USB and LSB the real part after shifting the side band
back. Everything runs in the browser: 4M samples take about one second on a desktop PC.

Tested in the emulator: CH1 from the generator playing an arbitrary waveform that holds
a modulated carrier, 1 ms/div, 4K memory, 250 kSa/s:

| Signal in ARB3 | Settings | Result | Expected |
|---|---|---|---|
| AM: 50 carrier periods per table, depth 0.5, generator 1 kHz, 1.52 Vpp | 50 kHz, 10 kHz, AM | carrier 354 mV rms, depth 50.0 %, tone 1 kHz (THD 0.7 %) | 358 mV, 50 %, 1 kHz |
| FM: 50 carrier periods, β = 5, 1 kHz | 48, 50 and 52 kHz, 30 kHz, FM | carrier 50.001 kHz, deviation ±5 kHz, tone 1 kHz, the same at all three settings | 50 kHz, ±5 kHz |
| Two tones, 103 and 99 periods (the second at half amplitude), 500 Hz | 50 kHz, 3 kHz, USB / LSB | 354 mV / 176 mV rms; the other tone outside the band in the spectrogram | 358 mV, 179 mV |
| the same | WAV, I/Q | mono 20,833 Hz and stereo 20,833 Hz files, 302 frames, comments as above | |

With 4K records only 74 samples are left at 3 kHz bandwidth: too few for the tone
analysis, which needs 256. `make test-web` checks the receiver with synthetic signals at
1 MSa/s: AM depth and carrier, FM deviation and offset (also tuned 2 kHz off, and from an
8-bit record as the emulator makes it), USB and LSB tones, the other side band at least
60 dB down (79 dB measured), the spectrogram, the resampler.

Not done: continuous reception (the nearest is the Analyzer's Auto read every 2 s: the
SDR row follows each record), a squelch, noise reduction, digital modes.

## Curve tracer

Feature `CURVE`, D models (it needs the signal generator; on a C model `dsomod curve`
refuses at once). **Wave Gen → Curve Tracer**
(page 4) draws the current through a part against the voltage across it, in the wave
area, live. It is meant for diodes, LEDs, Zener diodes below the generator's voltage,
transistor junctions and resistors.

**Wiring:** one resistor R and the part in series between the generator and ground:

```text
generator ──┬── part ──┬── R ── ground
            CH1        CH2
```

The voltage across the part is CH1 − CH2, its current CH2 / R. Set **Curve R** to the
resistor you used: 100 Ω (the first choice), 1 kΩ, 10 kΩ or 10 Ω. The value must be
right: the current is computed from it. The resistor limits the current to about the
generator's peak voltage / R, so choose it for the current the part can take. Both
probes at 1×, or set the probe factor in the channel menu (it is read).

**Use:** set the generator's amplitude and offset in Wave Gen first: they set the
voltage range (a 3 Vpp sine sweeps from −1.5 V to +1.5 V; an offset moves the range). Then
Curve Tracer → On. The curve tracer:
* sets the generator to a 100 Hz sine and turns it on, the time base to 2 ms/div with 4K
  memory, both channels on, DC coupled, offsets 0, the trigger on CH1;
* sets each channel's V/div so its signal fills 2 to 7 divisions without clipping;
* about every 1.5 s, reads the record and draws the curve: the samples of the rising half
  of the sine in cyan, of the falling half in orange (they differ where the part stores
  charge, a capacitor for instance), each averaged in 100 voltage bins;
* writes above the plot the voltage and current ranges and either the resistance (when
  a straight line fits with R² above 0.998) or the voltage at which the current reaches
  1 mA (or a tenth of its peak when that is below 2 mA), forward and reverse.

Curve Tracer → Off puts every setting back as it was. With a USB stick in, the last
curve goes to `dsomod_curve_NNN.csv` (voltage, current, half). Bode Plot and the curve
tracer share the generator and the plot area: Bode Plot refuses to start while the curve
tracer runs, and the curve tracer takes the plot of a finished sweep away.

Console: `dsomod curve start|stop|status`, `dsomod curve r OHMS`,
`dsomod curve run [-r OHMS] [-n COUNT] [-o FILE.csv]` (in the foreground; three curves by
default, then the settings go back).

**Limits:** the generator's amplitude limits the voltage (a few volts, no Zener diodes
above that); its output current limits the current; an 8-bit channel gives a current
step of V/div / 25 / R (with CH2 at 200 mV/div and 100 Ω, 80 µA), so small currents
(leakage, the reverse direction) read 0. 100 Hz is slow enough for most parts; the
curve of a part that stores much charge opens into a loop.

Tested in the emulator (`DUT_FC=1000 DUT_DIODE=100`: a silicon diode, Is 1e-14 A, n 1,
in series with 100 Ω; [emulator.md](emulator.md)), generator 3 Vpp:

| Setting | Result | Expected (the model) |
|---|---|---|
| R 100 Ω (`dsomod curve run`) | V −1.48 … +0.728 V, I 0 … 7.92 mA, 1 mA at +0.649 V | 1 mA at 0.655 V; peak current (1.5 − 0.71) V / 100 Ω ≈ 7.9 mA |
| R 1 kΩ, the model's resistor at 1 kΩ | I 0 … 848 µA, 84.8 µA at +0.582 V | peak 849.5 µA, 0.591 V at 84.8 µA (CH1 steps are 40 mV at 1 V/div) |
| R 1 kΩ, the model's resistor still 100 Ω | the current a tenth of the truth | Curve R must match the resistor |
| From the menu: On, Off | the plot as above; CH2 went to 200 mV/div; Off put back ARB2, 1 kHz, 1 ms/div, CH2 1 V/div and wrote `dsomod_curve_001.csv` (118 rows) | |

Not tested: a real part on a real scope; the generator's real output limits. Not done:
a step generator for transistor families (the generator has one output), a pulsed
measurement, Zener voltages above the generator's range.

## Segmented memory

Feature `SEGMENTS`. **Acquire → Segments** keeps a series of records, one per trigger,
each with the time it came. Use it for events that come now and then (a glitch, a burst,
a start-up): the scope keeps every one of them, not only the last.

**How it works.** The scope has no segmented memory in its FPGA (nothing in phoenix or
its SCPI commands points to one). So dsomod does it in software:
1. It sets the trigger sweep to Normal and waits until phoenix has applied it (phoenix
   answers before it applies it, and applying it would undo a Single pressed at once).
2. It presses **Single** (as the front panel key does) and waits until phoenix has
   stopped: a trigger came and the record is complete. phoenix sometimes drops the
   press. While a Single waits, phoenix's sweep reads SINGle. A press that shows
   neither that nor a stop within 2.5 s is made again, 3 presses at most (the same
   code as Trigger → Qualify, [TRIGGER.md](TRIGGER.md#qualify-a-software-qualified-capture-trigger--qualify)).
3. It reads the record (as Quick Fetch does) and keeps it in `/tmp/dsomod-seg/`, with
   the time and each channel's lowest and highest voltage.
4. Again, until it has as many as asked for.

Then it puts the trigger sweep back and, if the scope was running, starts it again.

**Dead time:** between two records the scope does not capture. Reading a record and
pressing Single again takes time, so an event that comes during that time is lost. The
table's **Gap** column shows the time between records. In the emulator it was 0.7–2.0 s
with 4K memory and 2.4–3.5 s with 40K. The time of a record is when dsomod read it,
not the trigger's own time: about 0.1 s later.

**Use:** set up the trigger for the event (level, edge, the channel), with 4K or 40K
memory. Then Acquire → **Segments** → 10, 50, 100 or 500. The scope shows
"Segments N/M" at the top of the wave area while it captures, with the mean gap. A press
on the item while it captures stops it; it then keeps what it has. At the end:
* the item goes back to Off;
* with a USB stick in, the records go to `dsomod_seg_NNN/` on it: `001.bin`, `002.bin`, ...
  (phoenix's own record files: [QUICK_FETCH.md](QUICK_FETCH.md#file-format);
  [`dsomod_wave.py`](../workspace/tools/dsomod_wave.py) turns one into CSV) and
  `times.csv`.

A new capture replaces the records of the last one in `/tmp/dsomod-seg/`. They are kept
until the scope is turned off (the stick keeps its copy).

**On the web page:** Analyzer → **Segments** (on the right) starts and stops a capture
and lists the records: time from the first one, gap, CH1 and CH2 Vpp. A click on a row,
or the record selector and ◀ ▶ above the plot, shows that record. Everything in the
Analyzer then works on it (values, FFT, cursors, CSV, the report). **Live record** goes
back to the scope's record. **CSV** saves the table.

Console: `dsomod segments start N`, `stop`, `status`, `save` (to the stick), and
`dsomod segments run N` (in the foreground: one line per record, the time from the first
one in ms, its size), and `dsomod segments jitter`, how far the edge moves between the
records ([TRIGGER.md](TRIGGER.md#measuring-it-dsomod-segments-jitter)). The console
commands work without the feature turned on.
API: `GET /api/seg`, `POST /api/seg`, `GET /api/wave?seg=N`
([WEB_API.md](WEB_API.md#segmented-memory-apiseg)).

**Limits:**
* Memory 4K or 40K points. Deeper records are refused: they take seconds each to read.
* At most 4 MB of records: about 500 at 4K with both channels on, 50 at 40K. The capture
  stops when they are full.
* The dead time above. Not for events closer together than that.
* The capture changes the trigger sweep while it runs. Do not change settings during it.
* The scope does not show the records itself. Look at them on the web page or a PC.

Tested in the emulator (1 kHz triangle on CH1, generator on, 4K memory unless given):

| Test | Result |
|---|---|
| `dsomod segments run 5` | 5 records of 8128 bytes, gaps 0.73–1.72 s; sweep and Run put back; `dsomod_seg_001` on the stick (5 records, `times.csv`) |
| Acquire → Segments → 10 | "Segments 3/10 +3.6 s every 1.80 s" at the top of the wave area; at the end "10 captured, in dsomod_seg_004", the item back to Off; gaps 0.82–1.97 s |
| A press on the item while it captures | stopped after 8 of 10, item Off, the 8 records on the stick, sweep Auto and Run as before |
| Stop from the console after 2, 3, 4, 5, 6, 7 s | 1 to 4 records each time, no error, sweep Auto and Run as before |
| 40K memory, 3 records | 80128 bytes each, gaps 2.4–3.5 s |
| 400K memory | refused: "memory 400K: use 4K or 40K" |
| `GET /api/wave?seg=3&fmt=raw` | the same bytes as `/tmp/dsomod-seg/003.bin` (MD5) |
| `GET /api/wave?seg=9` of 5 | `404` |
| Web page: list, a click on row 3, ▶, Live record, CSV | the table of 10; "Segment 3 (+2.71 s)", then segment 4; the live record again; a CSV of 10 rows |
| Web page: Start 50, Stop after 7 s | "Capturing: 4 of 50", then "5 captured"; sweep and Run as before |

Found while testing and fixed: a stop that came while a record was being read left
phoenix half way through that record, and every later read failed
("answer at position 0, expected 4000"). A stop now waits for the read, and every reader
skips the rest of such a record ([QUICK_FETCH.md](QUICK_FETCH.md#file-format)).
Also seen: after the memory depth went 40K → 400K → 4K over SCPI, phoenix answered no SCPI
command until it was restarted; the capture ended with "phoenix does not answer". This came
from the emulator's FPGA model of that time; the similar 400K → 4K → 40K freeze was not
seen any more once the model was fixed, but these steps were not repeated
([KNOWN_ISSUES.md](KNOWN_ISSUES.md#quick-fetch)).

Not tested: a real scope (its dead time, a trigger that does not come, deep memory with
real data), events that come faster than the dead time.

## Analog TV

Feature `TV`. (A live television from an antenna is another thing: Utility → Apps → TV,
[TV.md](TV.md); composite video live and in colour on the scope's own screen is there too,
**Source → Video in**, [VIDEO_IN.md](VIDEO_IN.md).) The web Analyzer's **TV** row (under the FFT and the SDR) turns one record
of a composite video signal (CVBS: PAL, SECAM or NTSC, from a camera, a VCR, a game
console, a test pattern generator) into its picture, in **black and white**. It is not
live: one picture per record read.

**Connect** the video signal to CH1 or CH2, DC coupled. Terminated with 75 Ω (a T-piece
with the TV still on the other side, or a 75 Ω termination) it is 1 Vpp: 200 mV/div.
Open, it is 2 Vpp: 500 mV/div. The decoder takes its levels from the sync pulses, so
either works, and so does a probe at 10×.

**The record** must hold what you want to see, with enough samples:

| To see | Record length | |
|---|---|---|
| the whole picture (a frame: both fields, interlaced) | 62 ms (625 lines), 52 ms (525) | the frame may start anywhere in the record |
| half the lines (one field), shown twice as high | 42 ms, 35 ms | |
| a few lines | anything from 0.2 ms | no picture: the lines in the order they came, one row each |

The sample rate must be at least 2 MSa/s. It sets the picture's width: 5 MSa/s gives
about 260 pixels across, 10 MSa/s 520, 14 MSa/s or more 720. Length = points / sample
rate, so 400K points at 5 MSa/s are 80 ms, and 1M points at 12.5 MSa/s are 80 ms. Choose
the memory depth and time base for that; the Analyzer's info line shows the sample rate
and the number of points. Set the Analyzer's sample limit (**Samples: up to …**) to the
record's size or more: the decoder needs every sample, not the min/max overview. It reads
the whole record that was read, not only the part in view.

**What it shows:**
* The picture, in its 4:3 shape. The info line: the line standard (625 lines, 50 Hz for
  PAL and SECAM; 525 lines, 60 Hz for NTSC; found from the line length, or set in the
  second selector), frame or field, the picture's size, the line length, the sync depth
  and white level found, and what is missing (an incomplete frame or field).
* A click on a line of the picture shows that line in the waveform plot above (an orange
  mark shows which); the line's number (625 or 525 numbering) shows under the pointer.
* **colour filter** (on by default): each pixel is the mean over one period of the colour
  subcarrier (4.43 MHz PAL, 3.58 MHz NTSC), which takes colour's dot pattern away and
  some sharpness. It needs 8.9 MSa/s (PAL) or 7.2 MSa/s (NTSC); below that the info line
  says so, and colour shows as a pattern. SECAM's colour (FM, about 4.3 MHz) is only
  partly taken away.
* **invert**: for a signal whose sync pulses go up.
* **PNG**: the picture at its own resolution, 4:3 (768 × 576 for a 625-line frame).

**How it works:** the lowest level (sync tip) and the level just after the line sync
pulses (blank) give the 50 % threshold; the pulses are sorted by width into line sync
(4.7 µs), equalizing (2.35 µs) and field sync (27 µs) pulses. A group of field sync
pulses starts a field; whether it starts on a line or half a line later tells the two
fields apart and which holds the top line. Each line starts at its own sync pulse.
Brightness: 0 at black
(blank, or 7.5 % above it for NTSC), 1 at white (the sync depth × 7/3, × 2.5 for NTSC).

**Limits:** black and white only (no colour decoding); one record, not a moving picture;
interlaced fields are put together as they are (moving objects comb). Signals with
other line counts (old 405 or 819 lines, 240p game consoles, which have no half-line
field sync) give only lines. The scope's 8 bits give about 87 grey steps from black to white at 200 mV/div.

Tested with synthetic signals (in `make test-web`: PAL and NTSC with BT.470 / SMPTE 170M
sync, a picture of luminance bars over a ramp, a white line on frame row 101, a colour
subcarrier on the picture, 8-bit samples with noise):

| Signal | Result |
|---|---|
| PAL, 10 MSa/s, 62 ms from line 137 | frame 520 × 576, line 64.00 µs, sync 304 mV (300), bars within 0.032, ramp 0.242 and 0.732 at 25 % and 75 %, row 101 white and rows 100 and 102 not |
| NTSC, 10 MSa/s, 52 ms | frame 526 × 486, line 63.56 µs, bars within 0.019, row 101 as above |
| PAL at half size with a 0.1 V offset, 20 MSa/s | frame 720 × 576, the same values |
| NTSC, 5 MSa/s, no colour | frame 263 × 486, bars within 0.025 |
| PAL, 30 ms starting just before field 2 | one field, 288 lines |
| 0.8 ms of PAL lines without field sync | 12 lines |
| colour on the picture, PAL at 25 MSa/s | largest step between neighbouring pixels 0.007 with the colour filter, 0.119 without |
| NTSC inverted, with **invert** | frame |
| 1 MSa/s; a sine | refused ("at least 2 MSa/s"; "no line sync pulses") |

Tested in the emulator: four PAL lines (bars, ramp, black, white) as one table in the
generator's ARB4 at 3906.25 Hz, 1 Vpp, on CH1 at 200 mV/div, 50 µs/div, 4K at 5 MSa/s:
"625 lines, 50 Hz, lines: 260 × 12; line 64.00 µs, sync 296 mV, white 691 mV above blank";
the bars 1.02, 0.90, 0.71, 0.59, 0.42, 0.30, 0.12, 0.00 (expected 1, 0.886, 0.701, 0.587,
0.413, 0.299, 0.114, 0); a click on the second line showed samples 332–684 (one line is
320 samples). The emulator made no frame: when this was tested it modelled 4K records
only, and a frame needs 400K or more.

Not tested: a real video signal on a real scope, records of 400K and more, SECAM.

## External module

An ESP32 or RP2040 board on the front USB port or on Wi-Fi adds 3.3 V digital outputs and
inputs, PWM, a frequency counter, pulses and readings (temperature, ADC pins) to the
scope: Utility → System → **Ext Module** shows the readings in the wave area, the web page's Info
tab sends commands, `dsomod ext` does both from the console. The module speaks a small
line protocol; this repository has its reference firmware
([`workspace/ext/firmware`](../workspace/ext/firmware)) and a simulator. Optional: nothing
needs it. Tested with the simulator in the emulator only, over TCP and over an emulated
FTDI adapter. Everything is in [EXT_MODULE.md](EXT_MODULE.md).

## Plugins

A plugin adds menu items in phoenix's menus, event handlers, `:PLUGin:NAME:...` SCPI
commands, measurements in the wave area (Measure → **Plugin Meas**) and parts of the web
page (functions for the virtual channels, measurements, decoders, a card), without
rebuilding dsomod. It is a folder with a manifest (name, version, the dsomod version and
the other plugins it needs, the events it wants) and programs, installed from a `.tar`
from the dsomod menu (Tools → **Plugins**, from the USB stick), the web page (Info →
Plugins) or `dsomod plugin`. Plugins are turned on and off one by one; one that another
needs cannot be turned off or removed.

**What it cannot do:** a plugin is not loaded into dsomod or phoenix. Its parts on the
scope are separate programs that dsomod runs for a moment with a time limit, so a plugin
cannot hook into phoenix's drawing or its acquisition, or keep running in the background
on its own. They run as root, and its page script with the web login: there is no
sandbox and nothing is signed, so install only plugins you trust.

Two examples are in [`workspace/plugins`](../workspace/plugins) (hello: every part on the
scope; pulse: pulse measurements on the scope and on the page). Tested in the emulator
only. Everything is in [PLUGINS.md](PLUGINS.md).

## Several scopes

[`dsomod_multi.py`](../workspace/sdk/python/dsomod_multi.py), next to the Python SDK,
works several scopes with dsomod from one PC over the network. It uses only the web API
that every scope with dsomod and the network kernel has, so nothing changes on the
scopes and there is no feature flag to turn on.

**What it cannot do:** the scopes have no shared clock and no shared trigger. Each one
samples with its own clock (they drift apart by their crystals' tolerance), and they
are armed and read one network request apart (a few milliseconds to tens of
milliseconds). So there is **no sample-exact synchronization**. Two records line up
only through a signal that both saw, as below.

```sh
export DSOMOD_PASSWORD=...                    # the same password on every scope
dsomod_multi.py 192.168.1.50,192.168.1.51 status
dsomod_multi.py 192.168.1.50,192.168.1.51 same
dsomod_multi.py 192.168.1.50,192.168.1.51 single --align 2 -o run
dsomod_multi.py 192.168.1.50,192.168.1.51 read -o now
```

| Command | What it does |
|---|---|
| `status` | each scope's model, dsomod version, running or not, time base, memory depth, trigger sweep, source, level and state |
| `same` | sets the others like the first: time base, memory depth, acquisition type, which channels are on, V/div, offset, coupling, trigger sweep, source and level. Then reads them back and says which did not take. Probe factors are not copied |
| `single` | presses Single on every scope at once (one thread each), waits until each has triggered and stopped (`--timeout`, 10 s), then reads every record whole. The scopes stay stopped, as after the Single key |
| `read` | reads every record as it is now |

`-o PREFIX` writes `PREFIX_1.csv`, `PREFIX_2.csv`, ... (each scope's record, its own time
axis) and `PREFIX.json`: per scope the samples, sample rate, when the read started (the
PC's clock) and how long it took; for `single` also how many ms after the first press
each scope got its press and how long until it stopped.

**`--align CH`**: give every scope the same signal on channel CH (split it with a T-piece),
for instance the event itself or a signal that comes with it. The tool cross-correlates
that channel of each record with the first scope's (with the FFT on a decimated copy,
then sample by sample around the peak, then a parabola through it for a fraction of a
sample) and gives each record's time offset against the first and the correlation
there. With `-o` it also writes `PREFIX_all.csv`: every channel of every scope on the
first scope's time axis (linear interpolation; empty where a record does not reach).
* The shared signal must be different along the record: an event, a burst, noise. A
  signal that repeats gives the repeat nearest to no offset, which is right only when
  the scopes triggered on the same edge (trigger every scope on that channel).
* A correlation below 0.5 is reported as weak: the signals do not look alike (the wrong
  channel, a record without the event).
* The offset is one number per record: the scopes' clocks drifting apart within a record
  are not corrected (with crystals of ±50 ppm, at most 0.1 µs in a 1 ms record).
* Records with different sample rates are put on the first one's rate first.

Tests (`make test-sdk` in `workspace/custom_fw`; no scope needed):

| Test | Result |
|---|---|
| FFT against a direct DFT, 64 points | error 7.3e-13 |
| a burst and a bump with noise, delayed by 123.4, −57.25 and 0 samples of 4000 | 123.397, −57.261, −0.009; correlation 0.99 |
| the same, 1234.6 samples of 100,000 | 1234.656, correlation 0.91 |
| two unrelated noises | correlation 0.058 |
| `single --align 2 -o` on two simulated scopes, the second seeing the shared signal 37.5 µs earlier | offset 37.501 µs, correlation 0.996; in `PREFIX_all.csv` the two CH2 columns agree (median 0 V; at most 0.08 V, where the burst starts between two samples) |
| `same` on two simulated scopes | the 14 settings read from the first and set on the second |

In the emulator, with the same scope given twice: `status` and `same` (14 settings) worked;
`single --align 1 -o` pressed Single 3 ms apart, both "scopes" stopped after 1.7 s, and the
two reads of the one record gave offset 0 and correlation 1.0.

Not tested: two real scopes; how far apart real presses and reads land on a real network.
