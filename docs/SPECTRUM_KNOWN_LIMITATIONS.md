# Spectrum analyzer: known limitations

What dsomod's spectrum analyzer ([SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md))
cannot do, or does only in part, and why. The hardware facts come from
[SPECTRUM_ANALYZER_RESEARCH.md](SPECTRUM_ANALYZER_RESEARCH.md) and from the fpga-re reading
of phoenix's acquisition code. **Everything was tested in the emulator only.** The
emulator's inputs are synthetic test signals (a sine, a square, the generator through an
RC), so no figure here describes a real scope's noise, spurs or frequency response.

## It is an oscilloscope, not a receiver

* **No front end for RF.** The 8-bit ADC sees the input directly: there is no
  preselector, mixer, attenuator, or low-noise amplifier.
  * The dynamic range is that of 8 bits, about 48 dB of SINAD for a full-scale sine. The
    FFT's processing gain lowers the noise floor per bin, but spurs from the ADC and the
    scope itself stay.
  * Two tones close together intermodulate in the ADC like any other signal.
  * `do spurmap` stores the scope's own spurs with the input terminated, and the spur
    classifier marks them.
* **No anti-alias filter.** Above fs/2, signals fold back. `do alias` checks a peak by
  measuring at a second sample rate, but nothing removes an alias.
* **The analog bandwidth is a label.** Native mode stops at the nominal 100 or 150 MHz.
  Extended mode reaches fs/2, but the front end's response there was never measured, so
  levels in the hatched region are not calibrated.
* **1 GSa/s is two interleaved converters.** With one channel on, the FPGA asks the ADC to
  sample that channel with both of its 500 MSa/s converters on alternate clock edges (DES),
  and sets no timing correction between them
  ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#what-the-fpga-writes-into-the-adc)). A gain or
  timing mismatch between the converters then makes an image at fs/2 − f and an offset
  mismatch a tone at fs/2 (inferred). The ADC is most likely a Mxtronics MXT2002, which can
  interleave; if it did not interleave, the spectrum above
  250 MHz would hold no measured signal (inferred). `workspace/tools/dsomod_rate.py` checks
  a record on the real scope, and gives the image and fs/2 tone levels of the mismatch
  ([HARDWARE_TEST_PLAN.md](HARDWARE_TEST_PLAN.md#15-native-items-that-only-read)). Until
  then, read the Extended region above 250 MHz as unproven.
* **1 MΩ input.** dBm and W assume `RREF` (50 Ω), which needs a 50 Ω feed-through on the
  input. The footer says so. The probe factor is read from phoenix.
* **No calibration from the factory.** Levels follow phoenix's V/div and the ideal
  25 codes per division. A calibration profile (`do cal-point`, or `dsomod cal resp
  --profile`: [CALIBRATION.md](CALIBRATION.md#dsomod-cal-resp)) corrects the response at
  the points a user measured, with a known generator.

## What the samples allow

* **A fine RBW takes time.** An RBW of 100 Hz needs a record of about 20 ms, and reading a long record takes longer than
  making it: the update rate falls as the span gets narrow. On a real scope reading takes just under 1 µs a sample:
  1 s for a span of 100 kHz with a 100 MHz signal, 1.8 s for 10 kHz ([what it costs](SPECTRUM_ARCHITECTURE.md#what-a-spectrum-costs)). The first picture after a change uses the newest 400,000
  samples.
* **The harmonics found are those that stand out.** A harmonic under the noise floor is not marked, and the numbers go on after it. Two
  signals that are not multiples of one another are not told apart as two series: the one that explains more of the power gets the
  numbers.
* **With `Zoom: Screen`, live means at most about 4000 full-rate samples per channel.** While running,
  phoenix reads full-rate samples only when the screen holds 4000 or fewer. Otherwise it
  reads a compressed 4000-point screen record (min/max-like, format unknown), and an FFT of
  that is not a spectrum. The job then shows **NOT VALID** and `VALID=0`. `Zoom: Detail`,
  the default, does not have this limit.
* **Record is limited to 40K points.** phoenix's `DATA:ALL?` holds its UI while it hands
  over a record. Deeper memories are refused (400K would take about 44 s in the emulator).
  The VSA would take up to 64K samples. Do not change the memory depth during a read.
* **Fast time bases.** At 200 ns/div and faster, phoenix fills only the visible part of
  its 4000 samples (about 1570 at 200 ns, 785 at 100 ns); the analyzer takes only that part,
  so the RBW is wide. At 50 ns/div and faster the samples are phoenix's interpolation of
  500 MSa/s or less: the header warns, and the range ends at the real samples' fs/2.
* **The finest RBW** is about ENBW × fs / samples: with 4K samples at fs, about
  fs / 2000 with the default window. The RBW item offers only RBWs the record can make; the
  header shows the one in use.
* **No real-time spectrum and no probability of intercept.** phoenix arms, waits, reads,
  processes and draws one capture at a time. The time between captures is not fixed: it
  is read time, plus per-frame processing, plus a frame queue paced by drawing, plus
  0.5 s after any settings command. The header shows the duty cycle (capture time / time
  between captures): often well under 1 %. Gap-free data exists only in roll/scan mode, at
  slow time bases, and the analyzer does not use it.
* **Waterfall and density are of the captures the job sees.** The job skips captures
  while it computes. Rows carry their capture's time, and a dotted line marks a pause in
  the stream.
* **Update rate.** On a real DSO2D15 3 to 4 spectra a second down to a span of 1 MHz, with a 100 MHz signal (2026-12-20); one of 0.5 to 1 s and more below that.
  Other rates on these pages are the emulator's, if nothing else is said.

## The applications

* **Tracking generator.**
  * **Points.** One point per settled capture, so a sweep of 100 points takes minutes.
    phoenix waits 0.5 s after each settings command.
  * **Range.** It is limited by the generator (D models only; up to 25 MHz) and by scan
    mode: frequencies below about 7 Hz would need slower than 50 ms/div, and are skipped.
  * **What it measures.** It is scalar: the gain is calibrated by the ratio CH2/CH1, and
    the phase is shown but not calibrated (the two channels' skew is not known).
  * **Dynamic range.** About 50–60 dB per point, with V/div auto-ranging on CH2 (8 bits
    plus the DFT's processing gain).
  * **Busy checks.** It refuses to start while the Bode plot, the curve tracer or the AWG
    job uses the generator.
* **EMI pre-scan.**
  * **Pre-compliance only, not a CISPR 16-1-1 receiver.**
  * Quasi-peak and CISPR-average need the envelope over many repetitions. They are shown
    only when the record holds at least 20 repetitions, or the envelope is a steady
    carrier. Otherwise the table says "not measured: record too short".
  * Band B's 9 kHz RBW needs about 8 × 0.3748 × fs / 9 kHz samples (20,800 at 62.5 MSa/s),
    so the samples on the screen cannot make it (EMI, the VSA and the tracking generator
    take those, not the FPGA's memory). The footer says so; use Source: Record with a
    40K record.
  * The limit presets are the commonly quoted conducted class A/B values from 150 kHz to
    30 MHz. Check them against the standard.
  * Never connect the scope to mains: use a LISN, and a 50 Ω feed-through at the LISN's
    output.
  * The host models of the detectors have known small errors (spec_emi.c, tests): band B is
    under-settled by up to 0.24 dB, and band A has a +0.32 dB offset in the reference.
* **VSA.**
  * **Symbols.** One record of up to 64K samples: 100 to about 16,000 symbols, depending
    on the symbol rate and time base (the table in the architecture page). With 4K
    records, EVM rests on few symbols.
  * **Formats.** BPSK, QPSK, 8PSK and 16QAM only, with root-raised-cosine shaping.
  * **Not measured.** There is no equaliser, no burst search and no demodulation of a
    standard (no 802.11, no DVB).
  * **Lock check.** It fails, and shows "not synchronised", below 100 symbols, above 30 %
    EVM, or above 10° phase error (PSK).
  * **I/Q.** The scope samples a real signal. The VSA down-converts it in software, so the
    I/Q offset and imbalance it reports are the software's view of the carrier and the
    channel, not an I/Q modulator's.
* **Demodulation** (AM/FM/SSB) is in the web Analyzer's SDR row (feature SDR), not in the
  native screen.

## The screen

* The spectrum is drawn into phoenix's wave area. phoenix's own traces, cursors and
  measurements underneath are hidden while the spectrum is shown.
* Some of phoenix's keys are taken while the spectrum is shown (the knobs: span, centre,
  level, reference). The rest, and every menu, stay phoenix's.
* phoenix redraws the plot only while it runs. When the scope is stopped, the spectrum
  updates when phoenix draws a frame.

## Not done yet

* **Web:** density, marker tables for other applications and the limit line's editor are not
  in the page's Spectrum tab. Its waterfall has one row a second, so a short burst between two
  rows is only on the scope's own waterfall.
* **Hardware:** a test on a real scope, and the measurements listed in
  [the research page](SPECTRUM_ANALYZER_RESEARCH.md#9-what-must-be-measured-on-a-real-scope).
