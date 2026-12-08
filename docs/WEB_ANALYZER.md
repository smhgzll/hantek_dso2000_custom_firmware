# The web Analyzer

The Analyzer tab of the web page reads the record in the scope's memory and works on it
in the browser:

* a waveform view that zooms down to single samples;
* values and cursors;
* an FFT with averaging, max hold and a waterfall;
* virtual channels (expressions of CH1 and CH2);
* CSV, binary and PNG export;
* a report in one HTML file.

The [Logger tab](#the-logger-tab) of the same page logs the scope's automatic
measurements over time, and the Logic tab has a [live view](#the-logic-tab-live-view).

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

## The Logger tab

The Logger tab logs phoenix's automatic measurements in the browser: one row per
interval, a chart, the lowest, highest and average value of each column, and a CSV file.
It is the web counterpart of the scope's own logger (Measure → Logger,
[LOGGER.md](LOGGER.md)), which writes to a USB stick.

Code: the `<section id="log">` part of
[`web_index.html`](../workspace/custom_fw/src/dsomod/web_index.html) and its last
`<script>`; `logNew`, `logAdd`, `logStat`, `logCsv`, `logPlot` and `niceTicks` are
between the `ana:pure` markers and have unit tests. The scope side is the existing
[`GET /api/meas`](WEB_API.md#measurements); nothing new runs on the scope.

### Use

1. On the right, pick the measurements (the 22 of the Scope tab's Measure panel) and the
   channels. Each channel gets each measurement: CH1's columns first, then CH2's.
2. Pick the interval: 0.5, 1, 2, 5, 10, 30 or 60 s.
3. `Start`. `Stop` ends it; `Continue` goes on in the same log. The measurements cannot
   change while the log has rows: `Clear` first (it asks when the rows were not saved).

| Control | What it does |
|---|---|
| `pause while stopped` | the scope's own logger's rule: when the scope stops (STOP, or a Single capture that is done), one more row, then none until it runs again. phoenix measures a stopped record again and again, so without it the log fills with copies of one row. Off: a row every interval whatever the scope does |
| `CSV` | every row: `time` (the PC's local time, with ms), `seconds` from the start, then one column per measurement, `CH1 Frequency (Hz)` and so on. Values in V, s, Hz or %, the unit the scope's SCPI answers in; an empty cell is no value. Lines end in CR LF |
| `PNG` | the chart |
| chart: left, right | a column on each axis, each scaled to its own values. Click a row of the table to put it on the left axis, Shift+click for the right axis |
| time shown | all rows, or the last minute, 10 minutes, hour or 24 hours |
| table | per column: the last value, the lowest, the highest, the average, the standard deviation and the number of values |

The line breaks where rows are missing for more than three intervals (a pause, the scope
stopped); a row on its own is drawn as a dot. Hover over the chart for the time and
values of the nearest row.

### How it works

Each row is one `GET /api/meas` with the items of the log for each channel: every value
of one frame comes in one answer (pscpi.c `#MEAS`). With `pause while stopped`, a
`RUNning?` comes before it. The time of a row is the PC's clock when the answer came.

* **Next to the scope's own logger.** Both ask `#MEAS`. Asking for an item sets its bit
  in the mask of the items phoenix computes; it does not touch the list of measurements
  on the screen, which is what the scope's logger's columns follow. So the scope's logger
  does not start a new file because of the web page, and it does not lose rows: phoenix
  answers one request at a time and each takes a new frame. Neither logger takes the
  other's lock (`/tmp/dsomod-logger.lock` belongs to the scope's logger only).
* **No record reads.** The Logger tab never reads the record (`/api/wave`,
  `DATA:ALL?`), which pauses the acquisition and can freeze phoenix's UI
  ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#quick-fetch)). `#MEAS` does not take phoenix's event
  lock, except for a moment when it switches an item on.
* **One request at a time.** A row starts only when the one before it is complete. When
  the scope answers more slowly than the interval, the next row starts as soon as the
  last one is complete, and the line above the chart gives the real time between rows.
* **Timing.** The ticks come from a Web Worker, because browsers slow down the timers of
  a page that is not shown; a worker's timers keep their pace.

### Limits

* The rows live in the browser tab. Closing or reloading it loses them; the page asks
  first while there are rows not saved as CSV. A log stops at about 4 million values
  (for example 1,000,000 rows of 3 columns, or 88,888 rows of all 44).
* The time is the PC's clock, not the scope's.
* While the scope's analyzer screen or the dsomod menu is open, phoenix does not run:
  the rows fail and the line above the chart says why. Logging goes on once phoenix
  is back.
* Only CH1 and CH2, the values phoenix computes (the same as its screen's).

### Tested in the emulator

2026-12-09, suniv emulator (instance 6, `USB=1 USBNET=1 DUT_FC=1000`), phoenix
20250418, headless Chrome on the page; the scope's logger ran at the same time
(`dsomod logger start`, a row every 1 s, the screen's measurements PKPk, Freq, +Duty
of CH1).

* **Values.** The generator played a 1 kHz sine, then 2 kHz, 500 Hz and 1 kHz again
  (`:DDS:FREQ` over the web API); the CH1 Frequency column followed with 1000, 2000,
  500 and 1000 Hz, CH1 Vpp 0.992 V. Table: min 500 Hz, max 2 kHz.
* **Pause while stopped.** `RUNning OFF` during the log: one more row, then none for 16 s
  until `RUNning ON`; the chart broke its line there.
* **The scope's logger** wrote all its rows into one file (`dsomod_log_002.csv`, 74 rows
  in the same time), with its own columns: the web log did not change them.
* **phoenix stayed responsive:** during the log, 23 `:TIMebase:SCALe?` queries answered
  in 0.69 s on average (at most 1.43 s), and the screen changed 21 times in 75 s.
* **Rate.** Alone, 1 s gave 15 rows in 14 s. With the scope's logger and the queries above
  at the same time, the emulated scope answered about every 1.7 s, and the line above
  the chart said so.
* **CSV**: the header `time,seconds,CH1 Frequency (Hz),CH1 Vpp (V),CH1 RMS (V)`, CR LF.
* **Unit tests** (`make test-web`): the statistics (with values missing, and the standard
  deviation of small changes on a large value), the CSV, the chart's reduction to at most
  four points per pixel column with its gaps, and the axis ticks.

## The Logic tab: live view

`Live` next to `Capture` on the Logic tab ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#web-page))
captures again and again with the settings and the trigger on the page, and shows each
capture as it comes: the decoders run on it, and the zoom, the position and the cursors
stay while the captures keep the same length. `Stop` ends it (and frees the analyzer at
once when a capture waits for its trigger). When a capture's trigger does not come
within `Wait`, the next one starts at once, and the line counts the misses.

Code: `laFetch`, `laShow` and `laLive` in the Logic tab's script of
[`web_index.html`](../workspace/custom_fw/src/dsomod/web_index.html), `laLiveStats`
between the `ana:pure` markers (unit-tested), and the `X-LA-Stream-Ms` header of
[`POST /api/la`](WEB_API.md#logic-analyzer-apila) in `web.c`.

### Rate and dead time

The line under the trigger gives the means of the last 20 captures:

```text
Live 0.66 captures/s · 1.51 s a cycle: sampled 371 ms (25 %), dead 1.14 s (75 %)
     = scope 660 ms + network 460 ms + browser 20 ms · last 19 captures
```

| Part | What it is |
|---|---|
| captures/s, cycle | from one capture shown to the next |
| sampled | the time the analyzer sent samples: the wait for the trigger and the capture's own window (`X-LA-Stream-Ms`, at least `n / rate`) |
| dead | the rest of the cycle: nothing was sampled, a trigger in this time is missed |
| scope | the scope's time beyond the sampling: starting the analyzer over USB, stopping it, coding the runs (`X-LA-Ms` less the sampling) |
| network | the request and the answer on the network |
| browser | reading the answer, the decoders, drawing, and the gap to the next request |

Each capture is a separate one on the scope: the analyzer is started, streams until the
capture is complete, and stops. There is no sampling between captures, which is the dead
time above. It shrinks with longer captures (more of each cycle is sampled) and with
fewer samples to send.

### Tested in the emulator

2026-12-09, suniv emulator (instance 6), the virtual FX2 analyzer, the page in headless
Chrome.

* `FX2LA=realtime USBNET=1` (samples at the real rate): 50 kHz, 20,000 samples (a
  400 ms window), trigger D1 rise, 30 s live: 0.66 captures a second, 1.51 s a cycle,
  371 ms sampled (25 %), dead time 1.14 s (scope 660 ms, network 460 ms, browser 20 ms).
  The emulated scope's USB and network are slow, and the analyzer stops there above
  about 100 kHz (QEMU's MUSB model); these numbers say how the page measures, not how
  fast a real scope is.
* `FX2LA=1 USBNET=1` (samples as fast as the guest reads): 1 MHz, 100,000 samples,
  trigger D0 rise, UART on D2 decoded every capture (796 items); the zoom (samples
  20,000 to 40,000) and cursor A stayed through 20 captures.
* An impossible trigger (`5r,7=1`) with Wait 1 s: three misses counted in 6 s; `Stop`
  ended it and the analyzer was free (`GET /api/la`: `busy` false) 1.5 s later.
* Unit tests: the means, the dead time and its parts, and a stream shorter than the
  window (the emulator's) counted as the window.
