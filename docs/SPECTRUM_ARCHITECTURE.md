# Spectrum analyzer: architecture and decisions

dsomod's spectrum analyzer turns the DSO2000's own samples into a spectrum analyzer
screen inside phoenix's wave area. It has four applications: the swept-style **Spectrum**
(with waterfall and density views), a **Tracking Generator**, an **EMI pre-scan** and a
**Vector Signal Analyzer**.

On the scope: Utility → Apps → **Spectrum**, or Math → **Spectrum**. It is on by default and
costs nothing while its screen is closed; `dsomod feature off SPECTRUM` hides it. Everything
on this page was **tested in the emulator only**. On a real scope, a DSO2D15, only the spectrum
screen was seen working so far. The emulator's signals are synthetic, so no level, noise floor
or spur figure here describes real hardware.

Related pages:

* [SPECTRUM_ANALYZER_RESEARCH.md](SPECTRUM_ANALYZER_RESEARCH.md): the background, the
  algorithms and the numbers behind the decisions.
* [SPECTRUM_FEATURE_MATRIX.md](SPECTRUM_FEATURE_MATRIX.md): every feature, and whether
  the hardware allows it.
* [SPECTRUM_SCPI.md](SPECTRUM_SCPI.md): the `:SPECtrum` commands and the web API.
* [SPECTRUM_KNOWN_LIMITATIONS.md](SPECTRUM_KNOWN_LIMITATIONS.md): what it cannot do, and
  why.

## The pieces

```text
 phoenix (nograb.so)                         dsomod spectrum run --bg (the job)
 ┌─────────────────────────────┐   shm      ┌────────────────────────────────────┐
 │ pspec.c                     │ /tmp/dsomod│ spec_job.c   sources, analysis,    │
 │  tap: phoenix's samples ────┼──-spec.shm─┼─> ring        markers, measurements, │
 │  picture: copy over plot <──┼────────────┼── 2 images    apps (TG, EMI, VSA)   │
 │  keys: knobs for the job ───┼────────────┼─> key ring    spec_ui.c  the screen │
 └─────────────────────────────┘            │ spec_tg.c spec_io.c spec_scpi.c    │
                                            │ engine: sfft.c spec_dsp.c          │
 menus (64-spectrum.menu),                  │         spec_meas.c spec_emi.c     │
 :SPECtrum SCPI, web /api/spec              │         spec_vsa.c                 │
   └─ write /tmp/dsomod-spec.state ────────>│ reads it on SIGUSR1                │
   └─ append /tmp/dsomod-spec.cmd  ────────>│ runs the actions                   │
   <── read /tmp/dsomod-spec.last, .trace ──┤ writes them once a second          │
                                            └────────────────────────────────────┘
```

**pspec.c** (in `nograb.so`, inside phoenix) does three small jobs, only while the job runs
and its heartbeat is fresh (under 3 s old):

* **Tap.** Every frame phoenix draws (`anolis_wave_plot_foregroud`, through `povl.c`), it
  copies the samples phoenix gave libanolis for CH1 and CH2 into a ring of 4 frames. It
  copies them with the numbers that place them (segment start and span, dot-space centre
  and scale), the time base and V/div they were taken with, and the count of captures. A
  frame goes into the ring only when there is a new capture: the samples changed, or
  phoenix armed again (an ideal signal gives equal captures). After a V/div or time base
  change phoenix draws one frame of the old samples with the new scale; such a frame is
  left out. Of phoenix's two plots while its Zoom is on, only the wave area's is tapped
  and drawn on (the zoomed one has another time base).
* **Picture.** It copies the job's finished RGB565 picture over the plot's frame after
  phoenix drew its own. phoenix's menus and toasts stay on top, and nothing flickers.
* **Keys.** A `read()` hook on the front panel's fd takes the knob events the job asked
  for (a key mask) and queues them for the job. The rest goes to phoenix. When the job
  stops, or its heartbeat is older than 3 s, every key goes to phoenix again.

**The job** (`dsomod spectrum run --bg`, started by `dsomod spectrum on` or a menu item)
does all the work. It reads samples, runs the FFT and the applications, draws the screen
and writes its results. It talks to phoenix through SCPI only for settings it must read
(time base, V/div, probe, run state). It changes phoenix's settings only for the tracking
generator and the alias check, and puts them back afterwards.

**The settings** are `KEY=VALUE` lines in `/tmp/dsomod-spec.state`; `dsomod spectrum keys`
lists them. Menu items, SCPI, the web page and the CLI all write that file and poke the job
with `SIGUSR1`. One-shot actions (peak, save, tg-start, ...) are lines appended to
`/tmp/dsomod-spec.cmd`. When the job stops, it keeps the settings in
`/etc/dsomod/spectrum.conf`.

**The results** go to `/tmp/dsomod-spec.last` (`KEY=VALUE` text: `dsomod spectrum status`,
`:SPECtrum:RESult?`, `/api/spec`) and `/tmp/dsomod-spec.trace` (binary display traces,
`/api/spec/trace`), once a second.

## Sources

| Source | What | When it is a valid spectrum |
|---|---|---|
| **Live, detail** (default, `DETAIL=1`) | the record in the FPGA's memory, as much of it as the span needs ([Zoom](#zoom-a-narrower-span-shows-more)) | always: full rate |
| **Live, screen** (`DETAIL=0`, and whenever the hook is not there) | the tap: what phoenix reads every frame | only while the screen holds **4000 samples or fewer**. phoenix then reads full-rate samples (FPGA command A1). With more, it reads a compressed 4000-point screen record (A7 at 40K, A5/A3 above). The job sees this, since the screen's rate is below phoenix's sample rate, and shows **NOT VALID: compressed screen record** with `VALID=0` in the results. |
| **Record** | phoenix's record after Stop (Quick Fetch, `wave.c`) | always: full rate, up to 40K points (High Res reads 4K or 40K records); deeper memory is refused, because a long `DATA:ALL?` holds phoenix's UI. The job re-reads it every 2 s. |
| **File** | a SigMF (`ri8`, `ri16_le`, `rf32_le`, one channel) or CSV file on the USB stick (`FILE=name`) | as good as the file |
| **Synthetic** | two tones and noise made by the job | a test signal, labelled SYNTHETIC on screen |

These source facts come from the fpga-re agent's reading of phoenix's acquisition code
(no timing was measured):

* While running, phoenix never reads more than about 4000 samples per channel per frame.
* Full deep records exist only from a stopped capture.
* The dead time between captures is read time, plus phoenix's per-frame processing, plus
  a frame queue paced by drawing, plus 0.5 s after any settings command. It is not a fixed
  figure.

The header shows `Acq X / capture Y / duty Z %`: how long one capture lasts and how often
one arrives, both measured. It makes **no real-time or probability-of-intercept claim**.

## Zoom: a narrower span shows more

Two signals can be told apart when the record is longer than one period of their difference.
4000 samples at 1 GSa/s are 4 µs: 250 kHz, however far one zooms in. So the record has to grow
while the span shrinks. Since 0.14.0 it does.

**What limits it.** The scope keeps the whole capture in the FPGA's memory, up to 4 million points a
channel (8 million with one channel), until the next capture starts. phoenix itself reads at most 4000
of them per frame.

**Reading it** (`pdeep.c`, in `nograb.so`). The job leaves a request in the shared memory: which channels, which band,
how many samples. The hook sits in phoenix's acquisition thread, at the one place where it fetches a
frame. That thread also starts the captures, so the memory does not change while it is read. It reads:

* **a wide span**: up to 16384 samples, as they are;
* **a narrow span**: the whole record, piece by piece. Each piece is mixed with the middle of the
  span and decimated on the way (`ddc.h`: a mixer and two third-order CIC filters, 16384 I/Q pairs at most). The long
  record is never held anywhere. An FFT of those pairs has the resolution of the whole record.

A record longer than 600,000 samples takes one to two seconds to read. The first answer after a change is therefore made from the newest
400,000; the whole record follows.

A record is thrown away if the next capture was started while it was read (the hook counts the starts),
or if it was made before the last change of a setting.

**Choosing the settings** (`spd_plan_record()`, with `AUTOACQ=1`). For a span, the job looks through the time bases and
memory depths, computes RBW and rate for each, and takes the one with the RBW nearest to what fits the
graph. Present settings stay if their rate is at least 0.45 of the best plan's: a lower rate would fold
signals from further up into the picture. The user's time base and depth come back when the analyzer is
closed.

**On the graph**, when there are fewer than 0.4 bins per pixel, the curve between the bins is computed from the
window's own shape (`sfft_curve()`), not drawn as steps.

RBW in the emulator (a 10 MHz tone, balanced profile). Before, it was 125 kHz in every row:

| Span | RBW |
|---|---|
| 20 MHz | 15.3 kHz |
| 10 kHz | 127 Hz |
| 500 Hz | 24 Hz |

A stopped scope still holds its last capture, so zooming works there too, down to what that record allows.

The header shows how long reading took; `READ_MS` in the results has it as a number.

### What a spectrum costs

On a real DSO2D15 (2026-12-20), CH1 with 100 MHz from a generator, over WiFi. With spans of 1 MHz and less the analyzer read 100.000336 MHz, and the scope's own counter 100.000335 or 100.000336 MHz. The scope has to sample at 250 MSa/s or more for such a signal, so these are the longest records; a slower signal needs fewer samples for the
same detail.

| Span | Samples read | Reading | Spectra a second, before | now |
|---|---|---|---|---|
| 60 MHz | 16 384 | 0.04 s | 2.7 | 4.2 |
| 20 MHz | 16 384 | 0.06 s | 0.85 | 3.8 |
| 5 MHz | 16 392 | 0.1 s | 1.7 | 3.4 |
| 1 MHz | 98 344 | 0.3 s | 0.6 | 3.0 |
| 100 kHz | 983 408 | 0.85 to 1.0 s | 0.6 to 0.7 | 1.0 |
| 10 kHz and less | 2 097 928 | 1.8 s | 0.4 to 0.7 | 0.5 |

Reading takes just under 1 µs a sample in this table. It is the SPI driver of the kernel, which moves the FPGA's data by interrupts; [the next section](#faster-records) is about a way around it. `dsomod spectrum set PROFILE fast` asks for half the detail, and so for half the samples.

"Before" is the first build of 0.14.0 on the same scope. Its time went to four things that the emulator, with its fast floating point, had hidden:

* **Two sines for each of 16 384 bins**, for what the decimation takes from the edges of the band. The CPU has no floating point unit, and this took longer than the FFT itself. The values are the same for every spectrum: now a table, with
  straight lines between every 32nd bin (the difference is below 0.0003 dB).
* **The noise floor as the median of 8000 values, by sorting them**, several times a spectrum. `spm_quantile()` finds the middle value without sorting; `make test-spectrum` compares the two on 3000 lists.
* **The spectrum of everything beside the zoomed band**, made anew for every picture to see whether the signal is still the same. While the signal is known and the counter says the same, every 1.5 s is enough.
  A signal that changes is still found and centred within 3 to 5 s (in the emulator, 10 to 12 to 17 MHz with a span of 200 kHz, with and without the counter).
* **The share of the CPU.** phoenix redraws its screen as often as it can and left the job 38 %. The job now runs at nice -5. It waits for phoenix's next record after each spectrum, so phoenix always gets its turn.

`dsomod spectrum status` gives the three parts of the time: `FFT_MS`, `FIND_MS` (signal, peaks, measurements), `DRAW_MS`.

### Faster records

Since 0.15.0 (`pbulk.c`, in `nograb.so`). The table above is from before it. On a real DSO2D15 (2026-12-20) a record of 7.4 million samples took 2.2 s on the wire at 50 MHz instead of 5.1 to 6.1 s (three readings), with the same data at all places that are compared. The whole reading, with the mixing and decimating, took 3.8 s instead of 6.5 to 7.7 s, while the receiver worked on the sound of
the piece before. Longer bursts than 64 bytes made it no faster: then it was the processor that had no more time. With the wire at 100 MHz and the DMA controller ([below](#100-mhz-and-dma)) the same record takes 1.8 to 2.1 s, 0.3 s of it waiting for the wire.

The wire between the CPU and the FPGA runs at 50 MHz, which is 0.16 µs a byte. The kernel's driver needs about six times as long: it takes every byte out of the controller's 64-byte FIFO by itself and stops for an interrupt after 48. For
long records dsomod does the same transfer by hand, in bursts of 64 bytes that are taken out of the FIFO four at a time, without interrupts. A burst is never longer than the FIFO, so nothing is lost when another program gets the CPU in the middle.

* **The bytes are the same** as phoenix's: the same chip select, the same command, 4000 bytes a piece. phoenix's own lock is held for each piece, so nobody else uses the wire meanwhile.
* **The clock registers stay the kernel's.** Other devices, the flash among them, have their bits in the same registers. The port's clock is kept on through sysfs (`power/control`) while a record is read, and is given back afterwards.
* **It is checked, every time.** The first piece, two on the way and the last one are read both ways and compared. If they differ, the next slower way is taken (the processor at 50, 33, then 25 MHz) and the record is read again. If that does not help, or the port does not
  answer, phoenix's own way stays until the next start. Opening the Hooks page or `/tmp/dsomod-report.hooks` shows it: `fpga-read on` with the clock, or `stock` with the reason.
* `touch /tmp/dsomod-fpga-stock` turns it off until the next start, to measure one way against the other. `dsomod sdr status` has the times: `read_ms` for the whole record, `wire_ms` of it on the wire, `wire_mhz` (0: phoenix's way).

Only the long records of the analyzer and the receiver are read like this. phoenix's own reading is as before.

#### 100 MHz and DMA

Also since 0.15.0, the first way tried. First measured with a trial build on a real DSO2D15 (2026-12-20): pieces of 4000 bytes, the scope stopped, compared byte by byte with phoenix's way under one lock:

| Way | Time a piece, mean (best) | Wrong bytes in 16 MB |
|---|---|---|
| processor, 50 MHz (the way before) | 1.26 to 1.41 ms (0.71) | 0 |
| DMA, 50 MHz | 0.87 ms (0.70) | 0 |
| processor, 100 MHz | 0.52 to 0.62 ms (0.35) | 200 to 250 |
| **DMA, 100 MHz** | 0.49 to 0.50 ms (0.39) | **0** |

* 100 MHz is the controller's next step above 50 MHz (half the bus clock); there is none in between.
* At 100 MHz the controller has to take each bit half a cycle later (bit 11 of its transfer register). Even then the first byte of every burst is wrong: the reading starts 8 bytes early, and these are dropped.
* The DMA controller (normal channel, from SPI1's receive FIFO to one locked page of memory) is not used by the scope's kernel. While it works, about three quarters of the processor stays free. dsomod uses that time: it starts the next piece and mixes the one before meanwhile.
* **The page has to stay where it is.** It is locked (`mlock`), not shared with child processes, and its place in memory (from `/proc/self/pagemap`) is checked again before every record. The kernel may move even locked pages when it gathers free memory. dsomod switches that off for them with `/proc/sys/vm/compact_unevictable_allowed` = 0, until the next start. No other program on the scope locks memory. If the page moved all the same, the DMA stays off until the next start.
* **Checked like the other ways.** If the DMA does not finish within 30 ms, the transfer is ended by hand (or the port is reset), the piece is read the old way and the processor reads from then on. `/tmp/dsomod-report.hooks` has `fpga-read on long records at 100 MHz by DMA`, or `fpga-dma off` with the reason. `touch /tmp/dsomod-fpga-nodma` keeps the DMA off while the file is there.
* In the receiver on that scope: a record of 7.4 million samples in 1.8 to 2.1 s instead of 3.3 to 3.8 s, a new piece of sound every 2.6 s instead of 5.3. The same station by both ways: the same level (−36.7 dBm) and the same signal-to-noise (about 6 dB).
* The emulator has no DMA controller: there it finds the DMA not finishing and reads by the processor at 50 MHz.
* **phoenix's own block reads** (the screen, zoom, saving, SCPI; `A1`, `A2`, `A3`, `A7`, up to 4096 bytes) go by DMA as well, at the kernel's clock of 50 MHz: nograb.so's `ioctl()` hands them to `pbulk_ioctl()`. The first 8 and then every 64th are also read by the kernel and compared; if they differ, the kernel reads from then on (`fpga-io off` with the reason). In the emulator it falls back like that. On a real DSO2D15 (2026-12-21): no difference found against the kernel; a `DATA:ALL?` of 4 million points gave the same bytes, in 27.3 s instead of 28.3 s, with 54,519 interrupts of the SPI port instead of 212,107. The screen did not get faster (about 18 frames a second both ways, in the same run of phoenix): phoenix's own work is the limit there, and SCPI sends in small packets.

#### The mixer

The mixer became faster as well: its table of 16 KB was read in strides, and nearly every sample had to wait for the memory. `ddc_start()` lays it out in the order of use. On the scope's processor: 0.13 to 0.16 µs a sample before, 0.09 µs now, with the same numbers to the last bit.

Then (2026-12-21) the processor's time for one record of the receiver was measured part by part on a real DSO2D15: of 1.55 s, 1.10 s went into the mixer (m 5, d2 5), 0.21 s into ending the DMA transfers (0.12 s of it copying from the uncached page), 0.12 s into the levels and 0.08 s into starting the transfers. So `ddc.h` changed again:

* The first stage runs over a whole stretch of the table in one go, with its six sums in registers (`ddc_first_m2` to `ddc_first_m8`, assembly, two samples at a time so that no result is wanted by the next instruction). Before, every chunk of m samples went back to C and through memory.
* The second stage works in 32 bits instead of 64, up to d2 = 32. Its input is shifted right first, rounded, by as much as keeps its output under 2^31; the sums of a CIC may wrap, only the output has to fit. What the rounding adds is 37 dB and more under the converter's own quantisation. The receiver's narrow bands take d2 up to 1024; there the shift would grow so large that the rounding came near the signal, so above 32 the 64-bit sums stay, with the same numbers as before to the bit (and still 1.2 to 1.4 times as fast, from the first stage).
* The receiver takes the mixer's step in steps of 8, so the table repeats after 512 entries (2 KB) and stays in the cache (about 20 % faster). The rest of the offset is taken out with the demodulator's own fine mixer, as before.
* The levels are looked at in every 16th sample of a long record instead of every 4th.

| On the scope's processor alone, a sample | before | now |
|---|---|---|
| m 5, d2 5 | 0.13 to 0.14 µs | 0.063 to 0.081 µs |
| m 8, d2 3 or 4 | 0.10 to 0.11 µs | 0.056 to 0.071 µs |
| m 3, d2 8 | 0.20 µs | 0.11 µs |

The assembly and the plain C way give the same numbers to the bit; against the old 64-bit way the difference is 100 dB and more under full scale. In the receiver a record of 7.06 million samples is read in 1.15 s instead of 2.1 s.

## The scale fits the signal

8-bit samples leave 50 to 70 dB between a signal and the noise of a wide span, a narrow band of a long record more than 100. No fixed scale is right for both: with 20 dB/div the whole trace sat in the upper half of the screen, with the
other half empty. `scale_fit()` takes the highest point and the level that a tenth of the trace is below, puts the reference level 5 to 10 dB over the first, and takes 5, 10 or 20 dB/div, the smallest that has both on the screen.

* After **Auto**, for three spectra.
* When the analyzer opens, only if the saved scale does not suit: the peak outside, or more than about a third of the screen empty above or below.
* Only from a record that fits the view: the one before has another band, or not the detail yet. For a signal whose level or frequency moves, the highest of the last spectra counts.
* A scale or position knob, or a `REF`, `DBDIV` or `UNIT` from SCPI or the web page, ends it at once: what you set stays.

## The signal and its harmonics

**The fundamental.** A square wave through a resonance, or a signal after a filter, can have a second harmonic that is higher than
the signal itself. The strongest peak is then the wrong answer. `spm_fundamental()` tries every peak up to 25 dB below the highest as the fundamental. (What is weaker is
taken for a leak from inside the generator. It was 40 dB until a real generator, set to 100 MHz, came with 25, 50 and 75 MHz 37 to 57 dB below it: the analyzer called 25 MHz the signal and 100 MHz its 4th harmonic.)
Each gets points for the peaks that are multiples of it (more for higher ones), loses the points of the peaks that are not, and loses 6 for each
harmonic missing in between. The best one is the signal. So a 3rd harmonic that is the highest peak loses to
the fundamental below it, which explains that peak and all the others. A peak counts as a multiple when it is within a tolerance that follows from the bin width
and from how exactly f is known, never more than 0.15 f.

**What the sampling folds belongs to it.** A 10 MHz square wave at 25 MSa/s has its 3rd harmonic, 30 MHz, at 5 MHz on the screen. Seen on its own that looks like a
5 MHz signal with a 2nd harmonic. So a peak off the multiples still counts for a candidate when one of the candidate's harmonics up to the 100th (and up to four times the scope's bandwidth)
folds to that place, and when it is weaker than the candidate's own peaks. The places all of them can fold to are counted: when they cover a quarter of the range a hit may be
chance and counts less, from three eighths on it counts against the candidate. Where the sample rate and the frequency have a common measure there are few places, however many harmonics.

**Two frequencies from elsewhere** get points ahead: the last spectrum's, so that a tie does not make the display jump, and the one of the FPGA's own counter, which gets more. The counter needs no samples, so it
also decides at low sample rates, where two signals can give the very same samples. A signal above half the sample rate is named by the counter when the highest peak
is at the place it folds to. A signal too slow for the spectrum on the screen (1 kHz with 150 MHz in view) is taken from the counter too.

**One record is not enough for a change.** When a record says another frequency and the old one is still there, the next record has to say the same.

**Counting** (`spm_multiples()`). From H1 upwards; each harmonic found makes the frequency more exact (least squares), so that H40 is still looked for at the right place.

**Folded harmonics** (`spm_aliases()`). Harmonics above half the sample rate come back at a lower frequency. Those places are computed and marked with the number in
brackets, `(H13)`, and `alias` in the table. Two that fold to the same place share a label: `(H2/3)` with `20 MHz / 30 MHz`.

**Labels** (`HARM`): `off`, `numbers`, `info`. With `info` every peak has its number, frequency and level above it if there is room; if not, the peaks
have numbers and a list at the top right has the values. Neither goes under phoenix's open menu: `pla.c` sees how much of the plot the menu covers (`vis_w`).

**Following.** After Auto, or after a zoom without a centre set by the user, the view belongs to the signal. If the signal moves out of it, the view follows, with
the marker that Auto set. A centre set by hand stays as long as there is a peak near it when zooming in.

## The engine

All of it is plain C on the host and on the scope. It is checked on a PC against NumPy and
SciPy by `make test-spectrum` (`tests/spectrum`).

* **sfft.c**: dsomod's own fixed-point real FFT, radix-2, Q15 twiddles, block
  floating point. It is not CMSIS-DSP and not any GPL-3 code (the research looked at those
  as ideas only). It also has the windows (rect, Hann, Hamming, Blackman, 4-term
  Blackman-Harris, flat top, Kaiser, Gaussian, Bartlett, Nuttall, Tukey) with their ENBW,
  coherent gain and scalloping loss.
* **spec_dsp.c**: Welch power spectra in V² per bin, zoom (a digital down-converter, then a
  complex FFT), zero span, STFT and the frequency counter.
* **spec_meas.c**: peaks, channel power, OBW, x dB bandwidth, ACPR, harmonics, noise /
  SNR / SINAD / SFDR / ENOB, IMD / TOI, phase noise, the spur classifier and the units.
* **spec_emi.c**: the CISPR 16-like detectors (Gaussian IF, peak, quasi-peak with its
  charge/discharge and meter, CISPR average).
* **spec_vsa.c**: the VSA (timing recovery, carrier recovery, equaliser-free fit and the
  Keysight 89600 metrics).

### Conventions

* Power is **V² rms per bin**, with the window's coherent gain taken out, so a sine of
  amplitude A reads A²/2 at its peak.
* RBW = ENBW × fs / segment. The available RBWs are those the record allows: the shortest
  RBW is about ENBW × fs / samples. The **RBW** item asks for a value, and the job
  uses the nearest one it can make. The header always shows the one in use.
* Units: dBm and W need a reference resistance (`RREF`, 50 Ω). The scope's input is
  1 MΩ, so the footer asks for a 50 Ω feed-through. dBV, dBmV, dBµV, Vrms and dBFS do not
  need one. dBFS is relative to a full-scale sine (±127 codes).
* Another unit converts the reference level, the peak threshold and the trigger level, so
  the picture stays where it is. How many volts 0 dBFS is depends on the V/div, so to and
  from dBFS they start at their usual values instead. V rms and W are drawn linearly, from
  0 to the reference; their waterfall is still in dB, from the reference down.
* VBW is a video average (an exponential average of the display trace), labelled
  "(averaging)". It is not an analog video filter.

## Native and Extended

**Native** is DC up to the model's nominal bandwidth: 100 MHz on DSO2x10, 150 MHz on
DSO2x15, read from the model. **Extended** (`EXT=1`) reaches fs/2: 500 MHz with one
channel at 1 GSa/s, 250 MHz with two. Above the nominal bandwidth, the front end's
response is unknown and nothing is calibrated, so that region is tinted and hatched, the
header says EXTENDED, and measurements there carry "ext". With one channel, the part above
250 MHz rests on the ADC interleaving its two converters, which the FPGA asks for but no
one has measured ([SPECTRUM_KNOWN_LIMITATIONS.md](SPECTRUM_KNOWN_LIMITATIONS.md),
inferred).

Since 0.12.0 the menu has it as **Range**: `Bandwidth` (Native) or `500 MHz` (Extended).
With `500 MHz`:

* the span becomes 0 to 500 MHz at once, and the time base goes to one fast enough for 1 GSa/s;
* 1 GSa/s needs the converter for one channel. With Input on CH1 or CH2 the other channel
  is switched off, and comes back when Range or Input changes or the analyzer closes;
* with Input on Both it is 250 MHz, and a message says so;
* the Peak line, the markers and the peak table look at the whole range. A peak above the
  bandwidth is shown with "(level not verified)". Harmonics, noise and intermodulation
  compare levels across the range and stay within the bandwidth.

Levels above the bandwidth read low, the more so the higher the frequency: the front end
is an amplifier for 100 or 150 MHz. It is good for seeing what is there, not for how strong it is.

## Nothing runs underneath

While the analyzer's picture is on the screen, phoenix draws no grid, traces, cursors or
texts and works out no measurements, unless a program asks for them. The captures go on:
the spectrum is made from them. Opening the analyzer closes the Bode plot, the curve
tracer, Harmonics, Segments and the logic lanes ([PERFORMANCE.md](PERFORMANCE.md)).

## The applications

### Spectrum (APP spectrum)

* **Views** (`VIEW`):
  * spectrum (up to 4 traces: write, max hold, min hold, average, view);
  * waterfall;
  * density;
  * time (the record);
  * peak table: the highest peaks over `THRESH` with at least `EXCURSION` dB between them:
    frequency, level, dBc, and what the alias check or the spur map says about each;
  * marker table.
  A peak between two bins is read with a parabola through its levels and a correction for
  the window in use: within 0.001 bins and 0.003 dB on ideal tones (`make test-spectrum`),
  where the parabola alone misses by up to 0.17 bins (flat top) and 2.7 dB (rectangular).
* **Markers:** 8 markers (normal, delta, fixed, noise, band), peak, next peak, marker to
  centre, a counter, harmonic markers.
* **Measurements** (`MEAS`), one at a time, with a table under the graph: channel power,
  OBW, x dB bandwidth, ACPR, harmonics, noise / SNR / SINAD / SFDR / ENOB, IMD / TOI,
  phase noise and spur search.
* **Also:** limit lines, a reference trace, software triggers after the capture, zero span,
  calibration profiles, saving to CSV / JSON / SigMF, the internal spur map and the alias
  check.

**Density** (priority 1, after Rigol RSA). Each spectrum adds one hit to every pixel
between the trace's neighbouring points in each column, so the trace is drawn as a line.
Hits are counted in Q8.8, 256 per hit, in a `uint32_t` per graph pixel, and decay by
exp(−Δt/τ) on the wall clock, with τ the persistence (`DPERS`, 300 ms by default). With
`DINF=1` they never decay.

The colour of a pixel comes from its hits as a share of the spectra counted, also decayed.
The settings are Rigol's: Highest Hue (`DHI`, 80 %) and Lowest Hue (`DLO`, 0 %), Curve
NonLinearity (`DNL`, 65), and the palette (`PALETTE`: rainbow, warm, cool, thermal,
viridis, gray, or the theme's colours). The share is first scaled between the lowest and
highest hue and then raised to the power 10^((50 − NL)/50), so 50 is linear.
**Auto Scale** (`do dens-auto`) sets the hues from the hits now shown. The colour bar
is on the left, with the dB scale on the right of the graph.

**Waterfall** (priority 2; rows are kept while this view is shown). Each spectrum becomes one row of display points in 0.5 dB
steps (`uint8`), relative to the row's own base level (the reference level − 127.5 dB). A
change of the frequency range starts it again: all rows share one frequency axis.
Each row stores its capture's time. When captures were missed, or the time since the last
row is over 1.5 frame times, the row is marked with a gap line. The top 36 % of the area
shows the current spectrum, the rest the rows with time labels and a colour bar. The time
axis is the captures' own; the duty cycle in the header says how much signal time the rows
hold.

**ACPR and channel power** (priority 3, after Siglent):

* **Channel power** marks the channel with lines and bracket arrows. Its table gives the
  power and the power density, and the channel bandwidth.
* **ACPR** marks the main channel and up to three adjacent pairs, and gives a table: main,
  left and right in dBm and dBc, the main channel bandwidth, the adjacent channel
  bandwidth and the adjacent channel spacing.
* A channel that falls outside the displayed range shows "—".
* When the RBW is wider than 4 % of the channel, the footer says so.

### Tracking generator (APP tg, priority 4)

The scope's signal generator steps a sine over `TGSTART`..`TGSTOP` (`TGPTS` points, log
or linear). CH1 measures the generator's output at the DUT's input, CH2 the DUT's output.
Each point:

1. Set the generator.
2. Set the time base so the record holds about 14 periods.
3. Wait for a settled capture.
4. Measure both tones with a windowed single-bin DFT.
5. Keep CH2 within 2 to 7 divisions by changing its V/div, and repeat if needed.

The gain is 20·log10(A2/A1), or CH2 against the generator's set level (`TGMODE ch2`).
Phase is CH2 − CH1.

**Normalize** (TG Thru, `do tg-norm`) stores a sweep made with a cable
in place of the DUT. Later sweeps are shown relative to it. A limit table (`LIMIT=1`,
`/etc/dsomod/spectrum-limit.csv` in dB) gives a Pass/Fail table with the number of points,
the passes and the ratio. The results give the insertion loss or gain at the maximum and
the −3 dB bandwidth, interpolated in log f.

phoenix's settings (acquisition, channels, time base, trigger, generator) are saved before
the sweep and put back by Stop or by leaving the app. Points that would need scan mode
(below about 5/(14 × 50 ms)) are skipped and marked.

### EMI pre-scan (APP emi, priority 5)

**This is pre-compliance only. It is not a CISPR 16-1-1 receiver,** and the screen says so
under the table.

* **Bands** (`EMI`): A (9–150 kHz, 200 Hz), B (0.15–30 MHz, 9 kHz), C/D (30–1000 MHz,
  120 kHz).
* **Measurement:**
  1. A Gaussian window (σ = segment/8) whose −6 dB width matches the band's RBW.
  2. A peak-hold trace and a CISPR-average-like trace (the average of the magnitude).
  3. The signal table: the peaks above the limit − margin (`EMIMARGIN`, 6 dB).
  4. For each signal in turn, the quasi-peak and CISPR-average detectors on the signal's
     envelope, made by the Gaussian IF of spec_emi.c.
* **When QP and CAvg are shown.** A quasi-peak meter settles over hundreds of milliseconds,
  and one record is at most about 0.8 s. QP and CAvg are shown only when the record holds
  **at least 20 repetitions** of the envelope, or the envelope is a steady carrier. Otherwise
  the table says "not measured: record too short" with the reason.
* **Limits** (`EMILIM`): class B or class A conducted presets, or a file. The presets are
  the values commonly quoted for CISPR 32 / EN 55032; check them against the standard
  that applies.
* **Display:**
  * the table shows a Δ to the limit, in red when over;
  * a V marker sits on the selected signal;
  * a bar meter shows peak, QP and average;
  * the level knob selects the signal.
* **Units and record length:**
  * The unit is dBµV, and a 50 Ω feed-through after the LISN is needed. **Never connect
    the scope to mains.**
  * The live 4K record cannot make a 9 kHz RBW. The footer gives the record length band B
    needs (8 × 0.3748 × fs / 9 kHz samples) and suggests Source: Record.

### Vector signal analyzer (APP vsa, priority 6)

* **What it analyses.** It runs on whatever record the source gives, at most 64K samples
  (`SPEC_VSA_MAXN`).
* **Formats** (`VFMT`): BPSK, QPSK, 8PSK and 16QAM, with root-raised-cosine shaping (`VALPHA`).
* **Signal:**
  * the symbol rate is `VRATE`;
  * the carrier is `VFC` (0: found from the spectrum).
* **The run.** At most once a second, the job:
  1. down-converts the record;
  2. finds the timing (Oerder–Meyr) and the carrier (M-th power);
  3. fits the ideal constellation (a widely linear least-squares fit, for I/Q gain and
     quadrature errors);
  4. computes the metrics, with Keysight 89600 definitions: EVM rms and peak, magnitude
     error, phase error, frequency error, clock error, I/Q offset, MER, quadrature error,
     gain imbalance and Rho.
* **The screen** has four panes: the constellation, the I/Q vector, the eye and the
  spectrum. The metrics and a symbol table (hex) are beside them.
* **Lock check.** The result counts only with at least 100 symbols, EVM ≤ 30 %, and (PSK)
  phase error ≤ 10°. Otherwise the screen shows **not synchronised** with the reason, and
  no metrics. Before the run, the job also checks that fs ≥ 4 × the symbol rate and
  that the record holds 100 symbols.

The record must hold enough symbols at a sample rate that is not too low. The time bases
at which it does (1 channel; fs = points / (16 × time/div), at most 1 GSa/s up to 40K and
250 MSa/s above; the window holds at most 64K samples):

| Symbol rate | 4K (live) | 40K (Record) | 400K (Record, 64K analysed; Record refuses > 40K now) |
|---|---|---|---|
| 10 kBd | 1 ms – 5 ms | 1 ms – 50 ms | 5 ms – 50 ms |
| 50 kBd | 200 µs – 1 ms | 200 µs – 10 ms | 1 ms – 50 ms |
| 100 kBd | 100 µs – 500 µs | 100 µs – 5 ms | 500 µs – 50 ms |
| 250 kBd | 50 µs – 200 µs | 50 µs – 2 ms | 200 µs – 20 ms |
| 1 MBd | 10 µs – 50 µs | 10 µs – 500 µs | up to 5 ms |
| 3.125 MBd | 2 µs – 10 µs | up to 200 µs | up to 2 ms |
| 10 MBd | 1 µs – 5 µs | up to 50 µs | up to 500 µs |

With 4K the record holds 100 to 800 symbols, enough for the lock check but a coarse EVM.
Use 40K (Stop + Source Record) for a steadier figure. Two channels halve the top sample
rate.

### Checked on recordings with known contents

`tests/spectrum/mk_screens.py` writes SigMF files to load with Source → File. Both
screens were compared with them in the emulator (2026-12-12). The files are made by a
program, so this checks the arithmetic and the screens, not the scope's analog input.

| File | Put in | Shown |
|---|---|---|
| EMI, band B | steady signals of 62, 50 and 64 dBµV | peak 62.0, 50.1 and 64.0; QP the same; average within 0.2 dB |
| EMI, band B | 8 MHz, 66 dBµV, on 30 % of the time at 100 kHz: its carrier line is 55.5 dBµV | 55.5 |
| EMI, band B | 25 MHz keyed at 6.25 kHz: too few repetitions in the record | no QP, with the reason |
| VSA, BPSK and QPSK | SNR 25 dB: EVM 5.6 % | 5.5 % |
| VSA, 8PSK | SNR 30 dB: EVM 3.2 % | 3.1 % |
| VSA, 16QAM | SNR 32 dB: EVM 2.5 % | 2.5 % |
| VSA, 8PSK read as QPSK | no lock possible | *not synchronised*, with the reason |

## Keys while the spectrum is shown

| Key | Spectrum app | Other apps |
|---|---|---|
| Time base knob | span (1-2-5) | phoenix's own (TG: not used) |
| Time base push | full span: the whole range of the time base the scope had before the analyzer | — |
| Horizontal position | centre | — |
| CH1/CH2 scale | dB/div; V rms and W: the reference level | dB/div |
| CH1/CH2 position | reference level | reference level |
| CH1 position push | peak to the reference level | — |
| Level knob | the active marker | EMI: the selected signal |
| Level push | marker to the peak | — |
| Auto | the signal in the middle; again: the signal and its harmonics, from 0 Hz | — |

Every other key, and every menu, stays phoenix's.

### With a mouse

Over the analyzer's picture a [USB mouse](USB_INPUT.md#mouse) belongs to the analyzer (since 0.14.0); over menus and the boxes at the top and bottom it works as on the normal screen.

| Do this | Spectrum | EMI pre-scan |
|---|---|---|
| click | the active marker goes to the highest point near the pointer | selects the signal nearest to it |
| wheel | span, a step of 1-2-5; what is under the pointer stays there, and a peak close to it counts as under it | – |
| drag | the picture moves along | – |
| double click | the whole range | – |
| wheel tilted | the centre, by a tenth of the span | – |

The tracking generator and the vector analyzer take no clicks. The right button is the Menu key everywhere.

The analyzer opens with the whole bandwidth, 0 to 100 or 150 MHz, or with the span it had when it was closed. From there
the span knob keeps the signal in view: as long as nobody chose a
centre, a narrower span moves to the signal, by its fundamental. A centre that was set (the position knob, the marker, a
setting) stays if there is a peak near it. The time base and the memory depth follow the span (`AUTOACQ`): a long record for a
narrow span, a fast one for a wide span.

## The web page's Spectrum tab

The page's **Spectrum** tab is this same analyzer, not a second one: it reads and writes
the settings through [`/api/spec`](WEB_API.md#spectrum-analyzer-apispec), so the scope's
screen and the page always show the same thing. The two lists at the top left turn the
analyzer on (CH1, CH2, both) and choose the application. If the `SPECTRUM` feature was
turned off, the tab offers to turn it on.

* **Spectrum:** the page draws the traces, limit lines and markers itself from the trace
  file, and a waterfall with one row a second (the scope's own waterfall has a row for every
  spectrum). Click the graph for the active marker, drag it to move the centre, turn the
  wheel to zoom, double-click for the whole range. `.csv` saves the traces, `.png` the
  picture.
* **Tracking generator, EMI, VSA:** the page shows the scope's screen, with buttons for
  their actions (Start, Normalise, Next signal, Measure now, ...).
* **Settings** has every setting of the chosen application, **Results** the markers, the
  measurement and, for EMI, the table of signals.

While the tab is open and in front, it asks the scope for a trace once a second and for the
settings every two seconds. In a tab in the background it asks for nothing.

The [Analyzer tab](WEB_ANALYZER.md) is different: it computes a spectrum in the browser from
one whole record, with more points and without touching the scope's screen.

From Python: `spectrum_status`, `spectrum_set`, `spectrum_do` and `spectrum_trace` in the
[SDK](../workspace/sdk/python/README.md).

## Menus

The analyzer has a side menu of its own, Utility → Apps → **Spectrum**
([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#the-apps-spectrum-and-system-menus)):

| Page | Items |
|---|---|
| 1 | Screen (off or one of the nine screens), Input (CH1, CH2, both), Auto, Range (bandwidth, 500 MHz), RBW |
| 2 | Window, Average, Measure (channel power, OBW, ACPR, ...), Harmonics (off, numbers, full), Peak |
| 3 | Next Peak, Unit, Source (live, record, file, synthetic), Zoom (detail, screen), Palette |
| 4 | Persist, Persist Inf, Auto Scale (density and waterfall), TG Sweep, TG Thru |
| 5 | TG Stop, Save CSV, Save SigMF, Return |

Math → **Spectrum** is the same setting as Screen. The items are in
`mods/60-dsomod/rootfs/usr/share/dsomod/menu.d/64-spectrum.menu`, all with
`feature = SPECTRUM`. The application and the view have no items of their own (Screen stands
for both); the web page, SCPI and the console set them one by one.

Screen is one setting for the app and the view together: `dsomod spectrum set
SCREEN waterfall` (off, spectrum, waterfall, density, time, peaks, markers, tg, emi, vsa)
turns the analyzer on, on CH1 if no channel was chosen, and opens that screen. The state
file has the current one in the line `SCREEN=`, which is worked out from the other settings
when the file is written and ignored when it is read.

They only write the state file or queue an action, so they return at once and never use
SCPI ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#what-the-command-must-do)).

## Decisions

Each decision was taken by the implementing agent (the user asked for decisions, not
questions) and is recorded here.

1. **Priority order.** After the core FFT and display: Density, Waterfall, ACPR/Channel
   Power, Tracking Generator, EMI, VSA, then the rest. This is the user's order.
2. **One job, outside phoenix.** All the computing runs in a separate process. nograb.so
   only copies (samples in, picture out, keys). A crash or a slow FFT cannot hang
   phoenix's UI, and the job can be killed at any time.
3. **The picture goes into phoenix's frame, not over the framebuffer.** It does not
   flicker, phoenix's menus and toasts stay on top, and it costs one memcpy of the plot
   per frame.
4. **Own fixed-point FFT.** The CPU has no FPU. A Q15 radix-2 FFT with block floating
   point is fast enough (`dsomod spectrum bench` measures it on the CPU it runs on).
   CMSIS-DSP (Apache-2.0) and GPL-3 code were only read for ideas; nothing was copied.
5. **Compressed screen records are not spectra.** While running, phoenix reads full-rate
   samples only when the screen holds at most 4000. The job flags anything else as NOT
   VALID instead of showing a misleading spectrum. Since 0.14.0 the job reads the
   FPGA's memory itself ([Zoom](#zoom-a-narrower-span-shows-more)), so this is left for
   `DETAIL=0` and for a phoenix the hook does not know.
6. **No real-time claim.** The duty cycle (capture time / time between captures) is shown
   instead.
7. **Density: Q8.8 counts with an exponential decay on the wall clock.** The research
   suggested `uint16` Q8.8. A `uint32` was used: a 770 × 400 graph is 1.2 MB, which fits,
   and infinite persistence then cannot overflow in practice. The decay follows Rigol's
   persistence time, not a spectrum count.
8. **Waterfall: `uint8` rows of 0.5 dB steps, with a time stamp per row and gap marks.**
   256 rows of 800 points is 200 KB.
9. **EMI QP/CAvg only with ≥ 20 repetitions in the record, or a steady envelope.**
   Otherwise the table says "not measured: record too short". Pre-compliance only.
10. **VSA runs natively, capped at 64K samples, with a lock check.** The research said
    ≥ 400K-point records would be needed for a full VSA. dsomod analyses what the record
    gives and shows "not synchronised" when the lock check fails. The table above says
    which symbol rates and time bases work.
11. **Tracking generator: one point per settled capture.** Its points per second are
    emulator figures only. It keeps 2 to 7 divisions on CH2 by changing V/div, and
    skips points that would need scan mode.
12. **Settings are one flat `KEY=VALUE` table.** Menu items, SCPI, the web page and the
    CLI share it, so a key added to `spec.c`'s table is everywhere at once.
13. **Menu commands never wait.** They write a file and send a signal, because phoenix
    runs them on its UI thread with a 3 s limit.
14. **SCPI `:SPECtrum`.** It goes through `scpi_call()` next to the plugins' `:PLUGin`, so
    port 5025, the web page's SCPI box and `dsomod scpi` all have it. The SCPI password
    filter runs first: over port 5025 the commands need the password when one is set.
15. **The trace file for the web page is binary** (float32 levels in the display unit), so
    a 2 Hz poll costs little. It is rewritten with a rename, so a reader never sees half a
    file.
16. **EMI limit presets are a guide.** Class A/B conducted values as commonly quoted,
    150 kHz–30 MHz only. Band A and the radiated bands have no preset; a limit file
    covers them.
17. **Demodulation stays in the web Analyzer's SDR row** (AM/FM/USB/LSB, experimental
    feature SDR) for now. The spectrum's marker frequency is what to tune it to. A native
    demodulator to WAV was left for later.
