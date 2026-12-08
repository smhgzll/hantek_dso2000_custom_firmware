# Experimental features

Phase 7 of the [roadmap](ROADMAP.md) looks at what this scope's hardware allows beyond a
scope: audio analysis, SDR, analog TV, a curve tracer, extra hardware on the USB port,
several scopes together, segmented memory, plugins. What turned out to be possible is
added as an **experimental feature**. This page explains how to turn one on, what was
found possible and what not (and why), and how each feature works.

Status: **every feature here was tested in the suniv emulator only, not on a real scope.**
The emulator's front end gives ideal test signals and models 4K records only
([emulator.md](emulator.md)).

## Turning a feature on

Every experimental feature is **off** until you turn it on. While it is off, its menu
items and web panels are not shown, and nothing of it runs.

Turn one on or off in any of these places:

* dsomod menu (hold Menu) → **Tools → Experimental**: one line per feature, On or Off.
  V0 push toggles the line under the cursor. Below the list: where the feature shows.
  Leaving the dsomod menu starts phoenix again, so the menus change at once.
* The web page: **Info → Experimental features**: a checkbox per feature. The web page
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
  ([kernel.md](kernel.md)).

| Item | Possible? | What dsomod does |
|---|---|---|
| Audio analyzer | yes, from records | done: [AUDIO](#audio-analyzer) |
| USB audio | as a USB sound card: only with a kernel package; as an audio stream from the scope: no | not done; see [USB audio](#usb-audio) |
| SDR | offline, on one record | planned: web Analyzer → SDR |
| Analog TV | offline, one composite video frame from one record | planned: web Analyzer → TV |
| Curve tracer | yes, with the generator (D models) and a resistor | planned: Wave Gen → Curve Tracer |
| Segmented memory | in software: one record per trigger, with dead time between them | planned: Acquire → Segments |
| External ESP32 / RP2040 | yes, over TCP or USB (in user space) | planned: optional backend |
| Several scopes | yes, from a PC, without a shared clock | planned: SDK tool |
| Plugin platform | yes | planned |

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
