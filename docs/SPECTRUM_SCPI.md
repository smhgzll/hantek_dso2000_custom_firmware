# Spectrum analyzer: SCPI, web API and command line

How to control dsomod's spectrum analyzer ([SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md))
from a program. The feature `SPECTRUM` is on by default. Everything here was
tested in the emulator only.

## Where the commands are served

`:SPECtrum` commands go through `scpi_call()`, next to the plugins' `:PLUGin`. That means:

* port 5025 (network SCPI);
* the web page's SCPI box;
* `dsomod scpi` on the console;

all have them. phoenix has no `:SPECtrum` subsystem, so these commands never reach phoenix
and never wait for it.

**Password.** The SCPI password filter runs before `scpi_call()`. When a SCPI password is
set ([SECURITY.md](SECURITY.md)), port 5025 needs it for `:SPECtrum` as for everything
else.

While the `SPECTRUM` feature is off, a query answers `ERR the SPECTRUM feature is off ...`
and a command is dropped. The reason is then given by `:SPECtrum:ERRor?`.

## Commands

Short and long forms work as usual: `:SPEC:FREQ:CENT` is `:SPECtrum:FREQuency:CENTer`.
Numbers may carry SI suffixes: `100k`, `1.5M`, `2G`, `10m`.

| Command | What |
|---|---|
| `:SPECtrum:MODE OFF\|CH1\|CH2\|BOTH`, `:SPECtrum:MODE?` | the analyzer on a channel, or off. On starts the job; the answer to the query is 0..3. |
| `:SPECtrum:STATe?` | 1 while the job runs |
| `:SPECtrum:APPlication SPECTRUM\|TG\|EMI\|VSA` | the application |
| `:SPECtrum:FREQuency:CENTer <Hz>` / `:SPAN` / `:STARt` / `:STOP` (and `?`) | the frequency range. Start and stop are turned into centre and span. |
| `:SPECtrum:BANDwidth:RESolution <Hz>` (`:BWIDth:RES`), `:VIDeo` | RBW (0 = auto) and the video average |
| `:SPECtrum:DISPlay:REFerence <level>`, `:DISPlay:SCALe <dB/div>`, `:DISPlay:VIEW <view>` | display |
| `:SPECtrum:TRACe<n>:MODE OFF\|WRITE\|MAXHOLD\|MINHOLD\|AVERAGE\|VIEW` | trace n (1..4) |
| `:SPECtrum:TRACe<n>:DATA?` | trace n's levels in the display unit, comma separated, left to right (-999: no value) |
| `:SPECtrum:MARKer<n>:MODE OFF\|NORMAL\|DELTA\|FIXED\|NOISE\|BAND` | marker n (1..8) |
| `:SPECtrum:MARKer<n>:X <Hz>`, `:X?` | its frequency |
| `:SPECtrum:MARKer<n>:Y?` | its level in the display unit |
| `:SPECtrum:MARKer<n>:PEAK` | marker n to the highest peak |
| `:SPECtrum:DO <action>[,<argument>]` | an action (below) |
| `:SPECtrum:RESult?` | every result line, `KEY=VALUE;KEY=VALUE;...` |
| `:SPECtrum:RESult? <KEY>` | one result, e.g. `:SPEC:RES? RBW`, `:SPEC:RES? EVM_RMS` |
| `:SPECtrum:<KEY> <value>`, `:SPECtrum:<KEY>?` | any setting by its key (`:SPEC:KEYS?` lists them; `dsomod spectrum keys` gives types and ranges) |
| `:SPECtrum:KEYS?` | the keys, comma separated |
| `:SPECtrum:ERRor?` | the last error, `-200,"text"`, or `0,"No error"` |

These aliases name the same keys: `WINDow` (WIN), `DETector` (DET), `AVERage` (AVG),
`SOURce` (SRC), `MEASure` (MEAS), `UNIT`, `VIEW`, `PROFile` (PROFILE) and `REFLevel` (REF).
Names in answers are upper case.

The settings are only written, and the job is poked. A command never waits for an
acquisition, so read the result a moment later, at most about a second.

### Actions

`:SPECtrum:DO` and `dsomod spectrum do`:

| Action | What |
|---|---|
| `auto` | the signal in the middle; again: the signal and its harmonics |
| `peak`, `next`, `next-left`, `next-right`, `mkr-center`, `mkr-ref` | marker search and moves |
| `counter` | frequency counter at the active marker |
| `harmonic-markers` | markers 2..8 on the harmonics of marker 1 |
| `freeze`, `single`, `clear` | stop the display, one more spectrum, clear traces |
| `store-ref`, `ref-on`, `ref-off` | the reference trace |
| `save`, `sigmf` | CSV + JSON of the spectrum; the record as SigMF (USB stick) |
| `baseline`, `spurmap`, `alias` | IMD baseline, the internal spur map (input terminated), the alias check |
| `autorange` | the smallest V/div at which the channel does not clip |
| `cal-point <level>` | the tone at the active marker is `<level>` (display unit): a point of the calibration profile |
| `dens-auto`, `dens-clear`, `wf-clear` | density and waterfall |
| `tg-start`, `tg-stop`, `tg-norm`, `tg-norm-clear`, `tg-save` | the tracking generator |
| `emi-next`, `emi-prev`, `emi-band` | EMI signal table, band reset |
| `vsa` | run the VSA now |

## Results

`/tmp/dsomod-spec.last` holds the job's last results, rewritten once a second.
`dsomod spectrum status` prints it, `:SPECtrum:RESult?` reads it, and `/api/spec`
returns it as `last`. The main keys:

* **Acquisition:** `FS`, `FS_ACQ`, `DECIMATED`, `VALID`, `SAMPLES`, `N`, `SEG`, `RBW`,
  `DF`, `ENBW_BINS`, `F_LO`, `F_HI`, `FMAX_OK`, `EXT`, `CLIPPED`, `RUNNING`, `FROZEN`,
  `UNIT`, `FRAME_MS`, `REC_S`, `DUTY`, `APP`.
  * `VALID=0` means a compressed screen record (see the architecture page).
  * `DUTY` is the capture time over the time between captures.
* **The record:** `DEEP=1` while it comes from the FPGA's memory, then `DEPTH` (points), `DECIM` (1: the samples themselves), `READ_MS`.
* **Markers:** `MK<n>=frequency,level`.
* **The signal:** `SIGNAL_F`, its fundamental in Hz. `HV<n>=frequency,level,dBc` for harmonic n,
  `AV<n>=frequency seen,true frequency,level` for one that the sampling folded down.
* **Measurement:** the measurement's own keys and `LINE<i>`, the table's lines.
* **EMI:** `EMI<i>=frequency,peak dBµV,QP dBµV or nm,CAvg dBµV,reason`.
* **VSA:** `VSA_SYNC`, `EVM_RMS`, `EVM_PK`, `MAG_ERR`, `PHASE_ERR`, `FREQ_ERR`,
  `CLOCK_ERR_PPM`, `IQ_OFFSET`, `MER`, `QUAD_ERR`, `GAIN_IMB`, `RHO`, `SYMBOLS`, `FC`.
  When not synchronised, `VSA_WHY` gives the reason instead.
* **Tracking generator:** `TG_RUNNING`, `TG_DONE`, `TG_N`, `TG_MAX_DB`, `TG_FMAX`,
  `TG_BW3_LO`, `TG_BW3_HI`, `TG_FAILS`, `TG_SWEEPS`, `TG_PASSES`, `TG_MSG`.

## Web API

These endpoints are served by `web.c` ([WEB_API.md](WEB_API.md#spectrum-analyzer-apispec)):

* `GET /api/spec`: `{"feature":0|1,"busy":0|1,"settings":{KEY:"value",...},"keys":[...],"last":{KEY:"value",...}}`.
  `keys` gives each key's type (`i` integer, `d` number, `n` name list, `s` text) with its
  range or names.
* `POST /api/spec`, `key=KEY&value=VALUE`: a setting.
  * Key `MODE` starts or stops the job.
  * Key `do` with value `ACTION [ARG]` runs an action.
* `GET /api/spec/trace`: the display traces, binary, little endian, rewritten once a
  second; `404` while the job is off.

The trace file's layout:

| Offset | Type | What |
|---|---|---|
| 0 | char[4] | `DSPT` |
| 4 | u32 | version (1) |
| 8 | u32 | points across the graph (npts) |
| 12 | u32 | flags: bits 0-3 traces 1-4 on, 4 reference trace, 5 upper limit, 6 lower limit, 7 extended, 8 stopped, 9 synthetic, 10 limit failed |
| 16 | f64 | f_lo (Hz, the left edge) |
| 24 | f64 | f_hi (Hz, the right edge) |
| 32 | f64 | the highest frequency in Native mode |
| 40 | f32 | reference level |
| 44 | f32 | dB/div |
| 48 | i32 | unit (0 dBm, 1 dBV, 2 dBmV, 3 dBµV, 4 dBFS, 5 Vrms, 6 W) |
| 52 | i32 | app (0 spectrum, 1 TG, 2 EMI, 3 VSA) |
| 56 | i64 | time (s) |
| 64 | f32[npts] × k | the levels (display unit; NaN no value) of each set flag bit 0-6, in bit order |

Point i is at f_lo + (i + 0.5) × (f_hi − f_lo) / npts.

## Command line

```text
dsomod spectrum on|ch1|ch2|both|off     the analyzer (Math > Spectrum)
dsomod spectrum status                  on or off, and the last results
dsomod spectrum keys                    every setting with its type and range or names
dsomod spectrum set KEY VALUE ...       settings, in pairs
dsomod spectrum get KEY
dsomod spectrum do ACTION [ARG]         an action (table above)
dsomod spectrum tap [SECONDS]           what pspec.c taps from phoenix (diagnostics)
dsomod spectrum bench [N ...]           FFT and drawing times on this CPU
dsomod spectrum run [--bg]              the job in the foreground (normally started by "on")
```

## Files

| File | What |
|---|---|
| `/etc/dsomod/spectrum.conf` | the settings kept across reboots |
| `/etc/dsomod/spectrum-limit.csv` | limit line: `frequency_hz,upper[,lower]` in the display unit (TG: dB) |
| `/etc/dsomod/spectrum-emilimit.csv` | EMI limit file (`EMILIM file`): `frequency_hz,qp_dbuv,avg_dbuv`, interpolated in log f |
| `/etc/dsomod/spectrum-cal/NAME.csv` | calibration profile: `# max_gain_db=`, then `frequency_hz,correction_db,uncertainty_db` (`do cal-point`, or `dsomod cal resp CH --profile NAME`: [CALIBRATION.md](CALIBRATION.md#dsomod-cal-resp)) |
| `/etc/dsomod/spectrum-spurs.csv` | the internal spur map (`do spurmap`) |
| `/etc/dsomod/spectrum-ref.csv` | the stored reference trace |
| `/etc/dsomod/spectrum-tgnorm.csv` | the tracking generator's thru sweep |
| `USB: dsomod_spec_NNN.csv/.json` | `do save`: every bin (frequency, level, V², raw V²) with the settings in comments; the display traces and markers as JSON |
| `USB: dsomod_iq_NNN.sigmf-data/-meta` | `do sigmf`: the record as SigMF `ri16_le`, with `dsomod:volts_per_unit` |
| `USB: dsomod_tg_NNN.csv` | `do tg-save`: frequency, gain, phase, normalised gain, valid, limit fail |
