# Spectrum analyzer research

This page collects what the spectrum analyzer mode of dsomod is built on: what
professional and low-cost spectrum analyzers offer, the exact definitions of the
algorithms behind their features, the DSP libraries that could help, and what the
DSO2000's hardware allows. The feature-by-feature verdict is in
[SPECTRUM_FEATURE_MATRIX.md](SPECTRUM_FEATURE_MATRIX.md).

Status: **research only.** Nothing on this page was measured on a real scope. Numbers
for the DSO2000 come from the repository's own docs and the suniv emulator, or are
estimates marked as such. Facts about other instruments come from their manuals,
data sheets and help pages (links in [Sources](#10-sources)). Where a fact could be
confirmed only from a search-engine excerpt or not at all, it says **unverified**.

Reference data for the engine's tests, computed with NumPy/SciPy on the host, is in
[`tests/spectrum/reference/`](../workspace/custom_fw/tests/spectrum/reference)
([below](#8-reference-data-for-the-tests)).

Contents:
1. [Summary: what to build where](#1-summary-what-to-build-where)
2. [The DSO2000 as a spectrum analyzer](#2-the-dso2000-as-a-spectrum-analyzer)
3. [Reference analyzers](#3-reference-analyzers)
4. [Algorithm definitions](#4-algorithm-definitions)
5. [The six priority features: recipes](#5-the-six-priority-features-recipes)
6. [FFT and DSP libraries, licences](#6-fft-and-dsp-libraries-licences)
7. [Feasibility on this hardware](#7-feasibility-on-this-hardware)
8. [Reference data for the tests](#8-reference-data-for-the-tests)
9. [What must be measured on a real scope](#9-what-must-be-measured-on-a-real-scope)
10. [Sources](#10-sources)

## 1. Summary: what to build where

| # | Finding |
|---|---|
| 1 | The DSO2000 is a **burst FFT analyzer**: an 8-bit record of 4K to 8M points, then dead time while it is read. Every spectrum feature works on records. Nothing is real-time, no probability of intercept (POI) can be claimed, and the acquisition duty cycle must be shown (4K points at 1 GSa/s is 4 µs of signal per frame). |
| 2 | **RBW of an FFT analyzer** = ENBW (bins) × fs / N, with N the number of real samples windowed (not the zero-padded length). The −3 dB width (bins × fs / N) and the bin spacing fs / N_FFT are different numbers; all three must be shown apart. RBW can only be made smaller by a longer record (lower fs or deeper memory). |
| 3 | **Dynamic range**: an ideal 8-bit ADC has 49.9 dB SNR for a full-scale sine. The FFT spreads the noise over N/2 bins, so the noise floor per bin falls by 10·log10(N/2) (33 dB at 4K, 57 dB at 1M), but spurs from the ADC (DNL/INL, interleaving, clock) do not fall. Expect a spur-free range of roughly 40–50 dB and a noise floor 80–110 dB under full scale; both must be measured. |
| 4 | **Native mode** = DC to the model's nominal bandwidth (100 or 150 MHz), at a sample rate of at least 2.5 × the span. **Extended mode** = up to fs / 2 (500 MHz with one channel at 1 GSa/s, 250 MHz with two): that is the Nyquist limit of the display, not analog bandwidth. Above the nominal bandwidth the front end attenuates by an unknown, model-specific amount; nothing filters signals above fs / 2, so they fold back (f_alias = \|f − k·fs\|). |
| 5 | **On the scope** (408 MHz ARM926, no FPU, fixed point only): FFTs up to 16K points live (estimated 1–10 ms each), up to 64K in the background (estimated tens of ms), detectors, traces, markers, channel power, ACPR, OBW, harmonics, density and waterfall bitmaps for the 800 × 480 screen, the tracking generator sweep (bode.c) and the EMI peak/average pre-scan. |
| 6 | **In the browser / on the PC**: FFTs of 512K points and more (128K–256K are possible on the scope, but slow: estimated 0.07–0.3 s each), the EMI quasi-peak and CISPR-average detectors (STFT over deep records; an estimate, see row 13), vector signal analysis (EVM, constellation), demodulation (the existing SDR row), 3D waterfall, report generation. |
| 7 | **Detectors** map FFT bins onto display points: sample, positive and negative peak, normal (rosenfell), RMS (power average), voltage average, log average. They differ on noise: voltage averaging reads noise 1.05 dB low, log averaging 2.51 dB low, peak reads it high. Power quantities (noise marker, channel power, ACPR) must be computed in linear power. |
| 8 | **VBW** of a swept analyzer is a post-detection low-pass. A burst FFT analyzer can only emulate its effect (less variance) by averaging spectra: about 0.36 × RBW / VBW independent spectra in the log scale give the same smoothing ([§4.5](#45-vbw-and-trace-averaging)). It must be labelled as averaging, not as a filter. |
| 9 | **Channel power** = Σ PS[k] / ENBW_bins over the channel's bins (PS in V² rms per bin), divided by the reference impedance. OBW from the cumulative power (0.5 % / 99.5 % points for 99 %). ACPR = adjacent over main channel power, in dBc. |
| 10 | **THD, THD+N, SINAD, SNR, SFDR, ENOB** follow IEEE 1241 / ADI MT-003 definitions ([§4.8](#48-harmonics-thd-thdn-sinad-snr-sfdr-enob)); dsp.c and the web page's Audio pane already use them. |
| 11 | **dBm needs a known load.** The scope's input is 1 MΩ. dBm, dBm/Hz and dBµV of a 50 Ω system are only right with a 50 Ω feed-through terminator at the input; otherwise dsomod must show dBV or V and warn. |
| 12 | **Licences** (dsomod is GPL-2.0-or-later): kissfft (BSD-3-Clause), liquid-dsp (MIT), pffft (FFTPACK/BSD-style), scopehal (BSD-3-Clause), SoapySDR (BSL-1.0) may be copied with their notices; FFTW is GPL-2.0-or-later (compatible, but float only). CMSIS-DSP (Apache-2.0) and tinySA, inspectrum, qspectrumanalyzer (GPL-3.0) cannot be copied in without giving up the GPL-2.0 option: study their algorithms only. A compact own fixed-point FFT is the better choice for the ARM926 anyway. |
| 13 | **EMI** pre-scan with CISPR bandwidths (200 Hz, 9 kHz, 120 kHz) is DSP work; the CISPR quasi-peak and CISPR-average detectors are defined nonlinear filters with time constants of 1–550 ms, which need 1.6 s (band B) to 3.3 s (band A) of continuous signal to settle. The longest record outside phoenix's scan mode is about 0.8 s (16 divisions × 50 ms/div), and only 80 ms at the 100 MSa/s band B needs up to 30 MHz. So QP is computed in the browser on deep records and, for stationary emissions with many repetitions per record, by repeating the record: an estimate, labelled as such. It is pre-compliance indication, never a CISPR 16-1-1 receiver. |
| 14 | **Tracking generator**: D models only, 1 Hz to 25 MHz (the generator's range, as bode.c uses it), scalar only (gain, not complex S-parameters), with CH1 as the reference channel the generator's flatness cancels out. Reflection needs an external bridge. |
| 15 | **VSA** is feasible offline on deep records in the browser: DDC, RRC matched filter, feed-forward timing and carrier recovery, EVM/MER. Record length sets the number of symbols, the sample rate and the analog bandwidth set the carrier and symbol rate. A 4K record is too short for anything but very fast symbols. |

## 2. The DSO2000 as a spectrum analyzer

Facts from the repository's docs and the emulator. Values marked "check" need a real scope.

| Item | Value | Source |
|---|---|---|
| Models | DSO2C10, DSO2D10 (100 MHz nominal), DSO2C15, DSO2D15 (150 MHz nominal); D models have the signal generator | [README](../README.md), user spec |
| ADC | 8 bits; 25 codes per vertical division, so 256 codes span 10.24 divisions | [QUICK_FETCH.md](QUICK_FETCH.md#file-format) |
| Sample rate | 1 GSa/s with one channel on, 500 MSa/s with two; lower at slower time bases | [emulator README](../workspace/custom_fw/emu/suniv/README.md) (phoenix's own choice in the emulator) |
| Sample rate vs time base | a record spans about 16 divisions: fs ≈ points / (16 × time/div), capped at the maximum above (emulator: 4K at 5 µs/div gives 4080 samples at 20 ns) | emulator README, [HARMONICS.md](HARMONICS.md) |
| Memory depth | 4K, 40K, 400K, 4M, 8M points (phoenix's choices; 4K = 4,000 samples); 4M per channel with two channels; whether 8M needs one channel: check | web page memory selector, [QUICK_FETCH.md](QUICK_FETCH.md), [EXPERIMENTAL.md](EXPERIMENTAL.md#what-the-hardware-allows) |
| Longest record | about 0.8 s: 16 divisions at 50 ms/div. At 100 ms/div and slower phoenix switches to scan mode; whether scan mode keeps a deep record that can be read is unknown (not tried; the emulator models every depth since 0.9.0 (845e8f2), but scan mode was not tested with deep memory). Sample rates follow from the depth and the 1-2-5 time bases, so not every rate in the tables below is available exactly: the nearest one is | [BODE.md](BODE.md#what-the-sweep-does), emulator README |
| Acquisition types | Normal, Average, Peak, High resolution. Spectrum mode needs Normal (Peak detect gives min/max pairs, not samples). High resolution is a boxcar average: a decimating low-pass with a sinc response; usable only if its response is known. Average is coherent (trigger-locked) averaging | [ROADMAP.md](ROADMAP.md) |
| Readout | `PRIVate:WAVeform:DATA:ALL?` through nograb.so (Quick Fetch); phoenix pauses acquisition and its UI while it hands over a record; harm.c refuses more than 40K points for that reason | [QUICK_FETCH.md](QUICK_FETCH.md), [HARMONICS.md](HARMONICS.md) |
| phoenix's own loop | reads 4000 samples per channel per frame from the FPGA, about 11 frames/s in the emulator at 4K (loop `5aac8` → `b93e4`) | emulator README |
| Interpolation | phoenix draws sin(x)/x interpolation at fast time bases (20 ns/div); the spectrum must use raw samples, never interpolated ones | emulator README |
| Input | high impedance (1 MΩ class, not 50 Ω); AC/DC coupling; a 20 MHz bandwidth limit (`BW 20M`, most likely 0x7a bit 0/8) that must be off for spectrum work | emulator README |
| Front-end ranges | 2 mV/div to 10 V/div; 2 mV/div adds an analog ×2.5 stage; ÷50 attenuator from 500 mV/div; fine gain and offset from `cali.dat` (per scope; never modified) | emulator README |
| Trigger sources | CH1, CH2, external, line (FPGA register 0x1f); whether the models have an external trigger connector: check | emulator README |
| CPU, RAM | Allwinner F1C100s/F1C200s, ARM926EJ-S (ARMv5TEJ, with the ARMv5TE DSP multiplies SMULxy/SMLAxy/QADD), 408 MHz, no FPU (soft float, about 100× slower than integers in dsp.c), 64 MB shared with phoenix | [EXPERIMENTAL.md](EXPERIMENTAL.md#what-the-hardware-allows), dsp.c |
| Generator (D models) | DDS, 200 MHz clock (f = increment × 200 MHz / 2^48), 12-bit table of 4096 points; sweeps 1 Hz–25 MHz in bode.c | [emulator README](../workspace/custom_fw/emu/suniv/README.md), [BODE.md](BODE.md) |
| ADC arrangement | two 8-bit converters at 500 MSa/s, CH1 on the I input and CH2 on the Q input; with one channel on, the FPGA has both converters sample that channel on alternate clock edges (TI's DES, as in the ADC08D500), with no timing correction between them. The part is most likely a Mxtronics MXT2002, a copy of the ADC08D500 in 144 leads with a time-interleaved mode (inferred from the decoded bitstream and the board, 2026-12-11). phoenix's single- and dual-channel fine-gain tables belong to an HMCAD1511 driver it does not use | [FPGA_INTERFACE.md](FPGA_INTERFACE.md#which-chip-is-which-inferred) |

## 3. Reference analyzers

### 3.1 Classes of analyzer

| Class | Examples | How the spectrum is made | What it means for dsomod |
|---|---|---|---|
| Swept superheterodyne | tinySA, Rigol DSA800, Siglent SSA3000X (wide RBW), N9320B, FPC/FPH (wide RBW) | a local oscillator sweeps; one IF filter (the RBW) and a detector per display point | detector, VBW and sweep-time concepts come from here; dsomod copies the behaviour, not the hardware |
| FFT-assisted swept | X-Series, FSV3000, FSW, SSA3000X Plus (RBW ≤ 10 kHz), FieldFox (RBW ≤ 200 kHz), RSA5000 (RBW < 1 kHz) | FFTs of digitized IF blocks for narrow RBWs | same as dsomod: RBW from window and block length |
| Real-time | Rigol RSA3000/5000, SSA3000X-R, SSA5000A option, Tek RSA306B/RSA5000B, Signal Hound BB60/SM200, FieldFox option | gap-free overlapped FFTs at up to millions per second; density (DPX), frequency mask trigger, 100 % POI for signals longer than a few µs | dsomod can draw density and spectrogram the same way, but from records with gaps: no POI claim |
| Scope FFT | PicoScope | FFT of the capture, up to about 1M bins, 8 windows, measurements (THD, SFDR, SINAD, IMD) | the closest relative of dsomod |

### 3.2 The families, in short

**tinySA, tinySA Ultra / Ultra+** ([wiki](https://tinysa.org/wiki/), [menu tree](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.MenuTree), [comparison](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.Comparison)).
Swept superhet: 980 MHz first IF and 870 kHz second IF on the Ultra, RBW filters 200 Hz–850 kHz (Basic 3–600 kHz) in the Si4432/Si4468 radio chips ([technical description](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.TechnicalDescription)).
* Menus: PRESET, FREQUENCY (start, stop, center, span, zero span, RBW, multi band, VBW, shift freq, marker→center), LEVEL (ref, scale/div, attenuate, unit, ext gain, LNA, trigger, listen), TRACE (4 traces: enable, freeze, calc, normalize, subtract, copy, SD), DISPLAY (pause, waterfall, big number, draw line, sweep time/points/accuracy), MARKER, MEASURE, STORAGE, CONFIG, MODE.
* CALC: off, min hold, max hold, max decay (hold for N scans, then fall), AVER 4 and AVER 16 (exponential, 1/4 and 1/16), unlimited average, quasi-peak ([CALC](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.CALC)). Its quasi-peak is a first-order attack/decay on dB values with settable attack and decay (`sa_core.c`), not the CISPR detector.
* Markers: up to 8 on the Ultra; delta, noise (per Hz), tracking, trace average; peak search, min/max left/right; marker ops start/stop/center/span/ref level.
* MEASURE presets ([MEASURE](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.MEASURE), [MEASURE2](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.MEASURE2)): harmonic (markers on H2–H4 in dBc), OIP3 (two tones, span 5 × spacing), phase noise (delta noise marker at an offset, dBc/Hz), SNR, −3 dB width, occupied width, AM, FM, THD, channel power (3 channels with ACPR in dBc), linearity, noise figure (Ultra).
* Trigger: auto/normal/single, level (or a trace as the level), edge, pre/mid/post position, beep, auto-save.
* Waterfall: last 40 or 80 scans.

**Rigol DSA815 / DSA832** ([data sheet](https://res.cloudinary.com/iwh/image/upload/q_auto,g_center/assets/1/26/DSA800_DataSheet_2017.pdf), [user's guide](https://www.manualsdir.com/manuals/841586/rigol-dsa875.html)).
* Keys: FREQ, SPAN, AMPT; BW/Det, Sweep/Trig, Trace/P/F, TG; Meas, Meas Setup, Demod; Marker, Marker→, Marker Fctn, Peak; System, Storage, Auto.
* RBW 10 Hz–1 MHz (1-3-10); VBW 1 Hz–3 MHz; V/R ratio; filter Gauss or EMI (200 Hz / 9 kHz / 120 kHz, −6 dB); 601 points; 3 traces + math.
* Detectors: pos peak, neg peak, sample, normal, RMS avg, voltage avg, quasi-peak (EMI option). Trace types: clear write, max hold, min hold, video avg (log), power avg, freeze, blank. Math A−B, A ± constant.
* Markers: 4; normal, delta, delta pair, span pair; noise marker (1 Hz), N dB BW, frequency counter; peak: next, left, right, min, peak-peak, continuous, threshold, excursion, peak table.
* AMK option: T-Power, ACP, channel power, OBW (power ratio 1–99.99 %, default 99 %), EBW, C/N, harmonic distortion, TOI; pass/fail; VSWR kit with a bridge; AM/FM audio demod.

**Rigol RSA3000 / RSA5000** ([RSA5000 data sheet](https://www.rigol.com/dam/global/downloads/brochures/en/data-sheet/spectrum-analyzers/RSA5000_DataSheet_EN.pdf), [RSA5000 user guide](https://www.rigol.com/dam/global/downloads/brochures/en/user-manual/spectrum-analyzers/RSA5000-UserGuide.pdf), [RSA3000 data sheet](https://www.rigol.com/dam/global/downloads/brochures/en/data-sheet/spectrum-analyzers/RSA3000_Datasheet_EN.pdf)).
* Modes: GPSA (swept), RTSA (real-time: normal, density, spectrogram, density spectrogram, PvT, PvT spectrum, PvT spectrogram), EMI, VSA (RSA5000 option), VNA (N models).
* RBW 1 Hz–10 MHz, Span/RBW ratio 2–10,000 (default 106), VBW/RBW ratio; FFT sweeps below 1 kHz RBW; 101–10,001 points (default 801); 6 traces; 8 markers.
* Averaging modes: log, RMS, scalar (voltage). Markers: position, delta, fixed; band functions noise, band power, band density; marker counter with gate time; N dB (default −3.01 dB); peak threshold (default −90 dBm) and excursion (default 6 dB).
* Real-time: 10/25/40 MHz bandwidth, 146,484 FFT/s, 100 % POI 7.45 µs; windows Hanning, Blackman-Harris, rectangular, flattop, Kaiser, Gaussian; density 0–100 % with persistence 32 ms–10 s or infinite, palettes, highest/lowest density hue, curve non-linearity, auto adjust; frequency mask trigger (enter, leave, inside, outside).
* EMI: CISPR 16-1-1 detectors (pos/neg peak, average, quasi-peak, CISPR average, RMS average), −6 dB bandwidths 200 Hz/9 kHz/120 kHz/1 MHz, signal table, scan table, limit tests, report.
* VSA: FSK, MSK, PSK, QAM, ASK; residual EVM < 1.5 % (QPSK, 100 kHz).

**Siglent SSA3000X, SSA3000X Plus, SSA3000X-R, SSA5000A** ([features table](https://siglentna.com/application-note/analyzer-features-and-options-table/), [SSA3000X Plus](https://siglentna.com/spectrum-analyzers/ssa3000x-plus/), [Plus data sheet](https://siglentna.com/download/15114/), [X-R data sheet](https://siglentna.com/download/23370/), [SSA5000A data sheet](https://siglentna.com/download/31360/)).
* Keys: Frequency, Span, Amplitude, Auto Tune; BW (RBW, VBW, average type log power / power / voltage), Trace, Sweep, Detect, Trigger, Limit, TG, Demod; Marker, Marker→, Marker Fn, Peak; Meas, Meas Setup; System, Mode, Display, File.
* Plus: RBW 1 Hz–1 MHz (FFT for 1 Hz–10 kHz), 751 points, 4 traces, 8 markers with marker table; detectors pos/neg peak, sample, normal, average (voltage/RMS/video), quasi-peak.
* AMK: channel power (integration BW, PSD), ACPR (main channel, adjacent channel, spacing), OBW (with transmit frequency error), T-Power, TOI, spectrum monitor (waterfall), CNR, harmonics (to the 10th).
* EMI mode: frequency scan, meter and signal list; peak, voltage average, quasi-peak; dwell time; limit lines; EN550xx / FCC presets.
* TG 100 kHz–fmax with normalisation; reflection option with a bridge (VSWR, return loss).
* Modulation analysis: AM/FM/PM; digital (2ASK, FSK, GMSK, PSK, APSK, QAM up to 256) with constellation, eye, EVM, magnitude/phase error, I/Q offset.
* X-R and SSA5000A: real-time 25/40 MHz, 100 % POI 7.20 µs, density, 3D + spectrogram, PvT, frequency mask trigger (greater/less than, inside/outside mask; stop or beep).

**Keysight X-Series, N9320B, FieldFox** ([MXA data sheet](https://www.keysight.com/content/dam/keysight/en/doc/ungate/data-sheets/5992-1255.pdf), [MXA specifications](https://www.keysight.com/us/en/assets/9018-04846/technical-specifications/9018-04846.pdf), [N9320B guide](https://xdevs.com/doc/HP_Agilent_Keysight/N9320_90007%20English%20_%202014-09-01%20_%20PDF%205.29%20MB%20c20140813%20%5B218%5D.pdf), [FieldFox SA help](https://helpfiles.keysight.com/csg/D_Series_FieldFox_WebHelp/n9918-90020/ch9_sa/ch9_sa.htm)).
* X-Series: RBW 1 Hz–3 MHz in 10 % steps (−3.01 dB), noise bandwidth / RBW = 1.056 ± 2 %, four filter kinds (swept or FFT, Gaussian or flattop); detectors normal, peak, sample, negative peak, average (RMS, voltage or log scale); up to 100,001 points; PowerSuite: channel power, OBW, ACP (up to 6 offsets), CCDF, harmonics (to the 10th, THD %), TOI, burst power, spurious emissions, SEM; EMC option with CISPR bandwidths; real-time option with frequency mask trigger.
* N9320B: 4 traces, 12 markers (normal, delta, delta pair, span pair), frequency counter, phase-noise and noise marker functions, marker and peak tables, N dB points; channel power, OBW (99 % or x dB, transmit frequency error), ACP, TOI, SEM; limit lines; corrections (antenna, cable); auto rules for detector and average type (below).
* FieldFox: 4 traces, 6 markers, noise and band power markers; CHP, OBW, ACPR, SEM; interference analyzer (spectrogram, waterfall, record/playback), real-time option (density), I/Q analyzer (FFT windows from uniform to Kaiser-Bessel and flat top), channel scanner (power of up to 20 channels), tune and listen.

**Rohde & Schwarz FPC, FPH, FSV3000, FSW** ([FPC manual](https://scdn.rohde-schwarz.com/ur/pws/dl_downloads/pdm/cl_manuals/user_manual/1178_4130_01/FPC_UserManual_en_13.pdf), [FPH specs](https://scdn.rohde-schwarz.com/ur/pws/dl_downloads/pdm/cl_brochures_and_datasheets/specifications/3607_2149_22/Spectrum-Rider-FPH_specs_en_3607-2149-22_v2100.pdf), [FSV3000 specs](https://scdn.rohde-schwarz.com/ur/pws/dl_downloads/pdm/cl_brochures_and_datasheets/specifications/5216_1334_22/FSV3000_specs_en_5216-1334-22_v1601.pdf), [FSW specs](https://scdn.rohde-schwarz.com/ur/pws/dl_downloads/pdm/cl_brochures_and_datasheets/specifications/5215_6749_22/FSW_specs_en_5215-6749-22_v1701.pdf)).
* FPC: keys Freq, Span, Ampt, BW, Sweep, Trace, Lines, Meas, Mkr, Mkr→, Mode, Setup. RBW 1 Hz–3 MHz, Gaussian; FFT mode is used for RBW ≤ 300 kHz unless zero span or gated; 1183 points. 2 live and 3 memory traces; trace modes clear/write (auto peak), max hold (max peak), min hold (min peak), average (sample), view, blank; detectors auto peak, max peak, min peak, RMS, sample. 6 markers; noise marker (dBm/Hz from the marker pixel and 4 on each side), frequency count, N dB down, marker demodulation. Channel power, OBW (RBW 1–4 % of channel BW, VBW ≥ 3 RBW, RMS detector), TOI, harmonic distortion, AM depth, spectrogram (1024 frames). Receiver application: CISPR bandwidths chosen by band (< 150 kHz → 200 Hz, to 30 MHz → 9 kHz, to 1 GHz → 120 kHz, above → 1 MHz), max peak, average, RMS, quasi-peak.
* FPH: 711 points, 4 traces, detectors max/min/auto peak, sample, RMS; options for demodulation, interference analysis, receiver/EMI (K43, with quasi-peak).
* FSV3000 / FSW: 6 traces; detectors max/min/auto peak, sample, RMS, average (FSW with K54: quasi-peak, RMS average, CISPR average); spectrogram trace; options for phase noise (K40), EMI (K54), VSA (K70), real-time with persistence and frequency mask trigger (FSW).

**Tektronix RSA306B, RSA5000B** (SignalVu-PC).
tek.com refused automated reads; the facts below come from a review and data-sheet copies ([eeNews review](https://www.eenewseurope.com/en/review-tektronix-rsa306-spectrum-analyser-part-1/), [TekWiki SignalVu-PC](https://w140.com/tekwiki/wiki/SignalVu-PC)) and are partly **unverified**.
* RSA306B: 40 MHz real-time bandwidth, DPX spectrum (density bitmap) and DPX spectrogram, RF power trigger. RBW shapes Kaiser, −6 dB MIL, CISPR, Blackman-Harris 4B, uniform, flat top. Detectors +peak, −peak, ±peak, avg (VRMS), avg (of logs, reads noise 2.51 dB low), sample, CISPR. Trace functions normal, average, max hold, min hold. Measurements: channel power, ACLR, MCPR, OBW, x dB BW, spurious, CCDF, AM/FM/PM, SEM; options for pulse, modulation, EMC. Files: `.tiq`, `.r3f`, `.mat`, `.csv`.
* RSA5000B: up to 165 MHz real-time, DPX up to 3,125,000 spectra/s (0.434 µs POI with the option), density trigger, frequency mask trigger (option 52).

**Signal Hound BB60, SM200, Spike** ([Spike manual](https://signalhound.com/sigdownloads/Spike/docs/html/index.html), [SCPI](https://signalhound.com/sigdownloads/Spike/docs/html/scpi_programming.html), [BB API measurement types](https://signalhound.com/sigdownloads/SDK/online_docs/bb_api/measurement_types.html)).
* Modes: swept SA, real-time SA (50 % overlap FFTs, no blind time across 27 MHz; 100 % POI 4.8 µs at 631 kHz RBW on the BB60C), zero span (AM/FM/PM and I/Q vs time, CCDF), harmonics (THD = RMS of the first nine harmonics over the fundamental), scalar network analysis, phase noise, analog and digital demodulation, EMC pre-compliance, interference hunting, SEM, noise figure.
* Video processing: detector average, min/max, min, max; units log, voltage, power, sample. RBW shapes flat top (most accurate, 3 dB), Nuttall (fastest, ~0.8 dB scalloping), CISPR (Gaussian, 6 dB).
* 6 traces, 9 markers (normal/delta, noise, channel power, N dB); peak table up to 99; limit lines from CSV.
* I/Q recordings in **SigMF** (default since v4.0.12) or raw 16-bit; sweep recordings `.shr`.
* EMC: peak, quasi-peak (CISPR 16-1 and ANSI C63.2, digital filters), average; charge/discharge time constants per band (the source of [cispr.json](../workspace/custom_fw/tests/spectrum/reference/cispr.json)).

**PicoScope 6/7 spectrum mode** ([Pico spectrum analyzer page](https://www.picotech.com/library/oscilloscopes/spectrum-analyzer), [measurements](https://www.picotech.com/library/knowledge-bases/oscilloscopes/measurements)).
* Bins 128 up to half the buffer, at most 1,048,576; windows Blackman, Gaussian, triangular, Hamming, Hann, Blackman-Harris, flat-top, rectangular; display magnitude, average, peak hold; scale linear V or dBV, dBu, dBm (into a chosen load), arbitrary dB.
* Measurements: amplitude and frequency at peak, total power, THD % and dB, THD+N, SNR, SINAD, SFDR (to the second-largest component, harmonic or not), IMD; parameters: highest harmonic, harmonic search range, harmonic noise floor, statistics.

### 3.3 Features shared by the families

| Feature | tinySA | Rigol DSA800 | Rigol RSA | Siglent SSA | Keysight | R&S | Tek RSA | Signal Hound | PicoScope |
|---|---|---|---|---|---|---|---|---|---|
| Center/span/start/stop, zero span | yes | yes | yes | yes | yes | yes | yes | yes | zoom only |
| RBW / VBW control | yes / Ultra | yes | yes | yes | yes | yes | yes | yes | via bins |
| Detector choice | no (calc only) | 7 | 7 | 6 | 5 + EMC | 5–8 | 7 | 4 × 4 units | no |
| Traces | 4 | 3 + math | 6 | 4–6 | 4–6 | 2+3 to 6 | 3 + math | 6 | 1 per channel |
| Max/min hold, average | yes | yes | yes | yes | yes | yes | yes | yes | peak hold, average |
| Markers | 4–8 | 4 | 8 | 8 | 6–12 | 6 | 5 | 9 | rulers |
| Noise marker, N dB, counter | noise | yes | yes | yes | yes | yes | yes | yes | no |
| Channel power, ACPR, OBW | CHP+ACPR, OBW | option | option | option | yes | yes | yes | yes | total power |
| Harmonics/THD, TOI | yes | option | option | option | yes | yes | spurious | yes | THD, IMD, SFDR, SINAD |
| Phase noise | marker preset | noise marker | band density | noise marker | marker / app | marker / K40 | option | mode | no |
| Waterfall / spectrogram | yes | no | yes | monitor | FieldFox | yes | yes | yes | no |
| Density / persistence | no | no | yes | X-R | FieldFox RT | FSW RT | DPX | real-time | no |
| Frequency mask trigger | no | no | yes | X-R | RT option | FSW RT | option | zero span | no |
| Limit lines, pass/fail | tables | yes | yes | yes | yes | yes | yes | yes | mask (scope) |
| EMI detectors | QP-like | option | option | option | EMC option | receiver | option | yes | no |
| Tracking generator | generator mode | TG models | TG models | yes | N9320B, FieldFox | FPC1500 | no | scalar NA | AWG (some) |
| Demod / VSA | AM/FM listen | AM/FM audio | VSA option | AMA/DMA | modes | options | options | yes | no |
| I/Q recording format | no | no | unverified | IQA | MAT/SDF/CSV | iq-tar | tiq, r3f, mat | **SigMF** | CSV, MAT |

## 4. Algorithm definitions

Notation: x[n] the record in volts (n = 0 … N−1), fs the sample rate, w[n] the window
(peak 1), S1 = Σ w, S2 = Σ w², X[k] = Σ x[n] w[n] e^(−j2πkn/N_FFT), N_FFT ≥ N (zero padding),
Δf = fs / N_FFT, R the reference impedance.

### 4.1 Bins, RBW and windows

* **Bin spacing** Δf = fs / N_FFT. Zero padding makes it finer and draws a smoother curve,
  but does not separate two tones closer than the RBW. It must not be shown as RBW.
* **Noise-equivalent RBW** (ENBW): ENBW_Hz = fs · S2 / S1² = ENBW_bins · fs / N, with
  ENBW_bins = N · S2 / S1² (Heinzel's NENBW). This is the bandwidth that a white noise level
  must be divided by to give a density, and the one channel power and the noise marker use.
* **−3 dB RBW**: the full width of the window's main lobe at half power, B3_bins · fs / N.
  Swept analyzers label RBW by this width (Keysight: "−3.01 dB"); CISPR filters by the −6 dB
  width. For a Gaussian-like RBW, ENBW / B3 ≈ 1.06 (Keysight: 1.056 for its FFT filters;
  1.128 for a 4-pole analog filter).
* **Choosing N for a target RBW**: N = B3_bins · fs / RBW. An RBW that would need more
  samples than the record holds is not available at that fs, and the UI must not offer it
  (the spec: no selectable RBW that cannot really be delivered).
* **Window table** (computed; [windows.json](../workspace/custom_fw/tests/spectrum/reference/windows.json); periodic windows, N = 4096):

| Window | Coherent gain | CG dB | ENBW bins | −3 dB width | −6 dB width | Scalloping loss dB | Worst-case processing loss dB | Highest side lobe dB | Fall-off dB/oct | Side lobe with Q15 coefficients |
|---|---|---|---|---|---|---|---|---|---|---|
| Rectangular | 1.0000 | 0.00 | 1.0000 | 0.8859 | 1.2067 | 3.9224 | 3.92 | −13.3 | −6 | −13.3 |
| Hann | 0.5000 | −6.02 | 1.5000 | 1.4406 | 2.0000 | 1.4236 | 3.18 | −31.5 | −18 | −31.5 |
| Hamming | 0.5400 | −5.35 | 1.3628 | 1.3030 | 1.8152 | 1.7514 | 3.10 | −42.7 | −6 | −42.7 |
| Blackman | 0.4200 | −7.54 | 1.7268 | 1.6437 | 2.2988 | 1.0989 | 3.47 | −58.1 | −18 | −58.1 |
| Blackman-Harris 4-term (−92 dB) | 0.3588 | −8.90 | 2.0044 | 1.8994 | 2.6664 | 0.8256 | 3.85 | −92.0 | −6 ¹ | −91.9 |
| Flat top (scipy / MATLAB flattopwin) | 0.2156 | −13.33 | 3.7702 | 3.7247 | 4.5829 | 0.0098 | 5.77 | −93.0 | −6 ¹ | −92.8 |
| Kaiser β = 9.0 | 0.4116 | −7.71 | 1.7576 | 1.6704 | 2.3393 | 1.0655 | 3.51 | −66.3 | −6 | −66.3 |
| Gaussian α = 2.5 (σ = N/5) | 0.4951 | −6.11 | 1.4456 | 1.3732 | 1.9215 | 1.5802 | 3.18 | −43.3 | −6 | −43.3 |
| Bartlett | 0.5000 | −6.02 | 1.3333 | 1.2757 | 1.7718 | 1.8242 | 3.07 | −26.5 | −12 | −26.5 |
| Nuttall (Heinzel's Nuttall4c) | 0.3636 | −8.79 | 1.9761 | 1.8719 | 2.6287 | 0.8506 | 3.81 | −98.2 | −6 ¹ | −97.8 |
| Tukey α = 0.5 | 0.7500 | −2.50 | 1.2222 | 1.1501 | 1.5726 | 2.2384 | 3.11 | −15.1 | −18 | −15.1 |

¹ Asymptotic value (discontinuous edge); a fit over 16–1024 bins gives about −5 dB/oct because
the far side lobes of these windows are still coming down there.

Widths are in bins at −3.0103 dB (half power) and −6.0206 dB (half amplitude); windows.json
also has them at exactly −3.00 and −6.00 dB, the levels the published tables use. Variants
in the file: exact Blackman, Kaiser α = 2, 3, 4 (β = πα), Gaussian α = 3 and 3.5, Tukey 0.25
and 0.75, and the flat tops HFT95, HFT90D and FTSRS (SR785).

Cross-check against the published tables (computed − published, in the file):
* **Heinzel 2002** (Tables 2 and 4, 4 decimals): ENBW, −3 dB width and emax agree to
  0.0001 for every window it lists (rectangular, Bartlett, Hann, Hamming, BH92, Nuttall4c,
  Kaiser α 2/3/4, HFT95, HFT90D, FTSRS); peak side lobes within 0.07 dB. One definitional
  difference: for HFT90D Heinzel's emax is −0.0039 dB, the largest deviation inside ±0.5 bin
  computed here is +0.0041 dB.
* **Harris 1978** (Table I, 2 decimals, side lobes rounded to whole dB): agreement to the
  rounding for rectangular, triangle, Hann, Hamming, Blackman, Blackman-Harris, Kaiser,
  Tukey. Two lines of Harris' table do not match his own definitions: the **exact Blackman**
  line (−51 dB; the window's highest side lobe is −68.2 dB, a known misprint) and the
  **Gaussian** lines (e.g. coherent gain 0.51 for α = 2.5, while his eq. 44b gives
  √(2π)/(2α) = 0.501 before truncation; ENBW differs by 0.06–0.08 bins). The values here
  follow the definitions.
* The Q15 column shows that rounding the coefficients to Q15 costs at most 0.4 dB of side
  lobe suppression (Nuttall, flat top): Q15 window tables are good enough for 8-bit data.
* scopehal's FFT filter uses 1.862, 2.013 and 2.805 as amplitude corrections for Hamming,
  Hann and Blackman-Harris; the exact values 1/CG are 1.852, 2.000 and 2.787
  (0.05–0.06 dB off). Use the computed constants.

### 4.2 Amplitude, power and units

Per bin, with the one-sided spectrum (Heinzel eq. 23, 24):

| Quantity | Formula | Unit |
|---|---|---|
| Amplitude of a sine on bin k | A = 2 \|X[k]\| / S1 (= 2 \|X\| / (N · CG)) | V peak |
| Power spectrum | PS[k] = 2 \|X[k]\|² / S1² | V² rms in the RBW |
| Power spectral density | PSD[k] = 2 \|X[k]\|² / (fs · S2) = PS[k] / ENBW_Hz | V²/Hz |
| Linear spectral density | LSD = √PSD | V/√Hz |
| Power into R | P = PS / R | W |

Conversions (V rms; R the reference impedance):

| Unit | From V rms | Notes |
|---|---|---|
| dBV | 20·log10(V / 1 V) | |
| dBmV, dBµV | dBV + 60, dBV + 120 | |
| dBm | dBV + 30 − 10·log10(R) | 50 Ω: dBV + 13.0103; 75 Ω: + 11.2494; 600 Ω: + 2.2185 |
| dBu | dBV + 2.2185 | 0.7746 V, independent of the load |
| dBFS | 20·log10(A / A_FS) | A_FS = 128 codes = 5.12 div × V/div (peak of a full-scale sine) |
| dBc | level − carrier level | |
| dBm/Hz | 10·log10(PSD / R / 1 mW) | needs the same R |
| dBc/Hz | dBm/Hz at an offset − carrier dBm | |

* A full-scale sine at V/div: 3.62 × V/div rms; at 2 mV/div that is 7.24 mV rms =
  −42.8 dBV = −29.8 dBm (50 Ω, terminated). One ADC step is V/div / 25 (80 µV at 2 mV/div).
* **The scope input is 1 MΩ.** dBm of a 50 Ω source is right only with a 50 Ω feed-through
  terminator at the BNC (an open 50 Ω source reads 6 dB high on 1 MΩ). The spectrum mode
  must ask for the reference impedance and say whether a terminator is assumed. "High
  impedance" mode shows V, dBV, dBµV only.
* Probe factor, external attenuation, amplifier gain and cable loss are additive dB
  corrections; frequency-dependent corrections (transducer, antenna factor, probe factor
  tables) are interpolated linearly in dB over log frequency. Software corrections never
  change what the input can take.

### 4.3 Display points and detectors

A display trace has K points from f_start to f_stop, spacing Δp = (f_stop − f_start) / (K − 1).
Point i covers the bucket [f_i − Δp/2, f_i + Δp/2]; the bins whose centres fall into it form
B_i (AN150: "bucket width = span / (trace points − 1)").

| Detector | Value of point i | On noise |
|---|---|---|
| Sample | PS of the bin nearest f_i | the true mean, scattered; misses narrow signals when Δp > RBW |
| Positive peak | max over B_i | reads high |
| Negative peak | min over B_i | reads low |
| Normal (rosenfell) | if the values in B_i rise and fall (an interior maximum and the trace going both up and down), even buckets show the minimum and remember the maximum, odd buckets show the larger of their own and the remembered maximum; if they only rise or only fall, the peak (AN150, verbatim definition in [Sources](#10-sources)) | shows the noise band; vendors disagree on which parity shows the max (DSA800 vs RSA5000 guides), which does not matter |
| RMS (power average) | mean of PS over B_i | true noise power per RBW |
| Voltage average | (mean of √PS over B_i)² | noise 1.05 dB low (Rayleigh mean, 10·log10(π/4)) |
| Log average | mean of 10·log10(PS) over B_i | noise 2.51 dB low (AN1303) |
| Quasi-peak | per frequency over time, not over bins ([§5.5](#55-emi-scanner)) | |

* When there are fewer bins than display points (Δp < Δf), every detector reduces to
  interpolation between bins; the trace must say so ("bins < points").
* Auto detector (as the N9320B and FPC choose it): clear/write → normal (auto peak),
  max hold → positive peak, min hold → negative peak, power average → RMS; the noise
  marker, channel power and ACPR force RMS.
* All detectors work on PS (linear power); the dB conversion is done last. On the scope,
  PS is an integer (Q-format power) and the dB conversion one table lookup per point.

### 4.4 Trace modes

| Mode | Per display point, spectrum j |
|---|---|
| Clear/write (live) | T = D_j |
| Max hold / min hold | T = max(T, D_j) / min(T, D_j) |
| Max decay (tinySA) | hold the maximum for M spectra, then fall by a fixed step per spectrum |
| Average, repeat (N) | T = (1/N) Σ D_j over N spectra, then restart |
| Average, exponential | T = T + (D_j − T) / N (AN150: ((n−1)/n)·A_prior + A_n/n) |
| Average scale | power (mean of PS: true noise), voltage (mean of √PS: −1.05 dB on noise), log ("video": mean of dB: −2.51 dB on noise). Power is right for noise and channel power; log is best for a sine near noise |
| View / freeze, blank | T unchanged / hidden |
| Reference (memory) | a stored trace |
| Math | A − B in dB (= ratio of powers), A + B as power sum, A ± constant, normalisation (A − reference) |

Noise statistics, for deciding how many averages a measurement needs (AN1303): the standard
deviation of one log-scaled noise sample is 5.57 dB; averaging N spectra gives 4.35 dB/√N
(power) and 5.57 dB/√N (log).

### 4.5 VBW and trace averaging

* In a swept analyzer the VBW is a first-order low-pass after the envelope detector
  (AN150, R&S). VBW ≥ 3 × RBW is needed for power measurements (RMS detector); VBW ≤ RBW / 10
  smooths noise.
* A burst FFT analyzer has no video signal. Its spectra can only be averaged. Equivalent
  number of averages: log-scaled noise with a video filter has σ = 9.3 dB·√(VBW/RBW) for
  VBW ≤ RBW/3 (AN1303); log averaging of N spectra gives 5.57 dB/√N. Equal σ gives
  **N ≈ 0.36 × RBW / VBW** (VBW = RBW/10 → 4 spectra; RBW/100 → 36). This derivation is
  ours, from AN1303's two numbers.
* The spectra come from Welch segments of one record (overlap 50 % for Hann, 60–75 % for
  Blackman-Harris and flat top; segments overlapping more than that are not independent)
  and then from successive records. Across records there is dead time, so the "time
  constant" of the averaging is in spectra, not seconds.
* The UI says "VBW (averaging N spectra)" and never presents smoothing as a narrower RBW.

### 4.6 Markers

* **Peak search** with a threshold (ignore points under it) and an excursion (a peak must
  rise this many dB above the lowest point between it and the next higher peak; Rigol
  default 6 dB). Next peak, next left/right, minimum, peak table sorted by level or
  frequency.
* **Peak interpolation** for frequency and level, between bins: parabolic fit to the dB
  values of bins k−1, k, k+1: δ = 0.5·(a − c) / (a − 2b + c), level b − 0.25·(a − c)·δ.
  Window-specific exact forms exist (Hann: δ = (2r − 1)/(r + 1), r = \|X[k±1]\| / \|X[k]\|,
  Grandke 1983), and the amplitude can be corrected with the window response at δ
  (windows.json has it as the scalloping figures). The result is an estimate: its error
  grows with noise and with nearby signals, and the frequency is only as good as the sample
  clock (tens of ppm, not measured). It must not be called a frequency counter. A counter
  is the existing crossings / phase method (dsp.c `dsp_est_freq`) over a whole record.
* **Noise marker**: average PS over ±n points around the marker (FPC: ±4 pixels; N9320B: 5 %
  of the trace), RMS, then divide by ENBW_Hz → V²/Hz → dBm/Hz (or dBV/√Hz). With a delta to a
  carrier: dBc/Hz. Valid only where the spectrum is flat: the marker must refuse to sit on a
  discrete signal.
* **Band power marker**: channel power ([§4.7](#47-channel-power-obw-x-db-bandwidth-acpr)) over a band around the marker.
* **N dB bandwidth**: from the marker's level, the nearest crossings of (level − N dB) to the
  left and right, linear interpolation in dB; default 3.01 dB (RSA5000) or 3 dB (FPC).
* Marker → center / start / stop / ref level, delta → span: settings changes. **Harmonic
  markers** at k·f1, **sideband markers** at f1 ± m·Δ.
* **Validity**: each marker carries a status: above the noise by ≥ 6 dB or not; inside the
  calibrated range; inside nominal bandwidth or Extended; the record was clipped; possible
  alias ([§4.12](#412-aliases-and-adc-spurs)).

### 4.7 Channel power, OBW, x dB bandwidth, ACPR

* **Channel power** over [f_a, f_b]:
  P_V² = Σ_k c_k · PS[k] / ENBW_bins, with c_k = 1 inside, the covered fraction of the bin at
  the two edges. Why the division: white noise of density S gives E[PS] = S · ENBW_Hz per
  bin, so Σ PS over K bins counts each Hz ENBW_bins times; a sine's main lobe sums to
  A²/2 · ENBW_bins (Parseval). Keysight's form for swept traces is the same:
  P = (B_s / B_n) · (1/N) · Σ 10^(p_i/10) (AN1303). P_W = P_V² / R. **PSD** = P / (f_b − f_a).
* Settings that make it right: span 1.2–10 × channel bandwidth; RBW 1–4 % of the channel
  bandwidth (FPC manual); a window whose side lobes at the channel edge are below the
  dynamic range wanted; the RMS detector or no detector at all (integrate bins, not display
  points).
* **OBW**: total power P_tot over the span (bins, linear); the cumulative sum C(f); f_lo where
  C reaches (1 − p)/2 · P_tot, f_hi where it reaches (1 + p)/2 · P_tot (p = 99 %: 0.5 % and
  99.5 %), linear interpolation inside the bin. OBW = f_hi − f_lo; centre (f_lo + f_hi)/2;
  transmit frequency error = centre − CF (N9320B, FieldFox). The signal must lie wholly in
  the span.
* **x dB bandwidth** (OBW by level): the furthest frequencies, below and above the maximum,
  where the spectrum is x dB under the maximum (N9320B); for an N dB marker, the nearest.
  **Shape factor** = B_60 / B_3 (or any two levels).
* **ACPR / ACLR**: P_main over [fc − B_m/2, fc + B_m/2]; P_adj,± over
  [fc ± Δ − B_a/2, fc ± Δ + B_a/2]; alternates at ±2Δ (or their own spacing).
  ACPR_± = 10·log10(P_adj,± / P_main) dBc; also the absolute dBm (as in the user's Siglent
  reference: main −1.66 dBm, left −43.79 dBm = −42.13 dBc). Optional **noise correction**:
  subtract the scope's own noise power in each channel, measured with the input terminated
  at the same settings; if the reading is less than 3 dB above it, mark it "near noise".
* **Spectrum emission mask**: per offset segment, the peak (or integrated) power relative to
  the main channel power against a limit table.

### 4.8 Harmonics, THD, THD+N, SINAD, SNR, SFDR, ENOB

Definitions as in IEEE Std 1241 and ADI tutorial MT-003 (standard forms; the documents were
not re-read for this page). P_1 the fundamental's power, P_k the k-th harmonic's (each the sum
of its main-lobe bins, or a DFT exactly at k·f0 as dsp.c does), P_DC, P_tot the total power in
the measurement band, P_N the noise = P_tot − P_DC − P_1 − Σ P_k:

| Quantity | Definition |
|---|---|
| THD (THD-F) | √(Σ_{k=2..H} P_k / P_1); in % and 10·log10(Σ P_k / P_1) dB. H: up to the 10th (X-Series, RSA5000, SSA), 6th (FPC), 9th (Spike); never a harmonic above fs/2 or the verified bandwidth |
| THD+N | √((P_tot − P_DC − P_1) / P_1) |
| SINAD | 10·log10(P_1 / (P_tot − P_DC − P_1)) |
| SNR | 10·log10(P_1 / P_N), harmonics excluded |
| SFDR | P_1 − largest other component (harmonic or not), in dBc; or full scale − that component, in dBFS |
| ENOB | (SINAD − 1.76 + 20·log10(A_FS / A_1)) / 6.02: the full-scale correction makes it independent of the signal's level |
| Noise floor per bin | P_N / (number of noise bins); excluded bins (DC, fundamental, harmonics, their main lobes) are filled with that mean before summing |
| CNR | carrier power / noise power in a stated bandwidth (noise marker × bandwidth) |

Ideal 8-bit: SNR = 6.02 × 8 + 1.76 = 49.9 dB, ENOB 8. The existing Audio pane and dsp.c
already compute THD, THD+N, SNR, SINAD, ENOB this way ([EXPERIMENTAL.md](EXPERIMENTAL.md#audio-analyzer), [HARMONICS.md](HARMONICS.md)).

### 4.9 Intermodulation, TOI

Two tones f1 < f2 of equal output power P_tone (dBm each):

| Product | Frequencies | Result |
|---|---|---|
| IM2 | f2 − f1, f1 + f2 | OIP2 = 2·P_tone − P_IM2 |
| IM3 | 2f1 − f2, 2f2 − f1 | IMD3 = P_IM3 − P_tone (dBc, the worse of the two); OIP3 = P_tone + \|IMD3\|/2 = (3·P_tone − P_IM3)/2 |
| Input referred | | IIP3 = OIP3 − G, only when the gain G is known |

(R&S primer: IP_n = P_1 + d/(n − 1); products of order n rise n dB per dB.) Baseline: the
scope makes IM products itself (ADC non-linearity, front end). Measure the two-tone source
alone (or at two V/div settings: true DUT products keep their dBc, ADC products change with
the level at the ADC) before trusting a DUT's result. With an 8-bit ADC, IMD3 below about
−45 to −50 dBc is not measurable, so OIP3 − P_tone above about 22–25 dB is not.

### 4.10 Phase noise

L(Δf) in dBc/Hz = noise-marker density at carrier + Δf (dBm/Hz, RMS average of the bins
around the offset, divided by ENBW_Hz) − carrier power (dBm) (FPC: delta noise marker;
R&S primer: L = ½·S_Δφ). What limits it here, so it is experimental:
* the window's leakage: at an offset of m bins the carrier's side lobe must be under the
  noise (Blackman-Harris −92 dB, Nuttall −98 dB; offsets of at least 4–5 bins);
* the 8-bit noise floor per bin: −49.9 − 10·log10(N/2) − 10·log10(ENBW_bins) dBc for a
  full-scale carrier, then −10·log10(ENBW_Hz) for /Hz (example: N = 1M, BH4, fs = 100 MSa/s
  → ENBW 191 Hz → about −127 dBc/Hz at best, quantization only);
* the sample clock's own phase noise and jitter, which add 20·log10(f_in / f_clk) to the
  clock's phase noise, and the record length (lowest offset about 5 × RBW).

### 4.11 Spurious search

Peaks above a threshold (absolute or relative to the noise floor + margin) with an excursion,
in a frequency range; table of frequency, level, dBc to the carrier, and a classification
([§4.12](#412-aliases-and-adc-spurs)); CSV export.

### 4.12 Aliases and ADC spurs

* **Alias position**: a signal at f appears at f_a = \|f − k·fs\| folded into [0, fs/2]:
  f_a = \|((f + fs/2) mod fs) − fs/2\|.
* **Identifying an alias**: take a second record at another sample rate fs2. A real
  signal below fs/2 stays at f; an alias moves (by −k·Δfs, or +k·Δfs on the other side).
  The true frequency is a value f with \|f − k1·fs1\| = f_a1 and \|f − k2·fs2\| = f_a2 for
  some k1, k2 (search k up to f_max / fs); more rates remove ambiguity. phoenix ties fs to the
  time base and memory depth, so changing the time base (or memory depth) one step changes fs.
* **Time-interleaved ADC spurs** (M sub-ADCs at fs/M each): offset mismatch makes fixed tones
  at k·fs/M; gain and timing mismatch make images at ±f + k·fs/M, folded. M = 2: offset tone
  at fs/2, image at fs/2 − f. M = 4: offset tones at fs/4 and fs/2, images at fs/4 ± f and
  fs/2 − f. Gain-mismatch images are flat in frequency; timing-skew images grow 6 dB/octave
  with f. With one channel on, the DSO2000 is the M = 2 case: the FPGA asks the ADC to
  interleave its two converters and sets no timing or gain matching between them beyond each
  channel's full-scale value
  ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#what-the-fpga-writes-into-the-adc), inferred), so
  expect an offset tone at fs/2 and an image at fs/2 − f. The ADC is most likely an MXT2002,
  which can interleave (inferred); `workspace/tools/dsomod_rate.py` tells on a real record and
  gives the converters' offset, gain and timing mismatch with the image and fs/2 tone levels;
  a clean sine in single-channel mode at 1 GSa/s, looking at fs/2 − f and
  fs/4 ± f, is the spectral check.
* **Clock and fixed spurs**: lines that stay put with the input terminated: the FPGA's
  125 MHz clock and its harmonics, the generator's 200 MHz DDS clock (D models), switching
  supplies, the display. A **known-spur map** (measured with the input terminated, per
  sample rate and V/div) lets the trace mark them.
* **Harmonic identification**: a peak at k·f1 ± tolerance of a stronger peak f1.
* **Classification** per peak: confirmed (stays at two sample rates, inside the calibrated
  range), probable, possible alias (moves), possible harmonic, internal spur candidate (in
  the map), clipped acquisition (record touched the ADC limits), outside the calibrated range.
* **DC spur**: the record's mean (and the offset DAC's error) gives a DC bin; subtract the
  mean before the window, or blank bins under the window's main lobe half width.

### 4.13 Zero span and time-domain RF analysis

On one record: mix x[n] with e^(−j2π f_c n / fs) (DDC), low-pass with a Gaussian FIR whose
−3 dB bandwidth is the RBW (cutoff RBW/2 at baseband), decimate, envelope \|y\| → power vs
time in dBm, frequency vs time from the phase difference, phase vs time. Video filter = a
first-order low-pass on the envelope. Pulse values from the envelope: width at 50 %,
rise/fall 10–90 %, PRF from successive rising edges, duty cycle, on/off power, peak and
average power. The web page's SDR row already has the DDC (`sdrDdc`). It lasts one record:
results from separate records are never joined into one time axis.

### 4.14 Spectrogram, density, triggers

* **Spectrogram / waterfall**: one row per spectrum, colour = level ([§5.2](#52-waterfall)).
* **Density (DPX-like)**: a 2D histogram of how often the trace passed each pixel
  ([§5.1](#51-density-spectrum)).
* **Spectrum triggers** are software tests on computed spectra after the capture: band power
  above a level, a peak above a threshold, a frequency mask (upper/lower limit per frequency
  segment, enter/leave/inside/outside as Rigol defines them). Each test sees only captured
  records. Actions: freeze, save spectrum and raw record, screenshot, timestamp, beep, USB
  log, web notification, webhook. They must be named "post-capture" and never FPGA triggers.
  The real trigger is phoenix's (edge on CH1/CH2/external/line), which works in time domain.
* **Limit lines**: piecewise linear in dB over linear or log frequency; pass/fail per point
  (upper: trace > limit fails; lower: trace < limit fails), margin, failure count and history.

### 4.15 Tracking generator and scalar network analysis

* Gain: H(f) = X_CH2(f) / X_CH1(f) from single-frequency DFTs (Goertzel or dsp.c's integer DFT
  at exactly f) with CH1 at the DUT input: the generator's level errors cancel. Without CH1:
  the normalised response H(f) = X_DUT(f) / X_thru(f) from a stored thru sweep.
* Return loss with an external directional bridge: RL = −20·log10\|Γ\|, \|Γ\| = 10^(−RL/20),
  VSWR = (1 + \|Γ\|) / (1 − \|Γ\|); calibrated by an open (or short) giving \|Γ\| = 1. Scalar only:
  no phase of Γ, no Smith chart, no complex S-parameters.

### 4.16 Demodulation and VSA metrics

* AM depth from the envelope, FM deviation from the instantaneous frequency (existing SDR
  row, [EXPERIMENTAL.md](EXPERIMENTAL.md#sdr)).
* With r_k the measured and s_k the reference symbols after timing, carrier, gain and offset
  correction, e_k = r_k − s_k:
  * EVM rms % = 100·√(Σ\|e_k\|² / Σ\|s_k\|²) (normalised to the reference's mean power);
    EVM peak % = 100·max\|e_k\| / √(mean\|s_k\|²);
  * MER dB = 10·log10(Σ\|s_k\|² / Σ\|e_k\|²) (= SNR at the symbols);
  * magnitude error = rms of (\|r_k\| − \|s_k\|) / \|s\|_rms in %; phase error = rms of arg(r_k / s_k) in degrees;
  * frequency error = the carrier offset found; clock error = the symbol-rate offset in ppm;
  * I/Q origin offset = 10·log10(\|mean(r_k − s_k)\|² / mean\|s_k\|²) dB;
  * gain imbalance and quadrature error from a least-squares fit r = a·s + b·s* + c:
    gain imbalance 20·log10(\|a + b\| / \|a − b\|) dB, quadrature error from arg(a) − arg(b) (convention
    must be stated);
  * ρ (rho) = \|Σ r_k s_k*\|² / (Σ\|r_k\|² Σ\|s_k\|²) ≈ 1 / (1 + EVM²).

### 4.17 Recording formats

* **SigMF** (version 1.2.0, [schema](https://github.com/sigmf/SigMF)): a `.sigmf-data` file of
  samples and a `.sigmf-meta` JSON file. Required: `core:datatype` and `core:version`.
  `core:datatype` matches `(c|r)(f32|f64|i32|i16|u32|u16|i8|u8)(_le|_be)`: a raw 8-bit channel is
  `ri8`, an I/Q recording `ci16_le` or `cf32_le`. Global fields used here: `core:sample_rate`,
  `core:hw`, `core:recorder`, `core:description`, `core:num_channels`, `core:sha512`; per
  capture `core:sample_start`, `core:frequency` (centre of a DDC'd I/Q file), `core:datetime`;
  annotations for markers or detected signals (`core:freq_lower_edge`, `core:freq_upper_edge`,
  `core:label`). Volts per count, V/div, probe factor and coupling go into a namespaced
  extension field (e.g. `dsomod:volts_per_count`) declared in `core:extensions`. Signal Hound
  writes SigMF by default; inspectrum reads it. The SigMF specification text is CC-BY-SA-4.0:
  implementing the format is fine, copying the text into the repo is not needed.
* Keep the existing formats too: phoenix's record (`.bin`, Quick Fetch), CSV, WAV and I/Q WAV
  (SDR row), Bode CSV.

## 5. The six priority features: recipes

The user named six features to build first after the core FFT and display
(`spectrum_user_priorities.md`): density, waterfall, ACPR/channel power, tracking
generator, EMI scanner, VSA. Each recipe gives the algorithm, where it runs with numbers,
the honest limits, and the test vectors. "Estimated" times are from §7.3 and must be
replaced by benchmarks.

### 5.1 Density spectrum

Reference look: Rigol RSA "Density" (persistence 32 ms–10 s or infinite, palettes, highest
and lowest density hue, curve non-linearity, colour auto adjust, a colour bar).

**Algorithm**
1. Spectra: one per record, or several per record from Welch segments (a 4K record and
   512-point Hann segments at 50 % overlap give 15 spectra; they all cover the same 4 µs).
2. Each spectrum is turned into the display trace (K columns, e.g. 700) with the positive
   and negative peak of each column, converted to pixel rows (dB scale of the plot).
3. Hits: for column c, every row between the column's min and max, extended to meet the
   neighbouring columns' values (so the trace is a connected line, as DPX draws it), gets +1.
4. Accumulator H[c][r]: H ← H·d + hits·S, with d = exp(−Δt / τ) for persistence τ (Δt = the
   wall-clock time since the last spectrum; finite persistence) or d = 1 (infinite). Also keep
   the number of spectra N_s (decayed the same way).
5. Density p = H / (S·N_s) = the fraction of captured spectra that passed the pixel (0–100 %,
   as Rigol shows it).
6. Colour: x = (p − p_low) / (p_high − p_low) clipped to [0, 1] (lowest/highest density
   settings; auto adjust sets them to the smallest non-zero and the largest p);
   curve y = x^g, g = 10^((50 − NL) / 50) for non-linearity NL 0–100 (50 = linear,
   larger NL brightens rare events: our definition, documented in the UI); y indexes a
   256-entry palette (theme palettes; RGB565 on the scope). p = 0 shows the background.

**Where**
* Scope: H as uint16 in Q8.8 (S = 256) for 700 × 300 pixels = 420 KB, in the dsomod process
  or shared memory, not inside phoenix's heap. Per spectrum: hits about 700 columns × ~10
  rows; decay pass 210K multiply-shifts; palette mapping 210K lookups. Estimated 3–6 ms per
  displayed frame plus the FFTs: fine at phoenix's ~11 frames/s of 4K records (emulator), once
  the per-frame hook into phoenix's read loop exists ([§7.4](#74-where-the-samples-come-from)).
  Until then the source is Quick Fetch, about one 4K record per 0.6 s (emulator), and the
  density builds up correspondingly slowly.
* Web: the same with Float32Array and a canvas/WebGL image; spectra from deep records.

**Limits** (shown in the header)
* Density is over **captured spectra**, not over time: a 4K record at 1 GSa/s is 4 µs of
  signal per ~90 ms frame, an acquisition duty cycle of about 0.005 %. A signal that is on
  for 1 % of the time shows at about 1 % density only if records land on it at random.
  "Acq time" and the duty cycle are shown; no POI is claimed.
* Amplitude range: the 8-bit floor per bin (−80 dBFS at 4K with BH4) and the ADC's spurs.
* Persistence in seconds counts wall-clock time between spectra; with irregular readout the
  decay is uneven but correct in time.

**Tests** (`reference/` plan)
* Two tones alternating in a known pattern across synthetic records (A in 75 % of records,
  B in 25 %): with infinite persistence the density at A's peak pixel is 0.75 and at B's 0.25
  exactly (integer counts).
* Persistence: a tone present for 20 spectra, then absent: after τ of wall-clock time its
  density falls to e^(−1) = 36.8 % of the start (± one frame).
* Noise only: the column histogram of 10·log10(PS) for exponential (chi-square 2) power
  follows the log-exponential density p(L) = (ln10/10)·10^(L/10)·exp(−10^(L/10)) (L in dB
  relative to the mean); compare bin by bin with NumPy (tolerance from the counts).
* Colour mapping: fixed (p_low, p_high, NL) → palette index table for p = 0, 0.01, …, 1.

### 5.2 Waterfall

**Algorithm**: one row per spectrum: the display trace (positive peak or RMS per column) →
level index = clamp((dB − (ref − range)) / range · 255) → palette. A ring buffer of H rows;
each row stores its acquisition time (the read time: the record header's trigger time is
empty in phoenix 20250418) and the gap to the previous row. A gap larger than 1.5 × the
median frame time is drawn as a thin separator line, and the time axis shows real times, so
missing acquisition time is visible. Pause (stop adding rows), replay (scroll the history,
the spectrum pane shows the chosen row), a marker on a row reads time, frequency and level.
Auto contrast: ref = 99.9th percentile of the visible rows, bottom = 5th percentile
(noise), or manual. Palettes: neon, rainbow, thermal, inferno, viridis, turbo, grayscale,
CRT green, amber (from the theme's palette list).

**Where**: scope: rows as uint8 (0.5 dB steps → 127.5 dB range), 700 columns × 200 rows =
140 KB; drawing a new row = one memmove of the image or a ring index (no full redraw).
Web: the existing Analyzer waterfall (one row per read) extended with timestamps, gaps,
history and a large FFT.

**Limits**: rows are records with dead time between them; the scroll speed is the readout
rate (≈ 11/s at best natively from phoenix's 4K frames, one per 1–3 s from Quick Fetch at
40K, seconds for deep records). Signals between records are not seen.

**Tests**: a chirp across successive records (f rising linearly per record) gives a straight
line whose slope matches; timestamps strictly increase; an injected delay produces exactly
one gap separator; level index of a known dB value with a given ref/range.

### 5.3 ACPR and channel power

**Algorithm**: [§4.7](#47-channel-power-obw-x-db-bandwidth-acpr). Results table as in the
Siglent reference: main channel dBm (or dBV with high impedance), left and right channel dBm
and dBc, alternates if set, main/adjacent bandwidth and spacing; vertical lines and brackets
on the plot at the channel edges. Multi-channel power: the same sum per channel in a list
(like the FieldFox channel scanner).

**Where**: scope, from the Q15/Q31 FFT's power bins: integer sums (int64) per channel and one
float conversion per result. FFT sizes 4K–64K natively; web for longer records.

**Settings check** (warnings in the table):
* RBW ≤ 4 % of the main channel bandwidth (FPC); else "RBW too wide".
* Window: the main channel's leakage into the adjacent channel is the window's side-lobe
  level at the distance between the channels' edges; Blackman-Harris or Nuttall
  (−92/−98 dB) for ACPR, flat top for CW channel power.
* fs ≥ 2.5 × the highest channel edge; all channels inside the nominal bandwidth (else marked
  Extended / uncalibrated).

**Limits**: the 8-bit ADC sets the deepest ACPR. Example (ideal quantization only): fs =
100 MSa/s, 5 MHz channels; a noise-like main signal must stay ~10 dB under full scale for its
peaks (crest factor), so P_main ≈ −10 dB relative to a full-scale sine; the ADC noise in a
5 MHz adjacent channel is −49.9 + 10·log10(5/50) = −59.9 dB; ACPR floor ≈ −50 dBc. Real ADC
noise, spurs and the ADC's own spectral regrowth will make it worse (−40 to −45 dBc is a
reasonable expectation; to measure). Noise correction can gain a few dB where the reading is
well above the scope's own noise.

**Tests**
* Sine of amplitude A (any frequency, on or between bins) inside the main channel:
  channel power = A²/2 / R within 0.01 dB for every window (checks the ENBW division).
* White Gaussian noise of variance σ² (flat to fs/2): power in a band B = σ²·B/(fs/2) within
  the statistical tolerance (average enough spectra for ±0.1 dB).
* Band-limited noise built in the frequency domain: main channel at 0 dB, adjacent channels at
  −40 dBc, nothing else → ACPR −40.0 ± 0.2 dBc; the same at 8 bits → the quantization floor
  in the adjacent channel matches the formula above.
* Channel edges that cut bins (fractional weights): a flat PSD gives power ∝ bandwidth to
  1e-6.
* Leakage: a sine in the main channel, nothing in the adjacent one: ACPR below the window's
  side-lobe bound (e.g. < −90 dBc for BH4 in float, the Q15 engine within 1 dB of it).

### 5.4 Tracking generator (scalar network analysis)

**Hardware range**: D models only. The generator is a DDS with a 200 MHz clock and a 12-bit
table; bode.c sweeps it from 1 Hz to 25 MHz, and frequencies needing a time base slower than
50 ms/div (below about 4.3 Hz) are skipped (phoenix's scan mode). So the TG range is about
5 Hz – 25 MHz; above 25 MHz only an external generator works (SCPI generator, or the EXT
module with an Si5351/AD9850). The generator's real output amplitude, flatness and harmonic
content on a real scope are not known (not measured).

**Algorithm** (extends bode.c; one background job, no SCPI from menu commands):
1. Points: linear or logarithmic, 11–401 (stepped sweep; each point is a set frequency).
2. Per point: set `:DDS:FREQ`; time base so that the record holds ≥ 10 periods and fs ≥ 10·f
   where possible (4K memory); wait for a fresh record; CH1 = DUT input (generator through a
   T), CH2 = DUT output.
3. Single-frequency DFT at exactly f on both channels (Hann or BH4), gain G = 20·log10\|X2/X1\|,
   phase arg(X2/X1) (phase is a by-product; the TG screen shows gain).
4. Auto-range: CH2's V/div per point so the signal fills 2–7 divisions (bode.c does it);
   because each point is one tone, gain stepping really extends the range (unlike HDR on
   simultaneous signals).
5. Normalisation: a thru sweep stored as the reference; normalised trace = G − G_thru.
   Reference trace (memory), trace math.
6. Results: insertion loss at a marker, maximum gain, −3 dB bandwidth (crossings of
   max − 3 dB, interpolated in log f), passband ripple (max − min in a band), stopband
   attenuation (min in a band), cutoff, notch depth and frequency, cable loss at a frequency.
7. Limit lines with pass/fail per point, a Pass/Fail table (point, frequency, value, limit,
   pass), pass count and P/F ratio (the user's Rigol reference).
* Experimental fast mode: one record of a multisine (Schroeder phases) or a log chirp played
  from an ARB slot; the ratio of the two channels' FFTs gives the response at all tones in
  one record. Its usable band depends on the generator's DAC and output filter (unknown),
  so it stays experimental until measured.

**Where**: the sweep on the scope (bode.c's job); the plot in the spectrum screen (and in the
web page from the CSV / API).

**Limits**: scalar only (gain; phase relative CH2/CH1, not a calibrated S21 phase); 1 MΩ
inputs: a 50 Ω DUT needs a 50 Ω load (feed-through) at its output; dynamic range per point
≈ 8-bit floor of a single-bin DFT (−50 − 10·log10(N/2) ≈ −83 dBFS at 4K) plus auto-ranging
(up to 54 dB from 1 V/div to 2 mV/div), limited in practice by CH1→CH2 crosstalk and
generator leakage: measure the baseline with CH2 terminated. Sweep time: seconds per point
(bode.c in the emulator), so 101 points take minutes.

**Tests**: the emulator's RC (`DUT_FC`) against H = 1/(1 + j f/fc): −3.01 dB and −45° at fc,
−20 dB/decade (bode.c already checked this; repeat in the TG screen). Synthetic arrays for the
result functions: −3 dB bandwidth of an analytic 2nd-order Butterworth, ripple of a known
Chebyshev response, notch depth of a known notch; limit-line pass/fail counts on a hand-made
trace; normalisation (DUT = thru → 0 dB everywhere).

### 5.5 EMI scanner

**Use**: pre-compliance only: find a circuit's emissions and compare them with user limit
lines. It is not a CISPR 16-1-1 receiver and gives no certification. Conducted emissions
need a LISN (line impedance stabilisation network) with a transient limiter between the mains
and the scope; **never connect the scope input to mains**. Radiated work uses near-field
probes (E/H) with their factor tables, or an antenna. The LISN output is 50 Ω: use a 50 Ω
feed-through at the scope input (otherwise readings are about 6 dB high and the LISN's
network is unloaded). Units dBµV.

**Bands and parameters** ([cispr.json](../workspace/custom_fw/tests/spectrum/reference/cispr.json)):

| Band | Range | RBW (−6 dB) | QP charge | QP discharge | QP meter | Usable here |
|---|---|---|---|---|---|---|
| A | 9–150 kHz | 200 Hz | 45 ms | 500 ms | 160 ms | yes |
| B | 0.15–30 MHz | 9 kHz | 1 ms | 160 ms | 160 ms | yes |
| C | 30–300 MHz | 120 kHz | 1 ms | 550 ms | 100 ms ² | 30 MHz up to the nominal bandwidth (100/150 MHz); Extended above |
| D | 300–1000 MHz | 120 kHz | 1 ms | 550 ms | 100 ms ² | no (above 500 MHz impossible; 300–500 MHz Extended only) |
| E | 1–18 GHz | 1 MHz | — | — | — | no |

² Signal Hound's manual gives 550 ms for 30 MHz–1 GHz; 100 ms is the value commonly quoted
for CISPR 16-1-1 and the one the pulse-response check in cispr.json fits. Check the standard.

**Algorithm** (FFT-based EMI receiver, as "time-domain EMI" receivers work):
1. Record: fs ≥ 2.5 × f_stop (band B: 100 MSa/s; band A: 500 kSa/s–1 MSa/s).
2. **RBW**: a Gaussian window whose −6 dB bandwidth is the CISPR RBW. For
   w(t) = exp(−t² / (2σ²)), \|W(f)\| falls 6 dB at f = B6/2 when σ = √(2 ln 2) / (π·B6) =
   0.3748 / B6 (9 kHz → σ = 41.6 µs; 120 kHz → 3.12 µs; 200 Hz → 1.87 ms). Window length ±4σ
   (8σ·fs samples: 33,313 at 9 kHz and 100 MSa/s → a 65,536-point FFT; 3,331 at 10 MSa/s →
   4,096). Frequency step ≤ B6/2 (CISPR scans need steps of at most half the RBW): the FFT
   bins are much finer.
3. **Short-time spectra** (STFT): hop ≤ σ/2 (2,082 samples at 9 kHz/100 MSa/s) so each bin's
   magnitude over time is the IF envelope e_k(t) of a Gaussian filter at that frequency.
4. **Detectors per frequency** over the record's time span T_rec:
   * Peak: max_t e_k(t).
   * CISPR average: the linear mean of e_k(t), then the meter (160 ms A/B, 100 ms C) as a
     critically damped filter, its maximum. If T_rec < 5 meter time constants the meter is
     skipped and the result is labelled "average over T_rec" (the meter matters only for
     signals that change slower than the record).
   * Quasi-peak: e_k(t) through the QP model (charge, discharge, meter; [cispr.json](../workspace/custom_fw/tests/spectrum/reference/cispr.json) `qp_model`), its
     steady maximum, calibrated so a CW sine reads its rms value. It settles only after about
     5 × (discharge + meter) time constants: 3.3 s in band A, 1.6 s in band B, 3.3 s in band C,
     always longer than one record (at most about 0.8 s). So QP is an **estimate** made by
     running the detector over the record repeated end to end until the reading is steady.
     That assumes a stationary emission and is accepted only when the record holds at least
     20 repetitions of the emission's envelope (the period found from the envelope's
     autocorrelation): pulse rates of 25 Hz and up in a 0.8 s record, 250 Hz and up in an
     80 ms one. Otherwise QP shows "not measured: record too short", or, for an unmodulated
     carrier (envelope flat within 1 dB), QP = peak, which the table may say.
5. **Pre-scan** (fast, native): peak and average detectors from many short records (max hold
   and power average across records, FFT with the Gaussian window at the CISPR RBW), over the
   band in segments; peaks above (limit − margin) go into the signal table. **Final
   measurement** (slow, web/PC): for each listed peak, a long record at a low enough fs
   (DDC to the peak, then the detectors above) gives Peak, QP and CAvg.
6. Limit lines (user tables; dsomod ships editable presets, e.g. a conducted class B shape
   of 66–56 dBµV QP / 56–46 dBµV average from 150 to 500 kHz falling with log f, 56/46 dBµV to
   5 MHz, 60/50 dBµV to 30 MHz, as commonly quoted for CISPR 32 class B: **check against the
   standard before use**); Δ to each limit per detector, red when over; "V" signal markers on
   the peaks; bar meter Peak/QP/CAvg at the marker; signal table (No., trace, frequency, Peak,
   QP, CAvg, Δ limits), CSV/HTML report; antenna-factor, probe-factor, cable-loss and LISN
   correction tables (dB vs log f).

**Record lengths decide what is possible** (records at 50 ms/div and faster; scan mode
unknown):

| Record | fs | Lasts | Covers | QP |
|---|---|---|---|---|
| 400K at 50 ms/div | 500 kSa/s | 0.8 s | band A (fs ≥ 2.5 × 150 kHz) | estimate by repetition, pulse rates ≥ 25 Hz |
| 8M at 50 ms/div | 10 MSa/s | 0.8 s | band B to 4 MHz | estimate by repetition, pulse rates ≥ 25 Hz |
| 8M at 5 ms/div | 100 MSa/s | 80 ms | band B to 30 MHz (to 40 MHz) | estimate by repetition, pulse rates ≥ 250 Hz |
| 8M at 2 ms/div | 250 MSa/s | 32 ms | band C to 100 MHz | estimate by repetition, pulse rates ≥ 625 Hz |

If phoenix's scan mode (100 ms/div and slower) turns out to keep deep records, band A and the
low part of band B get records of several seconds and a QP reading without repetition: one
of the things to check on a real scope.

**Where**: pre-scan natively (FFT 4K–64K with Gaussian windows: a 64K FFT estimated
~35–60 ms; records ≤ 40K by Quick Fetch, or phoenix's 4K frames for coarse RBWs); STFT
detectors on deep records in the browser/PC (8M samples, 65,536-point FFT, hop 2,082 →
about 4,000 FFTs ≈ 10^10 operations: tens of seconds in a browser, seconds with NumPy; not on
the scope).

**Limits**: 8-bit dynamic range: quantization floor in 9 kHz at 100 MSa/s ≈ −49.9 −
10·log10(50 MHz / 9 kHz) = −87 dB under a full-scale sine; at 2 mV/div full scale is
77.2 dBµV, so the floor would be about −10 dBµV if only quantization counted (the front end's
own noise, to be measured, will dominate). CISPR receivers keep 24–43.5 dB of overload
headroom for impulses; an 8-bit ADC must leave the same headroom for impulsive emissions, so
their floor rises by that much: overload (clipping) detection is mandatory and changes the V/div
recommendation. The acquisition is bursty: the pre-scan can miss intermittent emissions;
QP needs seconds of continuous signal, more than any record holds, so it is an estimate by
repetition (above) or not measured. Nominal bandwidth limits band C.

**Tests**: (a) the QP model in cispr.json: calibration pulses read the reference sine level
(model: −0.03, +0.33, −0.11 dB in bands A, B, C/D) and the pulse-response curve; an
implementation must match the model's numbers within 0.2 dB, and the model differs from the
recalled CISPR table by up to 1.3 dB (A) and 2–4 dB at 1–10 Hz repetition (B, C/D), which is
documented, not hidden; (b) CW sine: Peak = QP = CAvg (within 0.1 dB); (c) Gaussian window
−6 dB width = the CISPR RBW within 1 %; (d) an impulse train at 100 Hz: Peak − QP and
QP − CAvg as the model gives; (e) the repetition estimate: a 100 Hz impulse train in a
0.8 s record, repeated, reads within 0.3 dB of the model run on 10 s of the same train; a 5 Hz
train in the same record gives "not measured"; (f) limit Δ and table sorting on synthetic
peaks.

### 5.6 Vector signal analysis

**Scope**: BPSK, QPSK, 8PSK, 16QAM (then OOK, 2FSK); settings: carrier (or auto), symbol rate,
format, RRC filter α (or none), measurement length in symbols, result length. Panes as in the
user's references: I/Q vector trace, constellation, spectrum, metrics table (EVM rms/peak,
magnitude error, phase error, frequency error, clock error, I/Q offset, SNR (MER), quadrature
error, gain imbalance, ρ), eye diagram, symbol table.

**Algorithm** (block, feed-forward, one record at a time):
1. Coarse carrier: the spectrum's power centroid in the user band, refined by the M-th power
   method (x^M of the baseband removes M-PSK modulation: a line at M·Δf; x^4 for 16QAM).
2. DDC to baseband, low-pass and decimate to 4–8 samples per symbol (the SDR row's `sdrDdc`).
3. Matched filter: RRC with the set α over ±8 symbols (or none).
4. Symbol timing: feed-forward square-law estimator (Oerder–Meyr): the phase of the DFT of
   \|y\|² at the symbol rate gives the timing offset for the block; a linear phase drift
   across sub-blocks gives the clock error (ppm). Interpolate the symbols (cubic Farrow).
5. Carrier phase and residual frequency: M-th power (Viterbi & Viterbi) over sub-blocks,
   unwrapped; then a decision-directed refinement.
6. Gain and origin offset by least squares; I/Q imbalance by the fit r = a·s + b·s* + c.
7. Decisions (nearest point; for 16QAM after gain normalisation), metrics ([§4.16](#416-demodulation-and-vsa-metrics)).
8. **Lock check before anything is shown**: timing line at least 10 dB over its neighbours,
   carrier phase stable (residual phase-error rms < 10° for PSK), at least 100 symbols,
   EVM < 30 %. Otherwise the panes say "not synchronised" and show no EVM or constellation
   (the spec: no constellation or EVM without valid synchronisation).

**Where, with numbers**: the browser (and the Python SDK as a reference implementation).
10,000 symbols at 8 samples per symbol = 80K complex samples after the DDC; the DDC of the
raw segment (e.g. 1M samples) plus a 129-tap RRC (10M multiply-adds) and the estimators take
well under a second in JavaScript. On the scope, soft-float doubles would make the same
seconds to tens of seconds and the work is not needed live: no native VSA screen beyond
showing results is planned.

**Record length and bandwidth decide the formats** (the record must hold the symbols, the
sample rate the bandwidth, the analog bandwidth the carrier):

| Example | fs | Record | Symbols | |
|---|---|---|---|---|
| QPSK 1 MBd at 10.7 MHz | 125 MSa/s | 4M at 2 ms/div (32 ms) | 32,000 | fine |
| 16QAM 250 kBd at 455 kHz | 5 MSa/s | 400K (80 ms) | 20,000 | fine |
| BPSK 10 MBd at 70 MHz | 500 MSa/s | 4M at 0.5 ms/div (8 ms) | 80,000 | carrier inside 100/150 MHz |
| QPSK 1 MBd, 4K record at 1 GSa/s | 1 GSa/s | 4K (4 µs) | 4 | **too short** |

Rules: R_s·(1 + α) ≤ 0.4·fs (usable band after the DDC), carrier + R_s(1 + α)/2 ≤ the
nominal bandwidth (Extended: marked uncalibrated; the front end's amplitude and group delay
slope then distort EVM), ≥ 4 samples per symbol at the input of the matched filter, records
≥ 400K points in practice (so it is read through Quick Fetch / `/api/wave`).

**Limits**: 8-bit ADC: SNR ≈ 49.9 dB for a full-scale sine over fs/2; after the DDC the noise
in the signal's band falls by 10·log10((fs/2) / (R_s(1 + α))) (100 MSa/s, 1.35 MHz → +15.7 dB),
minus the back-off for the signal's crest factor (QPSK with RRC ≈ 4–5 dB, 16QAM ≈ 7 dB): an
ideal floor of about MER 60 dB (EVM 0.1 %) that real ADC errors, clock jitter, the generator
and the front end will degrade. The EVM floor of this scope must be measured with a clean
source and stated; nothing below it can be resolved. No continuous demodulation: each record
is a separate burst.

**Tests** (`reference/` plan: a generator script writes the vectors and the expected metrics
from an independent NumPy implementation)
* QPSK, 8PSK, 16QAM; RRC α 0.35; R_s and carrier such that fs/R_s is not an integer; random
  timing, phase and a 1 kHz frequency offset; AWGN at Es/N0 = 20, 25, 30 dB → expected EVM rms
  ≈ 100/√(10^(Es/N0/10)) % (10 %, 5.6 %, 3.2 %) and MER = Es/N0 within ±0.3 dB over 10,000 symbols.
* The same quantised to 8 bits at a chosen V/div (EVM floor from quantization).
* Impairments one at a time: gain imbalance 0.5 dB, quadrature error 2°, origin offset −30 dB,
  clock error 50 ppm → each estimator returns its value within tolerance.
* No signal / a plain sine / noise only → "not synchronised", no EVM.

### 5.7 What the six share

* One capture backend (records with their metadata: fs, V/div, probe, coupling, offset,
  clipping flag, read time) for the native screen and the web page.
* The fixed-point FFT and window tables of §7.3, the PS → dB conversion, the detectors.
* Header fields: sample rate, FFT size, RBW (−3 dB) and ENBW, VBW (as averaging),
  acquisition time per record and duty cycle, calibration status, clipping indicator,
  Native/Extended.

## 6. FFT and DSP libraries, licences

dsomod is GPL-2.0-or-later. A library can be **copied in** when its licence is compatible
with GPL-2.0 and its notices are kept (record them in [licenses/](licenses/)); otherwise only
its published algorithms may be studied. Licences checked on GitHub in December 2026.

| Project | Licence | Fixed point | ARMv5 / soft float | Worth borrowing | Copy in? |
|---|---|---|---|---|---|
| [kissfft](https://github.com/mborgerding/kissfft) | BSD-3-Clause | yes: `FIXED_POINT=16` or `32` (scaled by the radix in every stage) | plain C89, mixed radix 2/3/4/5, real FFT (`kiss_fftr`); runs anywhere | the whole small FFT, if an own one is not written; the real-FFT split | **yes**, with the notice |
| [pffft](https://github.com/marton78/pffft) | FFTPACK-derived BSD-style | no (float, double) | SIMD (SSE/NEON/Altivec) or scalar float: slow with soft float | sizes N = 2^a·3^b·5^c, ordering tricks; useful for a PC/WASM build | yes (notice), but not useful on the scope |
| [FFTW3](https://github.com/FFTW/fftw3) | GPL-2.0-or-later | no | float/double only, large | nothing for the scope; on the PC NumPy/SciPy suffice | licence-compatible, not useful |
| [liquid-dsp](https://github.com/jgaeddert/liquid-dsp) | MIT | no (float, complex float) | portable C99, float: slow with soft float | algorithms: `spgram` (Welch with exponential averaging), Kaiser FIR design (`liquid_firdes_kaiser`), multi-stage resampler, polyphase filter banks, NCO, `symsync`, modem/demod | **yes** (MIT notice); in practice reimplement in fixed point |
| [CMSIS-DSP](https://github.com/ARM-software/CMSIS-DSP) | Apache-2.0 | yes (Q15, Q31 FFT, FIR, biquad, decimators) | written for Cortex-M (Thumb-2, v7E-M DSP), not ARMv5 | its documented algorithms (well-known radix-4 / mixed radix, Q-format scaling) | **no**: Apache-2.0 code would make the combination GPL-3.0 only, dropping the GPL-2.0 option |
| [tinySA firmware](https://github.com/erikkaashoek/tinySA) | GPL-3.0-or-later (file headers) | some integer code | STM32, ChibiOS | UX: menu tree, marker operations, measure presets (OIP3, phase noise, channel power with ACPR, THD), max decay, trace normalize/subtract, limit tables, waterfall | **no** (GPL-3.0) |
| [ngscopeclient / scopehal](https://github.com/ngscopeclient/scopehal) | BSD-3-Clause | no (float, GPU) | x86/GPU (Vulkan) | FFT filter (windows, dBm output), spectrogram, waterfall, peaks, SNR, jitter spectrum, downconvert filters: design reference for the web page | yes (notice), only as reference |
| [inspectrum](https://github.com/miek/inspectrum) | GPL-3.0 | no | desktop (FFTW, Qt) | spectrogram viewer for recorded I/Q, cursors for symbol timing, amplitude/frequency/phase plots, threshold slicing; reads SigMF | **no** (GPL-3.0); ideas only |
| [qspectrumanalyzer](https://github.com/xmikos/qspectrumanalyzer) | GPL-3.0 | no | desktop (Python/Qt) | front end for rtl_power/soapy_power: peak hold, average, smoothing, persistence, waterfall, baseline subtraction | **no** (GPL-3.0); ideas only |
| [SoapySDR](https://github.com/pothosware/SoapySDR) | BSL-1.0 | n/a (device API) | C/C++ | the backend abstraction of spec §27: each device reports frequency ranges, sample rates, bandwidths, gains, stream formats (CS8, CS16, CF32); on the PC side the SDK can use it for RTL-SDR and other radios | yes (BSL-1.0 is GPL-compatible), PC side |

Conclusions:
* **Native FFT**: an own radix-2 (or radix-4) real FFT in Q15 with Q31 accumulation (or a Q31
  FFT with 32×32→64 `SMULL`), block floating point (per-stage scaling only when a stage could
  overflow, with the shift count kept as an exponent), precomputed twiddles and Q15 window
  tables per size, in place. The ARMv5TE multiplies (`SMULBB`, `SMLABB`, `SMULWB`) do Q15
  products in one cycle. 8-bit input in Q15 leaves 7 bits of headroom before the first stage.
  kissfft's fixed-point mode is the licence-clean fallback.
* **Browser**: a radix-2/4 FFT in JavaScript (the Analyzer has one up to 262,144 points);
  Float64Array, Web Workers for long transforms; extend to 8M for deep records.
* **PC SDK**: NumPy/SciPy (the reference implementation for every test).

## 7. Feasibility on this hardware

### 7.1 Dynamic range

| FFT of N real samples | Processing gain 10·log10(N/2) | Ideal 8-bit floor per bin, rectangular (dBFS) | Blackman-Harris |
|---|---|---|---|
| 512 | 24.1 dB | −74.0 | −71.0 |
| 1,024 | 27.1 dB | −77.0 | −74.0 |
| 4,096 | 33.1 dB | −83.0 | −80.0 |
| 16,384 | 39.1 dB | −89.1 | −86.0 |
| 65,536 | 45.2 dB | −95.1 | −92.1 |
| 262,144 | 51.2 dB | −101.1 | −98.1 |
| 1,048,576 | 57.2 dB | −107.1 | −104.1 |
| 4,194,304 | 63.2 dB | −113.1 | −110.1 |
| 8,388,608 | 66.2 dB | −116.1 | −113.1 |

Floor = −(49.9 + 10·log10(N/2)) + 10·log10(ENBW_bins), relative to a full-scale sine, ideal
quantization noise only. Real limits:
* front-end noise (likely several LSB at the most sensitive ranges: to measure);
* spurs: DNL/INL harmonics (a sine rounded to 8 bits already has odd harmonics at −53 to
  −57 dBc: [HARMONICS.md](HARMONICS.md#the-box)), interleaving and clock spurs: they do not
  fall with N, so the **spur-free** range stays at roughly 40–50 dB;
* a strong carrier that clips the ADC ruins the whole spectrum (clipping makes harmonics and
  intermodulation everywhere). Software cannot undo it: the record's clipping flag must
  invalidate the result and suggest a larger V/div or an external attenuator / notch filter.

**HDR ideas, and what they can do**:
* Averaging power spectra lowers the noise floor's **variance**, not its level (σ = 4.35 dB/√N).
* **Coherent averaging** (phoenix's Average acquisition, or averaging trigger-aligned records)
  lowers uncorrelated noise by 10·log10(K) for signals locked to the trigger; everything else
  averages away too.
* Longer FFTs (processing gain) lower the floor per bin.
* Oversampling with filtered decimation (DDC, or High-resolution acquisition if its filter is
  characterized) gains 10·log10(decimation) in the kept band.
* Several V/div: useful only when the strong and weak signals are **not** present at the same
  time, or for different bands with an external filter; for simultaneous signals the ADC's
  instantaneous range (8 bits) is the limit.
* **Cross-spectrum** of CH1 and CH2 fed with the same signal (T-piece): the average of
  X1·X2* keeps the common signal and reduces the channels' uncorrelated noise by
  5·log10(K) dB in level; correlated errors (shared clock, shared ADC chip, crosstalk, the
  source's own noise) remain. With two channels the rate is 500 MSa/s.

### 7.2 Record length, sample rate and RBW

Hann −3 dB RBW from a whole record (1.44 × fs / N) and the record's duration:

| Sample rate | 4,000 pts | 40,000 pts | 400,000 pts | 4,000,000 pts | 8,000,000 pts |
|---|---|---|---|---|---|
| 1 GSa/s | 360 kHz (4 µs) | 36 kHz (40 µs) | 3.6 kHz (0.4 ms) | 360 Hz (4 ms) | 180 Hz (8 ms) |
| 500 MSa/s | 180 kHz (8 µs) | 18 kHz (80 µs) | 1.8 kHz (0.8 ms) | 180 Hz (8 ms) | 90 Hz (16 ms) |
| 250 MSa/s | 90 kHz (16 µs) | 9 kHz (0.16 ms) | 900 Hz (1.6 ms) | 90 Hz (16 ms) | 45 Hz (32 ms) |
| 100 MSa/s | 36 kHz (40 µs) | 3.6 kHz (0.4 ms) | 360 Hz (4 ms) | 36 Hz (40 ms) | 18 Hz (80 ms) |
| 10 MSa/s | 3.6 kHz (0.4 ms) | 360 Hz (4 ms) | 36 Hz (40 ms) | 3.6 Hz (0.4 s) | 1.8 Hz (0.8 s) |
| 1 MSa/s | 360 Hz (4 ms) | 36 Hz (40 ms) | 3.6 Hz (0.4 s) | needs 4 s: scan mode, unknown | needs 8 s: scan mode, unknown |

So of the spec's RBW targets: 10 MHz down to about 1 kHz are available natively at wide
spans (short FFTs of 4K–64K-point records); 100 Hz and below need records of 4M–8M points
or low sample rates (narrow spans), i.e. deep records read through Quick Fetch and long
FFTs in the browser. 1 Hz needs at least 1.44 s of signal with a Hann window (0.89 s with a
rectangular one), more than the 0.8 s the longest normal record lasts: the finest RBW from
one record is about 1.8 Hz (Hann) or 1.1 Hz (rectangular), unless scan mode yields deep
records (to check). Records cannot be joined into a longer one: the dead time between them
breaks the phase. A narrow span around a high centre frequency is a
zoom FFT: DDC to the centre, decimate, FFT; the RBW is still set by the record's duration.

### 7.3 FFT cost on the scope (estimates)

Assumptions: real FFT of N points as an N/2 complex FFT plus a split stage, radix-2,
about 20 cycles per Q15 butterfly (35 for Q31) while the data fit the 16 KB data cache, 2.5×
that beyond (the F1C100s data cache size is from its data sheet and was not re-checked);
408 MHz; memory ≈ 6N bytes (Q15: data, twiddles, half window, power output) or 11N (Q31).
**Estimates only**; the spec asks for a benchmark (SPECTRUM_BENCHMARKS.md).

| N | Butterflies | RAM Q15 | RAM Q31 | Time Q15 (est.) | Time Q31 (est.) | Where |
|---|---|---|---|---|---|---|
| 512 | 1,280 | 3 KB | 6 KB | 0.06 ms | 0.1 ms | scope |
| 1,024 | 2,816 | 6 KB | 11 KB | 0.14 ms | 0.24 ms | scope |
| 4,096 | 13,312 | 24 KB | 44 KB | 0.7 ms | 1.1 ms | scope (live) |
| 16,384 | 61,440 | 96 KB | 176 KB | 7.5 ms | 13 ms | scope (live) |
| 65,536 | 278,528 | 384 KB | 704 KB | 34 ms | 60 ms | scope (background) |
| 262,144 | 1.2 M | 1.5 MB | 2.8 MB | 0.15 s | 0.27 s | scope possible in the dsomod process, slow; browser |
| 1,048,576 | 5.5 M | 6 MB | 11 MB | 0.7 s | 1.2 s | browser / PC |
| 4,194,304 | 24 M | 24 MB | 44 MB | 3 s | 5 s | browser / PC only (RAM) |

On top of the FFT: reading the record (Quick Fetch: 0.57 s for a 4K two-channel record in the
emulator, real scope unknown; deep records seconds) and converting to dB (integer log2 via
`CLZ` plus a table, no soft float). Large buffers belong in the dsomod process, not in
phoenix's heap (64 MB shared).

### 7.4 Where the samples come from

| Path | Samples | Rate | Cost | Use |
|---|---|---|---|---|
| phoenix's own per-frame FPGA read (hook in nograb.so; needs reverse engineering of the read loop `5aac8` → `b93e4` and a check of the code words, as phook.c does) | 4,000 per channel (the screen's record at 4K memory; deeper memory not modelled) | ≈ 11 frames/s (emulator) | none extra: phoenix reads them anyway | live native spectrum, density, waterfall |
| Quick Fetch (`DATA:ALL?` through pscpi) | the whole record, 4K–8M | 4K: ~0.6 s; 40K: seconds; deep: much longer (emulator) | phoenix's acquisition and UI pause while it hands over | measurements on 40K, all deep-record work (web/PC) |
| `/api/wave` (web) | the same, or a min/max overview | per request | the same | browser FFT, VSA, EMI final measurement |

Acquisition dead time: the time between records minus the record's duration. The header's
trigger-time field is empty in phoenix 20250418, so dsomod timestamps records when it reads
them. The duty cycle (record time / frame period) is part of every density, waterfall and
spectrum trigger display.

### 7.5 Native and Extended modes

* **Native**: span ≤ the model's nominal bandwidth (DSO2C10/2D10 100 MHz, DSO2C15/2D15 150 MHz),
  fs ≥ 2.5 × span. The model is read, never changed (no model upgrades).
* **Extended** (experimental): span up to fs/2: 500 MHz with one channel at 1 GSa/s, 250 MHz
  with two at 500 MSa/s. This is the Nyquist frequency of the samples, not an analog
  bandwidth. The FPGA interleaves the ADC's two converters for one channel
  ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#what-the-fpga-writes-into-the-adc)); only if the
  unknown ADC part did not do it would one channel get 500 MSa/s of measured samples, with
  nothing measured above 250 MHz. Above the nominal bandwidth:
  * the front end attenuates by an unknown amount per model (to measure with a known
    generator at 1–450 MHz, [§9](#9-what-must-be-measured-on-a-real-scope)); corrections are
    limited (no large gain where the signal is near the floor) and carry their uncertainty;
  * signals above fs/2 are not filtered (scopes have no brick-wall anti-alias filter) and fold
    back; alias identification ([§4.12](#412-aliases-and-adc-spurs)) is part of the mode;
  * a tone at exactly fs/2 is sampled at a fixed phase: its amplitude reads A·\|cos φ\|,
    anywhere from A to 0, and its phase is undefined. Tones within a few bins of fs/2 are
    marked uncertain.
  * the region above the nominal bandwidth is drawn hatched or tinted; presets such as
    433.92 MHz exist only in Extended mode and are marked "not verified".
* Interpolated samples (sin(x)/x), equivalent-time sampling or zero padding never extend the
  analog bandwidth or the RBW and are not used to suggest it.

### 7.6 Where each part runs

| Scope (native, fixed point) | Web page (browser) | PC SDK |
|---|---|---|
| FFT 512–64K, windows, detectors, 4 traces per channel, markers, peak table | FFT up to 8M, the same traces and markers | NumPy reference of everything |
| CHP, ACPR, OBW, x dB, harmonics/THD, SNR/SINAD/SFDR, noise marker | the same on deep records; phase noise, spur search with reports | batch analysis, reports |
| density and waterfall bitmaps (800 × 480 screen) | large density/waterfall, 3D waterfall | |
| TG sweep (bode.c job), limit lines | TG plot, editors (limits, calibration, masks) | external generators over SCPI |
| EMI pre-scan (peak, average) | EMI final measurement (QP, CAvg), report | the same |
| spectrum triggers on captured spectra | VSA, demodulation (SDR row), SigMF export | SoapySDR backends |

## 8. Reference data for the tests

In [`workspace/custom_fw/tests/spectrum/reference/`](../workspace/custom_fw/tests/spectrum/reference),
written by scripts next to it (run with `python3 -I`, NumPy 2.2, SciPy 1.15):

| File | Script | Content |
|---|---|---|
| `windows.json` | `mk_window_ref.py` | for 11 windows (the engine's names: rect, hann, hamming, blackman, bh4, flattop, kaiser β 9, gauss α 2.5, bartlett, nuttall, tukey 0.5) and 11 variants: coherent gain, ENBW, −3/−6 dB widths (at −3.0103/−6.0206 dB and at −3.00/−6.00 dB), scalloping loss, emax, worst-case processing loss, highest side lobe and where, main-lobe half width, fall-off, side lobe with Q15 coefficients, the first 16 values for N = 16, and the comparison with Harris 1978 and Heinzel 2002 |
| `cispr.json` | `mk_cispr_ref.py` | CISPR 16-1-1 band table (range, RBW, QP time constants) with the source of each value; calibration pulses; the QP model's pulse response next to the commonly quoted CISPR table |

Planned vectors for the six priority features (to be generated the same way, NumPy
being the independent reference): density counts and decay (§5.1), waterfall timestamps and
gaps (§5.2), channel power / ACPR of sines, white noise and frequency-domain shaped noise
(§5.3), TG result functions on analytic filter responses (§5.4), EMI detectors on CW and
impulse trains (§5.5), VSA vectors with known EVM and impairments (§5.6). The implementer's
`fixtures.py` and `test_engine.py` in the same folder hold the signal fixtures.

## 9. What must be measured on a real scope

Nothing here replaces these measurements (spec §28); until they exist, every number for the
real scope is "not measured".

* Amplitude response per channel, V/div and mode (single/dual channel) from 1 MHz to 450 MHz
  (and near 500 MHz) with a known generator: the usable bandwidth of each model, the Extended
  correction table and its uncertainty.
* Noise floor per V/div (input terminated with 50 Ω), dBm/Hz and dBFS per bin.
* SFDR and spur map with the input terminated and with a clean sine: harmonics, interleaving
  images (fs/2 − f, fs/4 ± f), fixed clock spurs.
* Sample clock accuracy (ppm) against a reference.
* Readout times and dead time per memory depth (4K … 8M), phoenix's frame rate, Quick Fetch
  throughput; FFT times per size (the benchmark).
* Generator: amplitude flatness and harmonics to 25 MHz (TG), CH1/CH2 crosstalk.
* High-resolution acquisition's filter response (if it is to be used as a decimation filter).
* EVM floor with a clean QPSK source.

## 10. Sources

Application notes and papers:
* Keysight AN 150, *Spectrum Analysis Basics* (5952-0292): [keysight.com](https://www.keysight.com/us/en/assets/7018-06714/application-notes/5952-0292.pdf), mirror read: [upm.es](https://www.gr.ssr.upm.es/images/docencia/ElectronicaComunicaciones/5952-0292.pdf). Normal detector, verbatim: "If the signal rises and falls within a bucket: Even numbered buckets display the minimum (negative peak) value in the bucket. The maximum is remembered. Odd numbered buckets display the maximum (positive peak) value determined by comparing the current bucket peak with the previous (remembered) bucket peak. If the signal only rises or only falls within a bucket, the peak is displayed."
* Agilent AN 1303, *Spectrum Analyzer Measurements and Noise* (5966-4008E): [qsl.net mirror](https://www.qsl.net/ab4oj/test/docs/5966-4008E.pdf) (1.05 dB / 2.51 dB noise under-response, 5.57 dB and 4.35 dB per √N, 9.3 dB·√(VBW/RBW), channel power formula, NBW/RBW ratios).
* R&S, *Fundamentals of Spectrum Analysis* (Rauscher) / *Spectrum Analyzer Fundamentals*: [xdevs mirror](https://xdevs.com/doc/eBooks/R%26S_Fundamentals%20of%20Spectrum%20Analyzers.tmp.pdf) (detectors, video filter, TOI, phase noise).
* G. Heinzel, A. Rüdiger, R. Schilling, *Spectrum and spectral density estimation by the Discrete Fourier transform (DFT)*, MPI für Gravitationsphysik, 2002: [pure.mpg.de](https://pure.mpg.de/rest/items/item_152164_1/component/file_152163/content) (window tables, PS/PSD normalisation, flat tops).
* F. J. Harris, *On the use of windows for harmonic analysis with the discrete Fourier transform*, Proc. IEEE 66(1), 1978, [doi:10.1109/PROC.1978.10837](https://doi.org/10.1109/PROC.1978.10837) (Table I).
* IEEE Std 1241 (ADC test methods) and Analog Devices MT-003 ([analog.com](https://www.analog.com/media/en/training-seminars/tutorials/MT-003.pdf)): SINAD, ENOB, SFDR definitions (not re-read for this page).
* CISPR 16-1-1: not available; values from Signal Hound's Spike manual, Wikipedia's [quasi-peak detector](https://en.wikipedia.org/wiki/Quasi-peak_detector) article, the R&S FPC manual and the Rigol/Siglent data sheets, as listed per value in cispr.json.
* SigMF: [github.com/sigmf/SigMF](https://github.com/sigmf/SigMF) (schema `sigmf-schema.json`, release 1.2.0).

Instruments (main pages; more in the text):
* tinySA: [wiki](https://tinysa.org/wiki/), [menu tree](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.MenuTree), [MEASURE](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.MEASURE), [MEASURE2](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.MEASURE2), [CALC](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.CALC), [Ultra](https://tinysa.org/wiki/pmwiki.php?n=TinySA4.Ultra), [firmware](https://github.com/erikkaashoek/tinySA).
* Rigol: [DSA800 data sheet](https://res.cloudinary.com/iwh/image/upload/q_auto,g_center/assets/1/26/DSA800_DataSheet_2017.pdf), [DSA800 user's guide](https://www.manualsdir.com/manuals/841586/rigol-dsa875.html), [RSA3000](https://www.rigol.com/intl/products/spectrum-analyzer/RSA3000.html), [RSA3000 data sheet](https://www.rigol.com/dam/global/downloads/brochures/en/data-sheet/spectrum-analyzers/RSA3000_Datasheet_EN.pdf), [RSA5000 data sheet](https://www.rigol.com/dam/global/downloads/brochures/en/data-sheet/spectrum-analyzers/RSA5000_DataSheet_EN.pdf), [RSA5000 user guide](https://www.rigol.com/dam/global/downloads/brochures/en/user-manual/spectrum-analyzers/RSA5000-UserGuide.pdf).
* Siglent: [features and options](https://siglentna.com/application-note/analyzer-features-and-options-table/), [SSA3000X Plus](https://siglentna.com/spectrum-analyzers/ssa3000x-plus/), [Plus data sheet](https://siglentna.com/download/15114/), [SSA3000X-R](https://siglentna.com/spectrum-analyzers/ssa3000x-r/), [X-R data sheet](https://siglentna.com/download/23370/), [SSA5000A](https://siglentna.com/spectrum-analyzers/ssa5000a/), [SSA5000A data sheet](https://siglentna.com/download/31360/), [SSA5000A manual](https://www.int.siglent.com/u_file/document/SSA5000A_UserManual_EN02A.pdf).
* Keysight: [signal analyzers](https://www.keysight.com/us/en/products/signal-spectrum-and-wireless-analyzers.html), [MXA data sheet](https://www.keysight.com/content/dam/keysight/en/doc/ungate/data-sheets/5992-1255.pdf), [MXA specifications](https://www.keysight.com/us/en/assets/9018-04846/technical-specifications/9018-04846.pdf), [89600 VSA window help](https://helpfiles.keysight.com/csg/89600B/Webhelp/Subsystems/gui/Content/windows_Shapefactor_and_Equiv_NoiseBW.htm), [FieldFox SA](https://helpfiles.keysight.com/csg/D_Series_FieldFox_WebHelp/n9918-90020/ch9_sa/ch9_sa.htm), [FieldFox average type](https://helpfiles.keysight.com/csg/FFProgrammingHelpWebHelp/SENSe_AVERage_TYPE.htm), [FieldFox channel scanner](https://helpfiles.keysight.com/csg/D_Series_FieldFox_WebHelp/n9918-90020/ch28_chan_scan312/ch28_chan_scan312.htm).
* Rohde & Schwarz: [analyzers](https://www.rohde-schwarz.com/uk/products/test-and-measurement/signal-and-spectrum-analyzers_63665.html), [FPC manual](https://scdn.rohde-schwarz.com/ur/pws/dl_downloads/pdm/cl_manuals/user_manual/1178_4130_01/FPC_UserManual_en_13.pdf), [FPC specs](https://scdn.rohde-schwarz.com/ur/pws/dl_downloads/pdm/cl_brochures_and_datasheets/specifications/5214_7112_22/FPC_specs_en_5214-7112-22_v0700.pdf), [FSW brochure](https://scdn.rohde-schwarz.com/ur/pws/dl_downloads/pdm/cl_brochures_and_datasheets/product_brochure/5215_6749_12/FSW_bro_en_5215-6749-12_v1700.pdf).
* Tektronix: [spectrum analyzers data sheet](https://www.tek.com/en/datasheet/spectrum-analyzers-datasheet) (refused automated reads), [eeNews review of the RSA306](https://www.eenewseurope.com/en/review-tektronix-rsa306-spectrum-analyser-part-1/).
* Signal Hound: [signalhound.com](https://signalhound.com/), [Spike manual](https://signalhound.com/sigdownloads/Spike/docs/html/index.html), [change log](https://signalhound.com/sigdownloads/Spike/change_log.txt).
* Pico Technology: [spectrum analyzer](https://www.picotech.com/library/oscilloscopes/spectrum-analyzer), [measurements](https://www.picotech.com/library/knowledge-bases/oscilloscopes/measurements).

Not verified (no source could be read): Keysight X-Series trace and marker counts and menu
tree; the FSW/FSV3000/FPH menu trees (manuals too large to fetch); most Tektronix numbers
(tek.com refused automated reads); the CISPR 16-1-1 text itself (meter time constant of
bands C/D, pulse-response table, conducted limits); IEEE 1241's text; the DSO2000's ADC
part, analog bandwidth curve, noise and spurs.
