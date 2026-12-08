# The web Analyzer

The Analyzer tab of the web page reads the record in the scope's memory and works on it
in the browser:

* a waveform view that zooms down to single samples;
* values and cursors;
* an FFT with averaging, max hold and a waterfall;
* virtual channels (expressions of CH1 and CH2);
* CSV, binary and PNG export;
* a report in one HTML file.

The scope only sends the record ([`GET /api/wave`](WEB_API.md#waveforms-get-apiwave)).
Everything else runs in the browser, so the scope does no extra work.

Status: **tested in the suniv emulator with phoenix 20250418 (4K-point records). Not yet
tested on a real scope.**

Code: the `<section id="ana">` part of
[`web_index.html`](../workspace/custom_fw/src/dsomod/web_index.html), and `api_wave` in
[`web.c`](../workspace/custom_fw/src/dsomod/web.c). The functions between `ana:pure begin`
and `ana:pure end` have unit tests: `make test-web` runs
[`tests/web_page_test.js`](../workspace/custom_fw/tests/web_page_test.js) (needs node).

## Use

Open `http://<scope>/` and choose **Analyzer**.

### Reading

| Control | What it does |
|---|---|
| `Read` | reads the record once |
| `Auto` | reads it again every 2, 5 or 10 s while the tab is open and the browser window shows it. After the page changes the memory depth, it waits 5 s |
| `Samples: up to …` | a record or zoomed window with more samples than this comes as a min/max overview (about one point per screen pixel). Zoom in, and the page reads that part again as samples. `Overview only` never reads samples |

Each read pauses the scope's acquisition and its screen for a moment (Quick Fetch's
way, [QUICK_FETCH.md](QUICK_FETCH.md)). The line next to the buttons shows the channels,
the number of points, the sample rate and how long the read took.

### The waveform

Ten divisions across, ten up. Each channel is drawn at its own V/div and offset, as on
the scope.

* Mouse wheel: zoom in or out around the pointer.
* Drag: move.
* Double-click: the whole record.
* Click: cursor A. Shift+click: cursor B.
* In the Values list, click a channel's name to hide or show it.

**Values** gives Vpp, RMS, mean and frequency of the samples in view, for each channel
and virtual channel. The frequency counts rising crossings of the middle level, with a
hysteresis of an eighth of the peak-to-peak. **Cursors** gives the time at A and B, Δt,
1/Δt, and each channel's value at A and at B with the difference.

These are computed from the 8-bit record. They are not phoenix's own measurements;
those are on the Scope tab under Measure.

### FFT

| Control | What it does |
|---|---|
| source | CH1, CH2 or a virtual channel |
| window | Hann, Blackman-Harris, flat top, Hamming, rectangular |
| average | the rms average of the spectra of the last 4, 16 or 64 reads |
| `dBV` / `V rms` | the vertical scale |
| `Linear` / `Log` | the frequency axis |
| `Max hold` | keeps the highest level of each frequency |
| `Waterfall` | one row per read, newest on top |
| `Reset` | clears the average, the max hold and the waterfall |

The FFT length is the largest power of two that fits in the samples in view, up to
262,144. A 4,000-point record therefore uses its first 2,048 samples; the line under the
plot says so. The levels are V rms per bin, corrected for the window's gain. The table
lists the six highest peaks, with their frequency interpolated between bins and their
level against the first peak. A change of source, window, length or sample rate starts
the average again.

### Virtual channels

Four expressions, M1 to M4, on the Virtual tab, computed over the whole answer. Each one
is drawn on its own scale (shown at the top right of the plot). The expressions are kept
in the browser.

* Names: `CH1`, `CH2` (volts), `t` (s), `dt`, `fs`, `pi`, `e`, and M1–M3 above it.
* Operators: `+ - * / ^`.
* Functions of one value: `abs sqrt exp ln log10 sin cos tan asin acos atan sinh cosh
  tanh floor ceil round sign`.
* Functions of two values: `min max pow atan2`.
* Functions of the record:
  * `diff(x)`: d/dt;
  * `integ(x)`: running integral;
  * `avg(x, n)`: moving average of n samples;
  * `lpf(x, fc)` and `hpf(x, fc)`: one-pole filters, fc in Hz;
  * `mean(x)`, `rms(x)` and `pp(x)`: one number each.

Examples:

* `CH1*CH2/0.1`: power, with a 0.1 Ω shunt on CH2.
* `CH1-CH2`: a differential signal.
* `integ(CH1)`.
* `lpf(CH1, 1000)`.

Virtual channels need the samples, not the min/max overview.

### Export

| Button | File |
|---|---|
| `CSV` | the samples in view: `time_s`, the channels in volts, the virtual channels |
| `.bin` | phoenix's own record file, a new read ([`dsomod_wave.py`](../workspace/tools/dsomod_wave.py) turns it into CSV) |
| `PNG` | the plots as they are shown |
| `Report` | one HTML file ([below](#report)) |

### Report

`Report` saves `dsomod_report_<date>_<time>.html`. It holds:

* the notes from the Notes tab;
* the scope's screen;
* the waveform and spectrum plots;
* the values in view;
* the virtual channels;
* the FFT peaks;
* the scope's settings (time base, channels, trigger, acquisition, and the generator on D models).

Open the file and print it to PDF from the browser if you need a PDF. The report names
the model and the dsomod version. It does not include the serial number.

## Limits

* **Not tested on a real scope.** The emulator models records of up to 4K points. A record
  of more than 4K points has the right layout there, but the wrong sample spacing
  ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#quick-fetch)).
* Every read stops the acquisition and the screen for a moment. `Auto` every 2 s does that
  every 2 s.
* In the emulator, phoenix's UI froze while a record was read after the memory depth went
  400K → 4K → 40K ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#quick-fetch)). Don't change the memory
  depth during a read. `Auto` waits 5 s after the page itself changes it, but it cannot
  see a change made with the scope's knobs.
* The samples are 8-bit: the FFT's noise floor is that of an 8-bit ADC.
* The time axis counts from the record's first sample, not from the trigger.
* A record of millions of points takes as long to send as Quick Fetch does
  ([QUICK_FETCH.md](QUICK_FETCH.md)), and the browser holds it in memory. The sample limit
  (default 400K) keeps a whole-record read to an overview.
* CH1 and CH2 only (the DSO2000 has two channels). D0–D7 of the USB logic analyzer are on
  the page's Logic tab ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#web-page)), not synchronised
  with CH1 and CH2.

## Tested in the emulator

2026-12-08, suniv emulator with the network kernel (`USBNET=1`, `DUT_FC=1000`), phoenix
20250418, 4K memory. The generator played `Sine+H3` from ARB2 at 1 kHz and 1.52 Vpp into CH1,
and through the RC into CH2. Headless Chrome drove the page.

* **API.** A whole record (4,000 points a channel) was 8,064 bytes, read in 0.57 s by
  the scope and 0.59 s in the browser. CH1 was 0.6005 V rms, CH2 0.4225 V rms. `pts=500`
  gave 500 min/max pairs. `a=1000&b=1100` gave those 100 samples. `fmt=raw` gave the same
  8,128 bytes as the Quick Fetch file. An empty window gave `416` and `fmt=x` gave `400`. At
  10 ms/div the header said 0.01 s/div.
* **Values.** CH1 1.52 Vpp, 600 mV rms, 1 kHz.
* **FFT.** H3 at −20.0 dB against the fundamental (the shape has it at −20 dBc). Average
  4, max hold, log axis and the waterfall all worked. In the overview mode, the FFT asked
  for samples.
* **Virtual channels.** `CH1-CH2`, `CH1*CH2` (2 kHz, as a product of two 1 kHz signals
  should be) and `lpf(CH1, 1000)` were drawn. `(1+2` gave the error `')' expected`.
* **Cursors** one period apart: Δt 1 ms, 1/Δt 1 kHz.
* **Exports.** The CSV had 601 lines for 600 samples in view, with the header
  `time_s,CH1_V,CH2_V,M1,M2,M4`. `.bin` was 8,128 bytes. The report was 248 KB, and a search
  of it found no serial number.
* **Auto** every 2 s: 5 reads in 14 s.
* **Unit tests** (`make test-web`): 39 checks of the DSOW parser, the FFT against a plain
  DFT, the spectrum level of a 1 V sine, the peak finder, the statistics, the expression
  evaluator and the Arb editor's helpers.
