# Spectrum analyzer feature matrix

Every feature the spectrum analyzer spec asks for (its sections 5 to 27, plus the modes and
acquisition of sections 3 and 4), which reference analyzers have it, whether the DSO2000 can
do it and how, and where it would run. The background, the algorithm definitions and the
numbers behind each verdict are in [SPECTRUM_ANALYZER_RESEARCH.md](SPECTRUM_ANALYZER_RESEARCH.md).

Status: **research only; nothing in this table is implemented yet** (status "to do" in every
row). Nothing was measured on a real scope: verdicts about the DSO2000 come from the
repository's docs, the emulator and estimates, and some depend on measurements listed in
[the research page](SPECTRUM_ANALYZER_RESEARCH.md#9-what-must-be-measured-on-a-real-scope).

## Legend

**Class**: exactly one per row, the spec's seven classes.

| Class | Meaning |
|---|---|
| **ADC** | Possible with the scope's own hardware as it is (the internal ADC's records, phoenix's acquisition and trigger, the generator, files, network) and ordinary code: settings, bookkeeping, user interface, files. |
| **DSP** | Possible with signal processing on the records: fixed point on the scope, or in the browser for long records. Most of the analyzer is here. |
| **RE** | Needs more reverse engineering of phoenix or the FPGA (hooks into phoenix's code, unknown registers or modes) before it can be built. |
| **EXT** | Needs external hardware (a 50 Ω terminator, LISN, probes, a bridge, a reference generator, a radio). The processing is then ordinary DSP. |
| **PC/web** | Too heavy, too long or too large for the scope's 408 MHz ARM926 without FPU and 64 MB shared RAM: runs only in the browser or on a PC. |
| **EXP** | Possible, but its result depends on hardware behaviour nobody has measured yet (front end above the nominal bandwidth, ADC arrangement, clock). Shown as experimental with its limits. |
| **NO** | Not possible with this hardware, whatever the software does (reason in the row and in [What this hardware cannot do](#what-this-hardware-cannot-do)). |

**Runs on**: *scope* = native, fixed point, on the DSO; *web* = the web Analyzer in the
browser; *PC* = the Python SDK or other PC software; — = nowhere.

**Priority**: **P1**–**P6** mark the six features the user made top priority: P1 Density
spectrum, P2 Waterfall, P3 ACPR / Channel power, P4 Tracking generator, P5 EMI scanner,
P6 Vector signal analysis. Their recipes are in
[the research page, section 5](SPECTRUM_ANALYZER_RESEARCH.md#5-the-six-priority-features-recipes).
The EMI detectors and VSA are **to implement**, not only research.

**Reference analyzers** (where the research found the feature; a missing code means it was
not found, not that the instrument lacks it):

| Code | Instruments | Code | Instruments |
|---|---|---|---|
| tS | tinySA, tinySA Ultra / Ultra+ | KF | Keysight FieldFox |
| RD | Rigol DSA815 / DSA832 | RF | R&S FPC, FPH |
| RR | Rigol RSA3000 / RSA5000 | RS | R&S FSV / FSV3000, FSW |
| SS | Siglent SSA3000X, SSA3000X Plus | TK | Tektronix RSA306B, RSA5000 (SignalVu) |
| SR | Siglent SSA3000X-R, SSA5000A | SH | Signal Hound BB / SM with Spike |
| KX | Keysight X-Series | PS | PicoScope spectrum mode |
| KN | Keysight N9320B | | |

**dsomod status**: "to do" in every row. For **NO** rows the work is to say so in the user
interface and the docs, and not offer the feature.

## The matrix

| Feature | Reference analyzers | Class | Runs on | Why, and how | dsomod status |
|---|---|---|---|---|---|
| **§3–4 Modes and acquisition** | | | | | |
| Native mode: DC to the nominal bandwidth (100 MHz DSO2x10, 150 MHz DSO2x15), chosen from the model | each to its own range | ADC | scope, web | span ≤ nominal bandwidth, fs ≥ 2.5 × span; the nominal bandwidth is a label, the real response is to be measured | to do |
| Extended mode: up to fs/2 (500 MHz one channel at 1 GSa/s, 250 MHz two channels) | PS (to fs/2) | EXP | scope, web | Nyquist limit, not analog bandwidth; unknown front-end roll-off, no anti-alias filter; region drawn hatched, uncalibrated; with one channel, above 250 MHz only if the ADC really interleaves its two converters as the FPGA asks ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#what-the-fpga-writes-into-the-adc)) | to do |
| Maximum frequency follows the real sample rate | PS | ADC | scope, web | fs from phoenix's time base and memory depth (fs ≈ points / (16 × time/div)) | to do |
| Amplitude and phase uncertainty at fs/2 | — | DSP | scope, web | a tone at fs/2 reads A·\|cos φ\|; bins near fs/2 flagged | to do |
| Raw samples of the whole record with metadata (fs, V/div, offset, probe, coupling) | PS | ADC | scope, web | Quick Fetch (`DATA:ALL?`), `/api/wave`; phoenix pauses acquisition and UI while handing over | to do |
| Live 4K frames from phoenix's own per-frame FPGA reads (no pause, ~11 frames/s in the emulator) | — | RE | scope | hook in phoenix's read loop (`5aac8` → `b93e4`) via nograb.so, a shared ring buffer | to do |
| Acquisition timestamp, dead time and duty cycle per record | RR, SR, TK, SH (as POI specs) | ADC | scope, web | dsomod's read time; duty cycle = record time / frame period | to do |
| Trigger timestamp from the FPGA | TK | RE | — | the record header's trigger-time field is empty in phoenix 20250418 | to do |
| ADC clipping detection | all (overload indicators) | ADC | scope, web | any sample at the ADC's code limits invalidates the spectrum | to do |
| Records longer than 0.8 s (scan mode, 100 ms/div and slower) | — | RE | scope, web | unknown whether scan mode keeps a deep, readable record; decides 1 Hz RBW and QP without repetition | to do |
| Sample rates above what phoenix offers (1 GSa/s, 500 MSa/s per channel) | — | NO | — | ADC and FPGA limits; no claim of more | to do |
| **§5 Frequency control** | | | | | |
| Center, span, start, stop, full span | all | DSP | scope, web | FFT band selection plus a time base / memory depth so that fs ≥ 2.5 × stop; no LO, no mixer | to do |
| Zero span | all except PS | DSP | scope, web | DDC + RBW filter + envelope of one record (§13) | to do |
| Frequency step, frequency offset (display shift for external converters) | tS, RD, RR, SS, KX, KN, RF, SH | DSP | scope, web | settings arithmetic | to do |
| Zoom, pan, previous (last) span | RD, KX, KN (last span), PS (zoom) | DSP | scope, web | zoom = new band selection; finer RBW needs a longer record | to do |
| Peak to center; marker to start, stop, center | all | DSP | scope, web | from the marker's frequency | to do |
| Auto tune, auto span | RD, RR (Auto), SS (Auto Tune) | DSP | scope | full-span spectrum, largest valid peak, span around it, then auto reference level | to do |
| Presets inside the nominal bandwidth: 0–20 kHz, 0–1, 0–10, 0–30, 0–100 MHz; 0–150 MHz and 87.5–108 MHz on 150 MHz models | tS (band presets) | DSP | scope, web | each preset picks fs and depth; offered only if the model's nominal bandwidth covers it | to do |
| Presets above the nominal bandwidth: 0–250, 0–500 MHz, 118–137 and 144–146 MHz (and FM above 100 MHz) on 100 MHz models, 433.92 MHz | — | EXP | scope, web | Extended mode only, marked "not verified"; 0–500 MHz needs one channel at 1 GSa/s | to do |
| **§6 FFT and DSP engine** | | | | | |
| Fixed-point real FFT (Q15 data, Q31 accumulation or Q31), radix-2/4, precomputed twiddles, cached window tables, in place, block floating point; 512–16K points live | all FFT-based (PS, SH, KX, RS, TK, RR) | DSP | scope | estimated 0.06–7.5 ms per FFT (Q15), RAM ≈ 6 × N bytes; own code or kissfft (BSD-3-Clause); not CMSIS-DSP (Apache-2.0) | to do |
| FFT 32K–256K points | PS | DSP | scope (background), web | estimated 17–150 ms (Q15) and 0.2–1.5 MB; live views stay at ≤ 16K | to do |
| FFT 512K–4M points (8M if the record allows) | PS (to 1M bins) | PC/web | web, PC | 3–24 MB in Q15 and seconds per FFT on the scope; the browser does it in Float64 | to do |
| Windows: rectangular, Hann, Hamming, Blackman, Blackman-Harris, flat top, Kaiser, Gaussian, Bartlett, Nuttall, Tukey | PS (8), TK (6), RR (6), KF, SH (3) | DSP | scope, web | figures in `reference/windows.json`, checked against Harris and Heinzel; Q15 coefficients cost ≤ 0.4 dB of side lobe | to do |
| Amplitude normalisation per window (sine and noise) | all | DSP | scope, web | sine A = 2\|X\|/S1; PS = 2\|X\|²/S1²; PSD = 2\|X\|²/(fs·S2) | to do |
| Overlapped FFT, STFT, Welch PSD | RR, SR, TK, SH | DSP | scope, web | segments of one record; 50 % overlap (Hann), 60–75 % (BH, flat top) | to do |
| Zoom FFT, digital downconversion, anti-alias decimation, polyphase decimation | KX, RS, TK, SH, RR | DSP | scope (≤ 64K), web | NCO mix, FIR/CIC decimation; the RBW is still set by the record's duration | to do |
| Goertzel / single-bin DFT | — (inside TG and harmonics functions) | DSP | scope | dsp.c's integer DFT and bode.c already do it | to do |
| DC removal, detrending | PS | DSP | scope, web | subtract the mean (and a line) before the window | to do |
| Peak and frequency interpolation | all (marker readout) | DSP | scope, web | parabolic on dB, or window-exact; labelled as an estimate, not a counter | to do |
| Zero padding | PS | DSP | scope, web | smoother curve only; bin spacing shown apart from RBW | to do |
| Fixed-point overflow checks | — | DSP | scope | block floating point with a shared exponent; saturation counted and reported | to do |
| **§7 RBW, VBW** | | | | | |
| Auto and manual RBW, RBW/span ratio; only achievable values offered | all | DSP | scope, web | RBW = B3_bins × fs / N; the list follows the record length and fs | to do |
| RBW 10 MHz down to about 1 kHz | all | DSP | scope | from 4K–40K records (360 kHz Hann at 4K/1 GSa/s; shorter segments for wider RBWs) | to do |
| RBW 100 Hz and 10 Hz | RD, RR, SS, KX, KN, RF, RS | DSP | scope (narrow spans, low fs), web (deep records) | a Hann RBW needs 1.44 / RBW of record: 14.4 ms for 100 Hz (4M at 1 ms/div = 250 MSa/s, 16 ms, web), 144 ms for 10 Hz (40K at 10 ms/div = 250 kSa/s, 160 ms, span ≤ 100 kHz, native) | to do |
| RBW 1 Hz | RR, SS, KX, RF, RS | RE | — | needs ≥ 1.44 s of record (Hann); normal records last at most about 0.8 s (best 1.8 Hz Hann, 1.1 Hz rectangular); only if scan mode keeps deep records | to do |
| Bin spacing, −3 dB RBW and ENBW shown apart | KX (NBW), TK | DSP | scope, web | three numbers in the header | to do |
| VBW, VBW/RBW ratio | tS (Ultra), RD, RR, SS, KX, KN, RF, RS | DSP | scope, web | emulated by averaging N ≈ 0.36 × RBW / VBW spectra; labelled "averaging", never a narrower RBW | to do |
| Acquisition duration and FFT size selection | TK, PS, RR | ADC | scope, web | time base and memory depth set through phoenix (menu commands do not use SCPI) | to do |
| **§8 Amplitude and units** | | | | | |
| V, mV, µV, Vrms, dBV, dBmV, dBµV, dBFS, dBc | all | DSP | scope, web | conversion of PS; dBFS against 128 codes | to do |
| dBm, dBm/Hz with a reference impedance (50, 75, 600 Ω, custom) | all | EXT | scope, web | the input is 1 MΩ: right only with a feed-through terminator (50 Ω, 75 Ω); otherwise dsomod warns and offers V/dBV | to do |
| High-impedance voltage measurement (default) | PS | ADC | scope, web | what the input really is | to do |
| V²/Hz, V/√Hz, dBc/Hz | KX, RS, SH, PS | DSP | scope, web | PSD with ENBW | to do |
| Reference level, scale/div, log and linear, reference level offset | all | DSP | scope, web | display arithmetic | to do |
| External attenuation, amplifier gain, cable loss, probe factor corrections | all | DSP | scope, web | additive dB; never presented as input protection | to do |
| Frequency-dependent transducer correction tables | RR, SS, KX, KN, RF, SH | DSP | scope, web | dB interpolated over log f; CSV/JSON | to do |
| Auto vertical scale, auto reference level using phoenix's V/div and offset | RD, RR, SS | ADC | scope | V/div steps from the peak level and clipping, through phoenix's controls | to do |
| Input protection by software | — | NO | — | software corrections never change what the input can take | to do |
| **§9 Detectors and traces** | | | | | |
| Detectors sample, positive peak, negative peak, normal (rosenfell) | RD, RR, SS, KX, KN, RF, RS, TK, SH | DSP | scope, web | bins → display points (§4.3 of the research page) | to do |
| Detectors RMS (power average), voltage average, log average | RD, RR, SS, KX, KN, RF, RS, TK, SH | DSP | scope, web | linear power; noise reads −1.05 dB (voltage) and −2.51 dB (log) | to do |
| Quasi-peak detector (**P5, to implement**) | RD, RR, SS, KX, RF, RS, TK, SH (tS: QP-like) | PC/web | web, PC | CISPR model (`reference/cispr.json`) on the STFT envelope of deep records; records are shorter than the detector's settling, so it is an estimate by repetition (stationary emissions, ≥ 20 repetitions per record) or "not measured" | to do |
| Bins-to-points mapping, "bins < points" flag | all | DSP | scope, web | trace of K points from N/2 bins | to do |
| Trace modes clear/write (live), max hold, min hold, view/freeze, blank | all | DSP | scope, web | per point | to do |
| Average (repeat or exponential; power, voltage or log scale) | all | DSP | scope, web | power for noise and channel power, log for CW near noise | to do |
| Max decay | tS | DSP | scope, web | hold for M spectra, then fall | to do |
| Trace memory, reference trace | all | DSP | scope, web | 4 traces × 2 channels × 800 points × 4 bytes ≈ 26 KB | to do |
| Trace math: difference, ratio, normalisation | tS, RD, RR, SS, KX, TK | DSP | scope, web | dB difference = power ratio | to do |
| At least 4 traces, independent for CH1 and CH2 | tS, RR, SS, SR, KX, KN, KF, RS, SH | DSP | scope, web | two channels at 500 MSa/s | to do |
| **§10 Markers** | | | | | |
| At least 8 markers: normal, delta, reference, fixed, tracking, peak; marker table | tS (Ultra), RR, SS, KN, SH | DSP | scope, web | table: number, frequency, level, Δf, Δlevel, validity, calibration status | to do |
| Noise marker (dBm/Hz, dBc/Hz) | all except PS | DSP | scope, web | RMS of ±n points / ENBW_Hz; refuses discrete signals | to do |
| Band power and band density markers | RR, KX, KF, SH | DSP | scope, web | channel power over a band (§11) | to do |
| Peak search: next, previous, left, right, minimum, threshold, excursion, auto peak tracking, peak table | all | DSP | scope, web | on the trace with threshold and excursion | to do |
| Harmonic and sideband markers | tS, KN | DSP | scope, web | k·f1 and f1 ± m·Δ | to do |
| Marker to center, span, reference level | all | DSP | scope, web | settings | to do |
| Marker frequency counter | RD, RR, SS, KX, KN, RF | DSP | scope | from the record (crossings / phase, `dsp_est_freq`), not from the interpolated peak; accuracy = the sample clock (ppm not measured) | to do |
| Marker N dB bandwidth | tS, RD, RR, SS, KN, RF | DSP | scope, web | nearest crossings, interpolated in dB | to do |
| Automatic frequency and amplitude difference | all (delta marker) | DSP | scope, web | delta markers | to do |
| Signal validity and calibration status per marker | — | DSP | scope, web | above noise, inside nominal bandwidth, clipped, possible alias | to do |
| **§11 Measurements** | | | | | |
| Channel power, integration bandwidth, PSD, multiple channels (**P3**) | tS, RD, RR, SS, SR, KX, KN, KF, RF, RS, TK, SH | DSP | scope, web | Σ PS / ENBW_bins with fractional edges, in linear power; RBW ≤ 4 % of the channel | to do |
| OBW (90, 95, 99 %, custom), lower/upper edge, centre, frequency error | tS, RD, RR, SS, KX, KN, KF, RF, RS, TK | DSP | scope, web | cumulative power, (1 ∓ p)/2 points | to do |
| −3, −6, −10, −20 dB and custom x dB bandwidth, shape factor | tS, RD, KX, KN, RF, TK | DSP | scope, web | furthest crossings (OBW style) or nearest (N dB marker) | to do |
| ACPR / ACLR: main, adjacent, alternate, upper/lower, spacing, bandwidths, dBc (**P3**) | tS, RD, RR, SS, KX, KN, KF, RS, TK | DSP | scope, web | channel powers and dBc; ideal 8-bit floor ≈ −50 dBc (5 MHz channels at 100 MSa/s), expected −40 to −45 dBc; noise correction from a terminated-input run | to do |
| Harmonics H2–H20 table, THD, THD+N, harmonic tracking | tS, RD, RR, SS, KX, RF, RS, SH, PS | DSP | scope, web | harm.c / dsp.c; only harmonics below fs/2 and the verified bandwidth count | to do |
| RMS noise, noise floor, PSD, integrated noise power | KX, SH, PS | DSP | scope, web | linear power over the band, excluding discrete signals | to do |
| SNR, SINAD, SFDR, estimated ENOB, CNR | tS (SNR), RD (C/N), SS (CNR), PS | DSP | scope, web | IEEE 1241-style definitions; ideal 8-bit SNR 49.9 dB | to do |
| DANL-like noise characterization | all (as a spec) | EXT | scope, web | needs the input terminated with 50 Ω and stated settings; experimental characterization only | to do |
| Two-tone IMD2, IMD3, third-order products, estimated OIP3, IIP3 (gain known), table, analyzer baseline | tS, RD, RR, SS, KX, KN, RF, PS | DSP | scope, web | OIP3 = (3·P_tone − P_IM3)/2; the scope's own products measured first; IMD3 below about −45 to −50 dBc not measurable | to do |
| Phase noise: carrier, offsets, dBc/Hz, leakage correction, plot | tS, KN, RS, SH | EXP | scope, web | window leakage, 8-bit floor (about −127 dBc/Hz at best with 1M points at 100 MSa/s), sample clock jitter; no phase-noise-analyzer claims | to do |
| Spurious search: list, frequency, level, dBc, range, threshold, report | KX, RS, TK | DSP | scope, web | peaks with threshold and excursion, classified (§15) | to do |
| Spectrum emission mask | KX, KF, TK, SH | DSP | scope, web | per-segment peak or power against a table | to do |
| **§12 Spectrogram, waterfall, density** | | | | | |
| Waterfall: scroll, frequency × time, history, speed, timestamps, pause, replay, zoom, marker, palettes (neon, rainbow, thermal, inferno, viridis, turbo, grayscale, CRT green, amber), auto and manual contrast, capture gaps shown (**P2**) | tS, RR, SS, SR, KF, RF, RS, TK, SH | DSP | scope, web | one uint8 row per spectrum (0.5 dB steps), 700 × 200 rows = 140 KB; real timestamps, gap separators; extends the web Analyzer's waterfall | to do |
| Density spectrum: histogram, occurrence probability, persistence (finite, infinite), intensity grading, rare events, palettes, highest/lowest density hue, curve non-linearity, auto adjust, colour bar (**P1**) | RR, SR, TK, KF, RS, SH | DSP | scope, web | uint16 Q8.8 accumulator 700 × 300 = 420 KB, decay by wall-clock time, palette from the theme; density of captured spectra, with the duty cycle shown | to do |
| Real-time spectrum analysis with 100 % POI | RR, SR, TK, KF, RS, SH | NO | — | records with dead time: a 4K record at 1 GSa/s covers 4 µs of each ~90 ms frame (≈ 0.005 %) | to do |
| Multi-view: spectrum with waterfall, density, time domain, peak table, measurements; CH1 + CH2 | RR, SR, KF, TK, SH | DSP | scope, web | layouts of the 800 × 480 screen | to do |
| Spectrum + demodulated audio | tS, RD, SS, KF, SH | PC/web | web | offline, from a captured record (§20) | to do |
| Spectrum + I/Q constellation | RR, SS, KX, RS, TK, SH | PC/web | web | VSA (§21) | to do |
| 3D waterfall | SR | PC/web | web | WebGL | to do |
| **§13 Zero span and time-domain RF** | | | | | |
| Zero span: power and amplitude vs time at a frequency | all except PS | DSP | scope (≤ 64K), web | DDC, Gaussian RBW low-pass, envelope, video filter; one record at a time | to do |
| Frequency vs time, phase vs time | RR, KX, TK, SH | DSP | scope, web | phase difference of the DDC output | to do |
| Burst and pulse: envelope, width, PRF, duty cycle, rise/fall, on/off power, peak and average power | RR (PvT), KX (burst power), TK | DSP | scope, web | inside one record; results from separate records never joined into one time axis | to do |
| **§14 Spectrum trigger and limit lines** | | | | | |
| Free run, single, continuous | all | ADC | scope | phoenix's Run/Stop and Single | to do |
| External, edge and line trigger (time domain) | RD, RR, SS, KX, KN, RF, RS, TK, SH | ADC | scope | phoenix's trigger (CH1, CH2, external, line); whether the models have an external trigger input: check | to do |
| Post-capture spectrum triggers: band power, peak threshold, frequency mask (upper/lower, enter/leave/inside/outside), burst, occupancy | — (RR, SR, TK, KX, RS do them in hardware) | DSP | scope, web | tests on each captured spectrum; named "post-capture", never FPGA triggers | to do |
| Hardware video, power or frequency mask trigger | RD, SS, KX, KN, RF (video); RR, SR, TK, KX, RS (FMT) | NO | — | the FPGA computes no spectra and has no DDC; a new FPGA design is out of reach | to do |
| Trigger actions: freeze, screenshot, raw save, spectrum save, timestamp, beep, USB log, web notification, MQTT/webhook | RR, SR | ADC | scope, web | dsomod's files, buzzer and network | to do |
| Limit lines: upper/lower, segments, custom emission mask, editor, CSV import/export, automatic test, failure counter and history, report | tS, RD, RR, SS, KX, KN, KF, RF, RS, TK, SH | DSP | scope, web | piecewise linear in dB over linear or log f; editor in the web page | to do |
| **§15 Extended mode: aliases and spurs** | | | | | |
| Alias candidates by multiple-sample-rate comparison | — | DSP | scope, web | two or more records at different fs; f_a = \|f − k·fs\| folded; real signals stay, aliases move | to do |
| ADC interleaving spur identification (fs/2 − f, fs/4 ± f, k·fs/M) | — | EXP | scope, web | one channel: two converters interleaved (M = 2) with no timing correction (decoded bitstream); to measure with a clean sine | to do |
| Clock spur identification, known internal spur map | — | EXP | scope, web | map measured with the input terminated per fs and V/div; FPGA 125 MHz and DDS 200 MHz clocks are candidates | to do |
| DC spur removal | all | DSP | scope, web | mean removal, blank the bins under the main lobe | to do |
| Harmonic identification | — | DSP | scope, web | k·f1 of a stronger peak | to do |
| Per-peak class: confirmed, probable, possible alias, possible harmonic, internal spur candidate, clipped acquisition, outside calibrated range | — | DSP | scope, web | from the tests above | to do |
| Baseline noise correction | KX (ACP noise correction) | DSP | scope, web | subtract a baseline taken with the DUT off or the input terminated | to do |
| External reference comparison | KX, RS, TK (reference inputs) | EXT | scope, web | a known reference frequency at the input gives the clock error (ppm) | to do |
| Frequency response correction above the nominal bandwidth | — | EXT | scope, web | needs a known generator up to 450–500 MHz (§16) | to do |
| Raw and corrected spectrum, spur suppression on/off | — | DSP | scope, web | both kept and readable | to do |
| **§16 Calibration** | | | | | |
| Reversible calibration profiles, separate from Hantek's calibration and EEPROM (never modified) | — | ADC | scope, web | dsomod's own JSON files | to do |
| Clock error estimation and ppm correction from an external reference | KX, RS (ext ref input) | EXT | scope, web | a known frequency (GPSDO, counter-checked source) | to do |
| Temperature-related drift | — | EXT | scope | no temperature sensor known on the board; would need one (e.g. on the external module) | to do |
| Amplitude calibration per channel, V/div, frequency | all (factory) | EXT | scope, web | a known, levelled RF generator | to do |
| Probe, termination, cable and attenuator correction | all | DSP | scope, web | dB tables | to do |
| ADC offset and gain characterization | — | EXP | scope | with known DC and the D models' generator at low frequency; accuracy unknown | to do |
| Extended-bandwidth compensation table (1–450 MHz, toward 500 MHz), with uncertainty, SNR and date; bounded correction | — | EXT | scope, web | needs an RF generator to 500 MHz; correction refused where the signal nears the floor | to do |
| CSV/JSON import and export of tables | — | ADC | scope, web | files | to do |
| **§17 High dynamic range** | | | | | |
| Averaging of many records (power) | all | DSP | scope, web | lowers the noise's variance, not its level | to do |
| Coherent averaging | — | ADC | scope | phoenix's Average acquisition; only trigger-locked signals gain 10·log10(K) | to do |
| Processing gain from longer FFTs | PS | DSP | scope, web | floor per bin −(49.9 + 10·log10(N/2)) dBFS | to do |
| Oversampling with filtered decimation | — | DSP | scope, web | DDC and FIR; High-resolution acquisition only once its filter is characterized | to do |
| ADC gain optimization, clipping-aware acquisition selection | — | ADC | scope | V/div chosen from peaks and clipping | to do |
| Multiple V/div and offset acquisitions merged (HDR spectrum) | — | EXP | scope, web | helps only for signals not present at the same time or in separated bands; simultaneous signals keep the 8-bit range | to do |
| Dual-channel cross-spectrum, cross-correlation noise reduction | — | EXP | scope, web | T-piece to CH1 and CH2 at 500 MSa/s; uncorrelated noise falls 5·log10(K) dB; correlated errors stay | to do |
| External notch, bandpass, attenuator for strong carriers | all (preselectors) | EXT | — | a clipped ADC cannot be repaired in software | to do |
| 16-bit-like dynamic range for simultaneous signals | — | NO | — | 8-bit ADC; spurs at about −40 to −50 dBc do not average away | to do |
| **§18 Tracking generator and scalar network analysis** | | | | | |
| Tracking generator sweep with the internal generator, linear and log, about 5 Hz–25 MHz, D models (**P4**) | RD, RR, SS, KN, KF, RF, SH | DSP | scope | bode.c's backend: single-bin DFT of CH2/CH1 per point, auto V/div; seconds per point (31 points in 76 s in the emulator) | to do |
| Normalisation, reference trace, insertion loss, gain, filter response, −3 dB bandwidth, ripple, stopband, cutoff, notch depth, cable loss (**P4**) | RD, SS, KN, RF | DSP | scope, web | results from the normalised trace | to do |
| Pass/fail limit lines with table, pass count, P/F ratio (**P4**) | RD, SS, KN | DSP | scope, web | §14 limit lines on the TG trace | to do |
| Fast multisine or chirp response from one record | — | EXP | scope, web | ARB slot with Schroeder-phase tones; the DAC and output filter response is unknown | to do |
| Tracking above 25 MHz, or on C models: external generators (Si5351, AD9850/51, AD9959, SCPI generators, ESP32/RP2040) | — | EXT | scope, PC | external module or SCPI; levels must be calibrated | to do |
| Return loss, \|Γ\|, VSWR, scalar S11 | RD (VSWR kit), SS, KF, RF | EXT | scope, web | external directional bridge or coupler, open/short calibration | to do |
| Vector VNA: complex S-parameters, Smith chart | RR (VNA), KF, RF | EXT | web | at best with an external bridge feeding CH1 (incident) and CH2 (reflected), short-open-load calibration, ≤ 25 MHz; never claimed without that calibration | to do |
| **§19 EMI and EMC pre-compliance** | | | | | |
| EMI scanner: band scan with CISPR RBWs 200 Hz, 9 kHz, 120 kHz, peak and average pre-scan, signal table, "V" markers, bar meter (**P5**) | RD, RR, SS, KX, RF, RS, TK, SH | DSP | scope, web | Gaussian window with σ = 0.3748 / B6, steps ≤ B6/2; bands A, B and C up to the nominal bandwidth | to do |
| CISPR average detector (**P5, to implement**) | RR, RS, TK, SH | PC/web | web, PC | linear mean of the envelope, meter where the record allows; labelled "average over the record" otherwise | to do |
| Quasi-peak (**P5, to implement**) | see §9 | PC/web | web, PC | see the §9 row | to do |
| CISPR band D above 500 MHz (300–500 MHz Extended only), band E (1 MHz RBW, 1–18 GHz) | RR, RS, KX | NO | — | above fs/2 and far above the analog bandwidth | to do |
| Conducted emissions through a LISN with a transient limiter | RD, SS, RR (with accessories) | EXT | scope, web | never connect the input to mains; 50 Ω feed-through at the input | to do |
| Near-field H/E probes, radiated emissions with an antenna; probe and antenna factor tables | RR, SS, RF, SH | EXT | scope, web | factor tables in dB vs log f | to do |
| Limit lines and emission masks (editable presets, e.g. a CISPR 32 class B shape to be checked), correction tables, before/after comparison, automatic report | RR, SS, RF, RS, SH | DSP | scope, web | Δ to each limit per detector; CSV/HTML report | to do |
| Compliance or certification measurement (CISPR 16-1-1 receiver) | receivers only | NO | — | 8-bit ADC, no preselection, bursty records; pre-compliance indication only | to do |
| **§20 RF demodulation and listening** | | | | | |
| AM, NFM, WFM, USB, LSB, CW of a captured record, tune to marker, demod bandwidth, filter, AGC, squelch, carrier tracking | tS, RD, SS, KX, KF, RF, SH | PC/web | web | the SDR row's DDC and demodulators; offline and buffered playback | to do |
| AM depth, FM deviation, carrier frequency offset | tS, RD, SS, KX, RF, SH | DSP | scope, web | envelope and instantaneous frequency of one record | to do |
| ASK/OOK, FSK, PSK bit recovery | SS, RR, SH | PC/web | web | per record | to do |
| Audio spectrum, WAV and I/Q export | SH, KF | PC/web | web | existing SDR exports | to do |
| Audio from the scope through a USB sound card | — | EXT | scope | needs a USB audio device and a kernel with its driver (a separate kernel package); buffered playback only | to do |
| Continuous real-time listening | tS, RD, KF, SH | NO | — | records with dead time between them | to do |
| **§21 Vector signal analysis** | | | | | |
| I/Q waveform from digital quadrature downconversion | RR, SS, KX, RS, TK, SH | DSP | scope (≤ 64K), web | the SDR row's `sdrDdc` | to do |
| BPSK, QPSK, 8PSK, 16QAM: symbol timing and carrier recovery, EVM (%rms, %pk), MER, magnitude and phase error, frequency error, clock error, I/Q offset, quadrature error, gain imbalance, ρ (**P6, to implement**) | RR, SS, KX, RS, TK, SH | PC/web | web, PC | feed-forward block estimators on records ≥ 400K points (e.g. 32,000 QPSK symbols at 1 MBd from 4M at 125 MSa/s); "not synchronised" unless the lock checks pass | to do |
| Constellation, eye diagram, symbol table, I/Q vector trace (**P6**) | RR, SS, KX, RS, TK, SH | PC/web | web | panes of the VSA view | to do |
| 64QAM | RR, SS, KX, RS, TK, SH | EXP | web, PC | needs an EVM floor well below its decision distance; the scope's EVM floor must be measured first | to do |
| FSK, GFSK, OOK analysis | RR, SS, SH | PC/web | web, PC | frequency deviation, FSK error | to do |
| Live, continuous VSA | RR, RS, TK | NO | — | one record at a time | to do |
| **§22 Frequency scanner and signal discovery** | | | | | |
| Automatic peak discovery, frequency list, signal history, appearance/disappearance, peak level history, first and last seen | KF, SH | DSP | scope, web | over captured records only; duty cycle shown | to do |
| Frequency and band occupancy | KF, TK, SH | DSP | scope, web | fraction of captured spectra above a threshold, not of time | to do |
| Threshold scan, new-signal notification | KF, SH | DSP | scope, web | post-capture | to do |
| Bookmarks, custom frequency database, comparison with previous scans | — | ADC | scope, web | files | to do |
| Band presets inside the nominal bandwidth (audio, HF, AM and FM broadcast, VHF, airband and 2 m on 150 MHz models) | tS | DSP | scope, web | presets set the band | to do |
| Band presets above the nominal bandwidth (ISM 433 MHz, experimental UHF; airband and 2 m on 100 MHz models) | — | EXP | scope, web | Extended mode, marked "not verified" | to do |
| Identifying a signal's type or source from its frequency alone | — | NO | — | a frequency is not an identification; only band names as hints | to do |
| **§23 Native spectrum screen** | | | | | |
| Full-screen spectrum screen on dsomod's graphics engine: status bar, large plot, info panel under it, paged softkeys on the right | all | ADC | scope | the overlay and theme system already exist; not a recoloured phoenix FFT | to do |
| Anti-aliased traces, line thickness, several traces, markers, nominal-bandwidth line, hatched Extended region, noise floor, limit lines, density colours, colour bar | all | ADC | scope | drawing | to do |
| Resizable waterfall and density panes; plot uses nearly the whole screen when the menu is closed | RR, SR, KF, TK | ADC | scope | layout | to do |
| Themes Neon Lab, Candy Scope, Ocean Blue, Retro CRT, Amber Classic, Daylight, Spectrum HD | — | ADC | scope | theme palettes | to do |
| **§24 Physical keys** | | | | | |
| Keys and knobs remapped in spectrum mode (Math, Measure, Cursor, Acquire, Trigger, Wave Gen, Save/Recall, Display, Utility, Time/Div, positions, Volts/Div, Level, Run/Stop, Single, AutoSet), restored on exit | all (hard keys) | RE | scope | the input hook exists; each key's phoenix behaviour must be suppressed and restored safely | to do |
| Entry from the native Math menu | — | RE | scope | menuext.c's menu items; not the dsomod system menu | to do |
| **§25 Recording, export, replay** | | | | | |
| PNG screenshot, spectrum CSV, binary, JSON metadata, marker and peak tables, measurement, HTML and limit-test reports, calibration export | all | ADC | scope, web | files to USB or network rather than NAND for anything long | to do |
| Raw ADC capture and offline re-analysis (FFT size, window, markers, demod changed afterwards) | PS, TK, KF, SH | ADC | scope, web | Quick Fetch records with metadata | to do |
| I/Q recording, WAV recording, SigMF | SH (SigMF), TK, KX, KF, SR | DSP | web, PC (scope for short records) | DDC to I/Q; SigMF `ri8` for raw, `ci16_le`/`cf32_le` for I/Q, scale in an extension field | to do |
| Waterfall history and trace memory saved | RR, KF, TK, SH | ADC | scope, web | files | to do |
| **§26 Web spectrum analyzer and SCPI** | | | | | |
| Web Spectrum tab: full screen, large FFT, markers, waterfall, density, 3D, zoom/pan, measurements, modulation analysis, recording, reports, calibration and limit editors | TK (SignalVu-PC), SH (Spike), PS (PC software) | PC/web | web | the web Analyzer's existing FFT, waterfall, SDR | to do |
| One capture backend, calibration profile and state for native and web | — | ADC | scope, web | shared files and API | to do |
| Binary spectrum API and streaming | — | ADC | scope, web | dsomod's web server | to do |
| SCPI `:SPEC:*` commands (mode, frequencies, RBW, VBW, detector, trace data, markers, CHP, OBW, ACPR, calibration state) | all except tS | ADC | scope | dsomod's network SCPI; no clash with phoenix's commands; never used by menu commands | to do |
| Python SDK | TK, SH (APIs), all (SCPI) | PC/web | PC | workspace/sdk/python | to do |
| .NET SDK | TK, SH | PC/web | PC | does not exist yet | to do |
| **§27 External RF backends** | | | | | |
| Backend abstraction: CH1, CH2, dual ADC, recorded file, synthetic signal; each reports range, bandwidth, fs, dynamic range, calibration, trigger | SH (several devices) | ADC | scope, web, PC | describes what each source can do | to do |
| USB RTL-SDR | — | EXT | PC | the front USB port is a few Mbit/s with programmed I/O, far below an RTL-SDR's ~38 Mbit/s; PC side through SoapySDR | to do |
| USB audio interface | — | EXT | PC | no USB audio driver in the scope's kernels | to do |
| tinySA over USB | — | EXT | scope, PC | CDC-ACM from user space, as the external module does | to do |
| External RF downconverter (mixer and LO) | — | EXT | scope, web | frequency offset setting; the IF must lie inside the nominal bandwidth | to do |
| ESP32 / RP2040 module | — | EXT | scope | the existing external module | to do |
| Remote instruments over the network | — | EXT | PC | SCPI | to do |

## What this hardware cannot do

In plain words, and why:

1. **It cannot see everything that happens.** The scope captures a short record, then spends
   much longer reading and drawing it. A 4,000-point record at 1 GSa/s holds 4 µs of signal
   out of each frame of about 90 ms. A short burst between records is never seen. So there is
   no real-time spectrum analysis, no 100 % probability of intercept, and density and
   waterfall show captured records, not all of time.
2. **It has no spectrum trigger in hardware.** The FPGA triggers on the waveform (edge, line,
   external) and computes no spectra. Spectrum triggers (band power, frequency mask) can only
   test records after they are captured.
3. **Its analog bandwidth is 100 or 150 MHz.** Extended mode draws the spectrum up to half
   the sample rate (500 MHz with one channel), but the input amplifier is not specified up
   there and its loss is unknown. Signals above half the sample rate are not filtered out;
   they fold back and appear at wrong frequencies. Signals such as 868 MHz or 2.4 GHz need an
   external downconverter.
4. **Its ADC has 8 bits.** That is about 50 dB between a full-scale sine and the noise over
   the whole band. Long FFTs push the noise floor per bin down (to about −80 dBFS at 4K points
   and −107 dBFS at 1M), but distortion and spurs from the ADC stay at roughly −40 to −50 dBc.
   A strong signal that clips the ADC ruins the whole spectrum, and no software can repair it.
   Real spectrum analyzers reach −150 dBm/Hz and 80–100 dB of spur-free range; this scope
   cannot.
5. **Its input is 1 MΩ, not 50 Ω.** Power in dBm is only right with a 50 Ω feed-through
   terminator at the input, and the input has no RF protection beyond a scope's.
6. **Its records last at most about 0.8 s** (outside scan mode, whose records are not
   known). So the finest resolution bandwidth is about 2 Hz, not 1 Hz, and records cannot be
   joined into longer ones.
7. **It cannot be a CISPR 16 EMI receiver.** The quasi-peak and average detectors need seconds
   of continuous signal and 24–43 dB of headroom for impulses. dsomod can show pre-compliance
   indications and estimates, never compliance results.
8. **It cannot listen or demodulate continuously.** Each record is demodulated on its own,
   and there are no USB audio drivers in its kernels.
9. **Its tracking generator stops at 25 MHz and exists only on D models.** It measures gain
   (and phase between its two channels); return loss needs an external bridge; a full vector
   network analyzer with a Smith chart is out of reach without a bridge and a calibration kit.
10. **It is not a phase-noise analyzer.** Window leakage, the 8-bit floor and its own sample
    clock limit what it can show.
11. **It cannot sample faster than phoenix allows** (1 GSa/s with one channel, 500 MSa/s with
    two), and interpolation, equivalent-time sampling or zero padding do not add bandwidth or
    resolution.
12. **It cannot tell what a signal is from its frequency alone.** Band names are hints.

## Summary of the classes

| Class | Rows |
|---|---|
| ADC | 27 |
| DSP | 88 |
| RE | 6 |
| EXT | 21 |
| PC/web | 16 |
| EXP | 11 |
| NO | 10 |
| total | 179 |
