# The web API

The dsomod web server (`dsomod web`,
[`web.c`](../workspace/custom_fw/src/dsomod/web.c)) runs with the network kernel. It serves
the web page and the API below on port 80 (`WEB_PORT=` in `dsomod_wifi.txt`). The page
uses this API and nothing else, so a script can do everything the page does.

A Python module for it is in [workspace/sdk/python](../workspace/sdk/python/README.md).

Status: **tested in the suniv emulator with phoenix 20250418 (4K-point records). Not yet
tested on a real scope.**

## Rules for every request

* **Addresses:** with `NET_ALLOW` set (space-separated IPv4 addresses or `a.b.c.d/N`
  blocks in `dsomod_wifi.txt`, imported into `/etc/dsomod/network.conf`), the server
  closes a connection from any other address right after it is accepted, without an
  answer. The scope itself (`127.0.0.1`) is always allowed; empty allows everyone. The
  same list applies to SCPI over TCP (port 5025). See [SECURITY.md](SECURITY.md).
* **SCPI over TCP (port 5025)** does not use the web password. An optional password
  ([SECURITY.md](SECURITY.md#scpi-over-tcp-password)): when one is set, send
  `:SYSTem:PASSword "..."` first. The Python module's `ScpiSocket` does that.
* **Login:** HTTP Basic, user `admin`, the web password. The DSOMOD menu shows it under
  Network. After 5 different wrong passwords, the scope refuses that address for 30 s
  (`429`).
* **POST** requests also need the header `X-DSO: 1`. A page on another site cannot send
  it (`403 missing X-DSO header`).
* While the password is still the default `admin`, the server answers only `/`,
  `/api/status` and `POST /api/password`. Everything else gets `403`.
* A request may be at most 16 KB, headers and body together (`431`/`413`).
* Errors come back as `text/plain` with a one-line message and the status code shown
  below.
* Plain HTTP by default: the password and the data cross the network readably. Optional
  [HTTPS](#https) encrypts them. See [SECURITY.md](SECURITY.md).

## Endpoints

| Request | Answer |
|---|---|
| `GET /` | the web page |
| `GET /api/status` | JSON: `model`, `version`, `serial`, `features` (the [experimental features](EXPERIMENTAL.md) that are on), `net_allow` (the `NET_ALLOW` list in use, empty = everyone), `https` ([below](#https); `null` when off), `uptime`, `net`, `phoenix`, `scpi`, `scpi_port`, `default_password`, `terminal` (whether `/api/term` is on). It includes the serial number |
| `GET /api/screen?h=HASH` | the screen, run-length coded ([below](#screen)); `204` when it still has hash `HASH`. While a [screen saver](SCREENSAVER.md) is on, a request with `h` gets one picture in three seconds and `204` in between |
| `GET`, `POST /api/display` | the scope's own display: `{"on":true}`; `on=0` switches it off, `on=1` on, on every screen ([DISPLAY_OFF.md](DISPLAY_OFF.md)). `GET /api/status` has it as `display` |
| `GET`, `POST /api/saver` | the [screen saver](SCREENSAVER.md): `open`, the settings, `city` and the last weather as `now` (`temp10` in 1/10 °C, `text`, `age` in s); `POST` with `name=NAME&value=VALUE`: `after`, `saver`, `when`, `weather`, `hours` as in `dsomod saver set`, `show` with `1` or `0`, `city` with a name (answers when the city was looked up, up to half a minute) or nothing |
| `POST /api/key` | `k=NAME&n=COUNT&hold=MS`: a front panel key or knob ([names](#keys)) |
| `POST /api/scpi` | `c=COMMAND`: one SCPI command through phoenix's own parser; the raw answer (`X-SCPI-Ms` header: how long it took) |
| `POST /api/scpi/batch` | text body, one command per line (at most 48): JSON `{"a": [answer or null, ...]}` |
| `GET /api/meas?m=M1,M2` | phoenix's automatic measurements, all at once ([below](#measurements)) |
| `GET /api/wave` | the record in the scope's memory, binary ([below](#waveforms-get-apiwave)) |
| `GET`, `POST /api/seg` | the records of Acquire → Segments ([below](#segmented-memory-apiseg)) |
| `GET`, `POST /api/spec`, `GET /api/spec/trace` | the spectrum analyzer: settings, results, traces ([below](#spectrum-analyzer-apispec)) |
| `GET`, `POST /api/sdr`, `GET /api/sdr/audio` | the radio receiver: what it hears, its settings, its sound ([below](#sdr-apisdr)) |
| `GET`, `POST /api/dab`, `GET /api/dab/audio` | DAB: the blocks, their stations, its settings, a station's sound ([below](#dab-apidab)) |
| `GET`, `POST /api/tv`, `GET /api/tv/audio`, `GET /api/tv/frame` | the TV: what it receives, its settings, its sound and its picture ([below](#tv-apitv)) |
| `GET`, `POST /api/ext` | the external module: its readings, a command ([below](#external-module-apiext)) |
| `GET /api/arb` | the generator's arbitrary waveform slots ([below](#arbitrary-waveforms-apiarb)) |
| `POST /api/arb` | write a slot |
| `GET /api/la` | the USB logic analyzer: devices, rates, the largest capture ([below](#logic-analyzer-apila)) |
| `POST /api/la` | one logic analyzer capture, binary |
| `GET`, `POST /api/colors` | the display colours (Tools → Display colors) |
| `GET`, `POST /api/clock` | the scope's clock: time, time zone, time server, RTC module ([below](#clock-apiclock)) |
| `GET`, `POST /api/features` | the experimental features ([below](#experimental-features-apifeatures)) |
| `GET`, `POST /api/menu` | the items dsomod and its plugins add to the scope's menus: list, run one ([below](#menu-items-apimenu)) |
| `GET`, `POST /api/plugins` | the plugins: list, upload, install, on/off, remove ([below](#plugins-apiplugins)) |
| `GET /plugins/NAME/PATH` | a file of a plugin's `www/` folder ([below](#plugins-apiplugins)) |
| `POST /api/term`, `/api/term/in` | a root shell: the Terminal tab ([below](#terminal-apiterm)) |
| `POST /api/restart` | restart phoenix (about 10 s) |
| `POST /api/password` | `pw=NEW`: a new web and SSH password (6 to 63 printable ASCII characters, not `admin`) |

Factory commands (`PRIVate:...`, the generator's `DDS:CAL:...`, `CLEA:EE...`) are refused
by `/api/scpi` and `/api/scpi/batch` (`403`). So are commands longer than 255 characters.

Examples with curl:

```sh
curl -u admin:PASSWORD http://SCOPE/api/wave -o rec.dsow
curl -u admin:PASSWORD -H X-DSO:1 --data-urlencode 'c=:TIMebase:SCALe?' http://SCOPE/api/scpi
curl -u admin:PASSWORD -H X-DSO:1 -d 'k=tbase%2B&n=2' http://SCOPE/api/key
```

## Waveforms: GET /api/wave

The record that phoenix holds is read the same way as Quick Fetch reads it
([QUICK_FETCH.md](QUICK_FETCH.md)), in one binary answer.

| Parameter | Meaning |
|---|---|
| `a`, `b` | the window: samples `a` to `b - 1` of each channel (default: the whole record) |
| `max` | the window comes as samples when it has at most `max` of them (default `2 * pts`) |
| `pts` | otherwise, it comes as `pts` (min, max) pairs per channel: 16 to 65536, default 2000 |
| `fmt=raw` | phoenix's own data instead: the file that Quick Save writes ([QUICK_FETCH.md](QUICK_FETCH.md#file-format)); [`dsomod_wave.py`](../workspace/tools/dsomod_wave.py) turns it into CSV |
| `seg=N` | record `N` of the last [segment capture](#segmented-memory-apiseg) instead of the scope's record (from 1; `404` when there is none). It is not read from phoenix, so it does not pause the scope |

The answer (`application/octet-stream`, "DSOW") has a 64-byte header, little endian:

| Bytes | Content |
|---|---|
| 0–3 | `DSOW` |
| 4–5 | version, u16: 1 |
| 6–7 | header length, u16: 64. The data start here |
| 8–11 | `n`, u32: samples per channel in the whole record |
| 12–15 | `a`, u32: the first sample of the window |
| 16–19 | `count`, u32: samples in the window |
| 20–23 | `m`, u32: points per channel in this answer |
| 24–27 | flags, u32: bit 0 set = min/max pairs |
| 28–35 | sample rate in Sa/s, f64 |
| 36–43 | time base in s/div, f64 |
| 44–51 | V/div of CH1 and CH2, f32 each; the probe factor is included |
| 52–55 | offset of CH1 and CH2 in ADC codes, i16 each |
| 56 | channels in the answer: bit 0 CH1, bit 1 CH2 |
| 57 | byte 29 of phoenix's header (running state, as phoenix sends it) |
| 58 | byte 30 of phoenix's header (trigger state) |
| 59–63 | zero |

Then, for each channel in the answer (CH1 first), `m` signed bytes (ADC codes), or `m`
pairs of (min, max) when bit 0 of the flags is set: pair `j` covers samples
`a + j * count / m` up to, but not including, `a + (j + 1) * count / m`.

```text
volts = (code - offset) / 25 * V/div          25 codes per division
time  = sample / sample rate                  from the record's first sample
```

* Byte 57 reads `0` even while the scope runs: phoenix stops for the read. The page does
  not use it.
* Each read pauses phoenix's acquisition and its screen for a moment. Reads are at least
  500 ms apart: a request that comes sooner waits. The `X-Wave-Ms` header gives the time
  the scope took.
* Only one program reads the record at a time: Quick Save, Math → Harmonics, the Bode
  plot, `CH1 to Arb` and the web all take the same lock (`/tmp/dsomod-wave.lock`).
  phoenix keeps one read position for the record, and two readers would mix their parts.
  A reader that stops half way (a client that goes away) leaves phoenix in the middle of
  the record; the next reader skips the rest of it.

| Status | Cause |
|---|---|
| `400` | `fmt` other than `bin` or `raw` |
| `416` | an empty window: `a` is not below `b` or beyond the record |
| `503` | the record could not be read (phoenix's SCPI hook not running, no data, out of memory); the message says which |

## Arbitrary waveforms: /api/arb

The four slots ARB1 to ARB4 of the generator (D models, [AWG.md](AWG.md)). A slot is 8192
bytes: 4096 samples, u16 little endian, 0 to 4095, 2048 = 0 V; 1 is −Amp/2 and 4095 is
+Amp/2 of Wave Gen's amplitude.

| Request | Answer |
|---|---|
| `GET /api/arb` | JSON: `menu` (Arb Slot's value), `busy` (a menu write is running), `slots` (four of `{state: "ok" \| "none" \| "bad", mine, desc}`: `mine` is true when dsomod wrote what the slot holds, `desc` says what it holds), `shapes` (`{key, name, what}`) |
| `GET /api/arb?slot=N` | the slot's 8192 bytes; `404` when it has no file or one that is not in phoenix's format |
| `GET /api/arb?shape=KEY` | a built-in shape, scaled to the full range; `422` for an unknown one |
| `GET /api/arb?expr=FORMULA` | a formula of `x`, the same as `dsomod arb write N -e` ([AWG.md](AWG.md#console)); scaled so that its min..max is the full range, or with `&raw=1` taken as it is (−1..1; the `X-Clipped` header counts the values cut). `422` with the formula's error |
| `POST /api/arb` | `slot=N&name=TEXT&d=DATA`: `DATA` is the 8192 bytes in base64url (`-` and `_`, no `=` needed). Writes the slot as `dsomod arb write` does: Wave becomes ARBn, phoenix saves the slot, the scope shows the wave for 10 s. JSON `{"msg": "ARBn: web: TEXT"}`. `400` for bad data, `409` while the menu or the console writes a slot, `503` when the write failed (the message says why) |

`GET` requests write nothing. A write takes about 3 s (phoenix needs 1.5 s after Wave
changes).

## Logic analyzer: /api/la

The USB logic analyzer on the scope's front port ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)).

`GET /api/la` answers JSON:

| Key | Meaning |
|---|---|
| `busy` | a capture is running (the web, the console or the analyzer's screen) |
| `max` | the most samples a capture may take: half the free memory, at most 32M |
| `rates` | the sample rates the analyzer plugged in can do, in Hz (a Kingst LA1010 and an SLogic8 U2 have fewer than an FX2) |
| `devices` | `{port, name, id, speed, fw, kingst, kind}` for each analyzer: `id` is the USB ID (`04b4:8613`), `speed` the link in Mbit/s, `fw` whether its firmware is loaded (fx2lafw or Kingst's; an SLogic8 U2 needs none: always true), `kind` one of `fx2`, `kingst`, `slogic`, `kingst` true for a Kingst |
| `hint` | only when there is no analyzer, but a device that could be one: what to do, for example to press an SLogic's button until its light is blue |

`POST /api/la` takes one capture:

| Parameter | Meaning |
|---|---|
| `rate` | samples per second, one of `rates` (default 1000000) |
| `n` | samples, 16 up to `max` (default 1000000) |
| `trig` | conditions such as `0r` or `2f,3=1`: per channel `r` rise, `f` fall, `e` either edge, `=0` / `=1` level; all must hold. Empty: no trigger |
| `pre` | percent of the samples before the trigger, 0 to 90 (default 10) |
| `wait` | seconds to wait for the trigger, 1 to 60 (default 10) |

The scope captures into its memory first and answers when the capture is complete. To
cancel a capture that waits for its trigger, close the connection. The answer
(`application/octet-stream`, "DSOL") is run-length coded, little endian:

| Bytes | Content |
|---|---|
| 0–3 | `DSOL` |
| 4–5 | version, u16: 1 |
| 6–7 | header length, u16: 32. The runs start here |
| 8–11 | `n`, u32: samples |
| 12–15 | sample rate in Hz, u32 |
| 16–19 | the trigger's sample, u32; `0xffffffff` without a trigger |
| 20–23 | flags, u32: bit 0 triggered, bit 1 high-speed link, bit 2 partial (the analyzer stopped early) |
| 24–27 | number of runs, u32 |
| 28–31 | the rate the scope read at, samples per second, u32 |

Then each run: one byte, the value of D0–D7 (D0 = bit 0), and its length in samples as an
unsigned LEB128 number (7 bits a byte, low bits first, bit 7 set when another byte
follows). The lengths add up to `n`.

Headers: `X-LA-Device` names the analyzer and its port, `X-LA-Ms` gives the time the scope
took, `X-LA-Stream-Ms` the time from the analyzer's first transfer of samples to its last
(the wait for the trigger and the capture, less about one transfer), and on a partial
capture `X-LA-Note` says why it stopped (for example a read too slow for the rate).

| Status | Cause |
|---|---|
| `400` | a parameter out of range; the message names it |
| `409` | the analyzer is in use: another capture, or its screen on the scope |
| `503` | no analyzer, a USB error, or out of memory; the message says which |
| `504` | the trigger did not come within `wait` |

```sh
curl -u admin:PASSWORD -H X-DSO:1 -d 'rate=4000000&n=2000000&trig=7f' http://SCOPE/api/la -o cap.dsol
```

## Screen

`GET /api/screen` answers the framebuffer as it shows on the panel (red and blue as the
panel shows them), little endian:

```text
u16 width, u16 height, u32 hash, then runs of (u16 count, u16 RGB565 colour)
```

With `?h=HASH` (the hash of the last answer, as 8 hex digits) the answer is `204` while
the screen is unchanged. With `Accept-Encoding: gzip` the answer is gzipped (8–17 KB a
frame).

## Keys

`k` is one of: `menu f1 f2 f3 f4 f5 page trigger save acquire display horizontal decode
utility ch1 ch2 math measure auto single run force wavegen cursor key25 help usb default`;
the knob pushes `ch1pos.push ch2pos.push hpos.push level.push multi.push ch1scale.push
ch2scale.push tbase.push`; the knob turns `ch1pos+ ch1pos- ch2pos+ ch2pos- hpos+ hpos-
level+ level- multi+ multi- ch1scale+ ch1scale- ch2scale+ ch2scale- tbase+ tbase-`.
`n` (1–20) presses it that many times, 250 ms apart. `hold` (ms, up to 6000) holds a key
down; holding Menu for 3.5 s opens the dsomod menu. A display that is off stays off
([DISPLAY_OFF.md](DISPLAY_OFF.md)).

## Segmented memory: /api/seg

[Segmented memory](EXPERIMENTAL.md#segmented-memory) (experimental feature `SEGMENTS`).

`GET /api/seg` gives the state and the records of the last capture:

```json
{"capturing": false, "want": 10, "count": 10, "error": "",
 "segments": [{"i": 1, "t": 1796699255662, "bytes": 8128, "min": [-1.48, 0], "max": [1.48, 0.8]}]}
```

`t` is the scope's clock in ms since 1970 when the record was read; `min` and `max` are
CH1's and CH2's lowest and highest voltages (0 for a channel that was off); `error` says
why the last capture stopped early. A record itself: `GET /api/wave?seg=N`.

`POST /api/seg` with `n=N` (2 to 1000) starts a capture of `N` records, `n=0` stops one.
It answers `{"msg": "..."}`; `400` for another `n`, `409` when a capture runs already,
`503` when phoenix's SCPI hook is not running.

## Camera: /api/cam

The [USB camera](CAMERA.md) and the page's Camera tab.

* `GET /api/cam`: JSON. `open` 0 or 1; `saved`: the pictures in the scope as `[name, bytes]`. While the screen is open: `state` (`none`: no camera, `start`, `live`, `fail`), `name`, `w`, `h`, `fps` (drawn on the scope), `frozen`, `zoom` (1, 2, 4), `turn`, `message`.
* `GET /api/cam/picture`: the camera's last picture as it sent it (JPEG); a new one about twice a second while `/api/cam` is asked for. `?n=cam_001.jpg`: one of the saved ones. 404 if there is none.
* `POST /api/cam` with `do=` `open`, `close`, `freeze`, `live`, `save`, `zoom1`, `zoom2`, `zoom4` or `turn` (the other way round). 409 when the screen is not open. `open` stops the oscilloscope until `close`.

```sh
curl -u admin:PASSWORD -H X-DSO:1 -d do=open http://SCOPE/api/cam
curl -u admin:PASSWORD -o picture.jpg http://SCOPE/api/cam/picture
```

## SDR: /api/sdr

The [radio receiver](SDR.md) and the page's SDR tab.

* `GET /api/sdr`: JSON. Closed: `{"open":0,"bands":[...]}`. Open: `f` (Hz), `band` and `seg` (places in `bands` and its `parts`, −1: none), `mode`, `bw`, `step`, `span`, the other settings, `phase` (`setup`, `view`, `scan`, `plan`, `read`),
  `at` and `of` (samples read of the piece), `piece` (pieces so far), `secs`, `rate`, `dbm`, `snr`, `lock`, `rds` (`pi`, `name`, `text`, `kind`, `clock` ...), `stations` as `[Hz, dB]`, and the spectrum `trace` in dBm between `t0` and `t1` Hz.
  With Pieces on Gapless: `gapless` 1 while it streams, `joined` 1 when the last piece goes on where the one before it ended, `gaps` so far, `reader_cpu` in percent, `share` how much of the time is received, 0 to 1 (under 1: [parts are left out](SDR.md#fm-radio-with-parts-left-out)). On FM radio with short holes `dense` is 1 while it reads twice as many of them, and `idle` is the percentage of the processor that nobody uses. Then a new piece comes every 0.45 to 1 s, and every one of them has to be fetched.
  `gen` is the sound at GEN OUT as it is set (0 off, 1 to 5: 0.1, 0.2, 0.5, 1, 2 Vpp), `gen_state` how it goes (1 plays, 0 off, −1 it could not start), `gen_dry` how often the sound ran out (between pieces: each time), `gen_late` quarters of the generator's table written too late (each is a tick).
  A value that is not known is `null`. With `?listen=1` the scope's screen shows that a page is listening; ask every few seconds.
* `GET /api/sdr/audio?n=N`: piece `N` as a WAV file (mono, 16 bits, 8 to 42 kHz). The last eight are kept; an older one answers with a newer one of the eight, a missing one with 404.
  When parts were left out, straight lines stand in their places, and a chunk of its own behind the sound says which samples are real. Programs that play WAV files skip it. Little endian: `dsmd` (4 bytes), the length of what follows (32 bits),
  version 1 (16 bits), the number of runs (16 bits), the de-emphasis' factor a of the file as a ÷ 32768 (32 bits, `y += a (x - y)`; 0: none), then for each run its first sample and how many (two of 16 bits). The page takes the de-emphasis out, fills the parts in, and puts it back.
* `POST /api/sdr` with `name=NAME&value=VALUE`: what `dsomod sdr set` takes ([commands](SDR.md#files-and-commands)), `name=do` with `best`, `next`, `prev` or `scan`, or `name=open` with `1` or `0`, or `rtl` for [an RTL-SDR stick](RTLSDR.md) as the source.
* With the stick `GET /api/sdr` has `rtl` (1: it runs, 0: not looked for yet, −1: no stick, `message` says why), `tuner`, `gain` (0: auto, 1 to 12: a fixed one), `gain_db` (the one that is set now) and `ppm`. Its levels are dB under a full converter less the gain, not dBm.
  `set` takes `gain` (`auto` or dB) and `ppm` (−200 to 200) then, and refuses `input`, `range` and `pieces`. `offset` is how many Hz an FM station is above its frequency.

```sh
curl -u admin:PASSWORD -H X-DSO:1 -d 'name=open&value=1' http://SCOPE/api/sdr
curl -u admin:PASSWORD -H X-DSO:1 -d 'name=freq&value=98.1M' http://SCOPE/api/sdr
curl -u admin:PASSWORD -o piece.wav 'http://SCOPE/api/sdr/audio?n=1'
```

## DAB: /api/dab

The [DAB screen](DAB.md) and the page's DAB tab.

* `GET /api/dab`: JSON. Always `open` (0 or 1). While it is open: `phase` (`setup`, `look`, `read`, `idle` or `play`), `block` (the chosen one), `now` (the one that is looked at or read, or empty), `stay`, `input`, `range` (0: auto) and `vdiv` (V), `over` (1: the input is too strong), `fs` (the last record's rate), `calc_ms` (what working out the last list took), `message` and its `kind` (0 a hint, 1 good, 2 a warning), `screen` (`full`, or `name` while only a station's name is on it), and `blocks`, all 38 from 5A to 13F:
  * `name`, `f` (its middle, Hz), `state` (`new`, `none`, `weak`, `signal`, `list` or `done`), `level` (dB over the quietest place of the band); once looked at `cn` (dB over the noise and all that falls onto it); once read `reads` and `lists`;
  * with a list: `eid`, `ensemble`, `time` (the ensemble's, local), `offset` (Hz), `cu` (of 864 capacity units), `fibs` and `bad` (blocks of the list with a right and a wrong checksum), and `services`: `sid`, `name` (empty until it came), `data` (1: no sound), `kbps`, `codec` (`DAB+` or `DAB`), `protection`, `kind`, `language`.
* While a station plays `GET /api/dab` has `play` as well: `state` (`base`, `find`, `learn`, then `on`), `block`, `sid`, `name`, `kbps`, `right` (% of the packets of the last 2 s that came right, −1: not known yet), `cn` (dB), `run` (another number each time something starts to play), `piece` (the newest piece's number), `rate` (48000 or 32000), `sbr`, `ps`, `stereo` (how it is coded) and `fs` (samples a second).
* `GET /api/dab/audio`: the sound, for as long as the connection is open. A row of messages: a letter, a length (three bytes, the highest first), then that many bytes.
  `S`: `play` as above in JSON, or `null`, every 2 s and when it changes. `A`: a piece, 12 packets: 0.24 to 0.72 s of sound, 0.48 with most stations.
  A piece is its number (four bytes, the highest first), then for each packet its length (two bytes; 0: it did not come right, play silence as long), how it is coded (1: 48 kHz, else 32; 2: SBR; 4: stereo; 8: parametric stereo; from 16 on the MPEG surround mode), how many packets are in 120 ms, and the packet: an AAC access unit with 960 samples a frame.
  At most three such connections; the fourth is refused with 503, and with 409 when DAB is not open. The connection ends when DAB closes.
* `GET /api/dab/audio?n=N`: piece `N` alone; the last 16 are kept, others are a 404. Every request disturbs the reception, so the connection above is better.
* `GET /aac.wasm`: the page's decoder for the packets ([faad2](../workspace/custom_fw/src/faad2/README.md)).
* `POST /api/dab` with `name=NAME&value=VALUE`: what `dsomod dab set` takes ([commands](DAB.md#files-and-commands)), or `name=open` with `1` or `0`.

```sh
curl -u admin:PASSWORD -H X-DSO:1 -d 'name=open&value=1' http://SCOPE/api/dab
curl -u admin:PASSWORD http://SCOPE/api/dab
```

## TV: /api/tv

The [TV](TV.md) and the page's TV tab.

* `GET /api/tv`: JSON. Always `open` (0 or 1) and `channels` (the names for `channel`). While it is open: `channel`, `f` (the picture's carrier, Hz), `mode` (`colour` or `gapless`), `input`, `colour` (1 when the picture is in colour now), `sound`, `rate` and `range` (0: auto), `fs` (the sample rate), `div`, `bw` (Gapless: the picture's width, Hz), `folded`, `offset` (where the carrier lies from a quarter of the rate, Hz),
  `stream`, `lock` (0: no syncs, 1: locked, 2: no vertical sync), `snr` (dB), `level`, `share` (of the time read, 0 to 1), `samples_s`, `picture_s` and `sound_s` (samples a second that came, went into the picture, into the sound), `lines_s`, `job_cpu` and `reader_cpu` (percent), `live`, `piece` (sound pieces made), `audio_rate`, `sound_offset` (Hz),
  `source` (`antenna` or `video`), `tint`,
  `bright`, `contrast`, `saturation`, `runs`, `skipped`, `gaps`, `lost`, `vsync`, `lost_runs`, `colour_lines`, `line_us`, `play` (1: a recording plays), `loops`, `record` (bytes recorded so far), `message`.
  With `source` = `video` ([composite video](VIDEO_IN.md)) also: `vmode` (`fast` or `sharp`), `system` (as set: `Auto`, `PAL`, `NTSC`, `SECAM`, `B/W`), `found` (as recognised), `vlock` (0: no field found, 1: locked, 2: no vertical sync), `lines` (a field), `interlaced`, `field_hz`, `line_hz`, `fields_s` (drawn a second), `rows` (of the picture in use), `subcarrier` (Hz), `sync_mv`, `white_mv` (the brightest, above blanking), `burst_mv` (from top to bottom), `noise_mv`, `vdiv_mv`.
  With `?live=1` the scope makes the sound and the picture for the page; ask at least every few seconds, else it stops making them.
* `GET /api/tv/audio?n=N`: sound piece `N` (counted from 1, up to `piece`) as a WAV file, mono, 16 bits, 31 to 33 kHz, half a second. The last eight are kept in eight places, `N` modulo 8: ask only for `piece` − 7 to `piece`, any other number gets what lies in its place, and 404 when nothing does.
* `GET /api/tv/frame`: the picture as a BMP, 600 × 576 (composite video: 600 × `rows`, 243 to 576), 16 bits a pixel (RGB565 with its masks), rows from the top. A new one once a second while `?live=1` is asked for; 404 before the first.
* `POST /api/tv` with `name=NAME&value=VALUE`: what `dsomod tv set` takes ([commands](TV.md#files-and-commands)), or `name=open` with `1` or `0`.

```sh
curl -u admin:PASSWORD -H X-DSO:1 -d 'name=open&value=1' http://SCOPE/api/tv
curl -u admin:PASSWORD -H X-DSO:1 -d 'name=channel&value=E3' http://SCOPE/api/tv
curl -u admin:PASSWORD 'http://SCOPE/api/tv?live=1'
curl -u admin:PASSWORD -o picture.bmp http://SCOPE/api/tv/frame
```

## Spectrum analyzer: /api/spec

The [spectrum analyzer](SPECTRUM_SCPI.md#web-api) (feature `SPECTRUM`, on by default). The
page's [Spectrum tab](SPECTRUM_ARCHITECTURE.md#the-web-pages-spectrum-tab) and the Python
SDK use it:

* `GET /api/spec`: JSON with `feature`, `busy`, `settings`, `keys` (each setting's type
  and range or names) and `last` (the job's last results). It answers with the feature
  off too (`"feature":0`).
* `POST /api/spec` with `key=KEY&value=VALUE`: one setting; `MODE` (`off`, `ch1`, `ch2`,
  `both`) starts or stops the job, `do` with `ACTION [ARG]` runs an action. It answers
  `{"ok":true}`, or `{"ok":false,"error":"..."}` with `400` (no such key, a bad value)
  or `409` (the job is off or cannot start, or the feature is off). Like every POST it
  needs `X-DSO: 1`; it runs in a child process, because it may start the job.
* `GET /api/spec/trace`: the job's trace file as it is (`application/octet-stream`,
  `DSPT`, its layout in [SPECTRUM_SCPI.md](SPECTRUM_SCPI.md#web-api)); `404` while the job
  is off (its last file stays in `/tmp`, but is not served then). The job rewrites it
  once a second, so polling it faster gains nothing; a read costs the server one small
  file read.

Tested in the emulator, from the PC: with the feature off, `GET` answered `"feature":0`,
`POST` `409`, the trace `404`, and a `POST` without `X-DSO` `403`. With it on,
`MODE=ch1` started the job (`200`, `"busy":1`); the trace was a `DSPT` file of 712
points, 0 to 25 MHz, all of trace 1 filled; `NOPE=1` and `MODE=xyz` gave `400` with the
reason; `do=peak` gave `200`. After `MODE=off`, `"busy":0` and the trace `404`.

## External module: /api/ext

The [external module](EXT_MODULE.md) (experimental feature `EXT`; both requests answer
`403` while it is off).

`GET /api/ext` gives the link, the module and its readings:

```json
{"link": "usb", "shown": true, "hello": "DSOMOD-EXT 1 rp2040 0.9.0", "error": "",
 "t": 1796702446870, "line": "temp=27.4 C;adc0=1650 mV",
 "readings": [{"name": "temp", "value": "27.4", "unit": "C"}, {"name": "adc0", "value": "1650", "unit": "mV"}]}
```

`shown` is true while the scope shows the readings (Utility → System → Ext Module): they are then
the scope's last read (`t`, its clock in ms since 1970), and `error` is why its last read
failed. Otherwise the request asks the module `HELLO?` and `READ?` itself (up to about
5 s when it does not answer); `error` then says why there is no reading. Values stay
text, as the module sent them.

`POST /api/ext`:
* `c=COMMAND`: one command of the [protocol](EXT_MODULE.md#protocol), answered as
  `{"answer": "OK"}`. An `ERR ...` answer is still `200`; no answer, no module or no link
  is `502` with the reason as text.
* `show=1` or `show=0`: the readings on the scope on or off (as the menu item),
  `{"msg": "..."}`.

## Clock: /api/clock

`GET /api/clock` ([CLOCK.md](CLOCK.md)):

```json
{"ms": 1797087600123, "set": true, "tz": "+03:00", "zone": "UTC+03:00", "source": "ntp",
 "net": {"on": true, "state": "connected", "server": "", "last": "ok 2026-12-12 15:00:00 UTC+03:00, from time.cloudflare.com, changed by +0.1 s"},
 "rtc": {"chip": "DS3231", "state": "set"}}
```

* `ms`: the scope's clock, which holds local time, as if it were UTC, in ms since 1970.
* `set`: `false` while the clock is before 2024. `tz`: the setting, empty if there is none;
  `zone`: its offset now. `source`: `ntp`, `rtc`, `browser`, `file`, or empty when the time
  is the one kept from the last run.
* `rtc.chip`: `DS3231`, `DS1307`, `none` or `off`.

`POST /api/clock` with one of these, answered as `{"msg": "..."}`; `409` with the reason as
text when it did not work:

| Body | Does |
|---|---|
| `tz=ZONE` | sets the time zone: `+03:00`, or a POSIX rule such as `<+01>-1<+02>,M3.5.0/2,M10.5.0/3` |
| `ms=UTC_MS&tz=ZONE` | sets the clock, UTC in ms since 1970; `tz` may be left out |
| `ntp=0`, `ntp=1` | time from the network off or on |
| `sync=1` | asks the time server now; the answer comes later, in `net.last` |

## Experimental features: /api/features

`GET /api/features` lists every [experimental feature](EXPERIMENTAL.md), on or off:

```json
{"features": [{"name": "AUDIO", "title": "Audio analyzer", "where": "Save/Recall > Save WAV; web Analyzer > Audio", "on": true}]}
```

`POST /api/features` with `name=NAME&on=1` (or `on=0`) turns one on or off, as
`dsomod feature on|off NAME` does, and answers `{"msg": "..."}`. An unknown name or a
missing `on` gives `400`; a settings file that cannot be written, `503`. The scope's menus
change at phoenix's next start (`POST /api/restart`); the web page shows or hides the
feature's panels at once.

## Menu items: /api/menu

Every item dsomod, a plugin or your own `.menu` file adds to the scope's side menus
([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#adding-an-item)). The web page's
Screens panel is made from it. The same reader (`menud.h`) serves the menus and this
request, so both always have the same items.

`GET /api/menu`:

```json
{"items": [
  {"menu": "spectrum", "text": "Screen", "src": "64-spectrum.menu", "type": "choose",
   "feature": "SPECTRUM", "off": false, "units": ["Off", "Spectrum", "Waterfall"], "unit": 0},
  {"menu": "system", "text": "USB Devices", "src": "71-system.menu", "type": "button"}]}
```

* `menu`: the menu file the item is in, or the name of one of dsomod's own menus: `apps`
  (Utility → Apps), `spectrum` (Apps → Spectrum), `system` (Utility → System). An item in several
  menus is listed once for each.
* `units`, `unit`: the choices of a `choose` item and the one its state file says now,
  counted from 0.
* `feature`, `off`: the feature it belongs to, and whether that is off. Such
  an item is not in the scope's menus.

`POST /api/menu` with `menu=MENU&text=TEXT`, and `u=N` (the choice) for a `choose` item,
runs the item's command as the scope's menu does, and answers `{"msg": "...", "unit": N}`:
the message the scope would show, and the choice it has now. Errors: `404` no such item,
`400` no such choice, `409` the feature is off, or the command refused, with its reason. A
`button` that opens a full screen (Logic Analyzer, dsomod Menu) stops phoenix until somebody
leaves it on the scope.

```sh
curl -u admin:PASSWORD -H X-DSO:1 -d 'menu=spectrum&text=Screen&u=2' http://SCOPE/api/menu
```

## Plugins: /api/plugins

The [plugins](PLUGINS.md) (experimental feature `PLUGINS`; every request here answers
`403` while it is off).

`GET /api/plugins` lists the installed plugins, the events and whether Plugin Meas runs:

```json
{"plugins": [{"name": "pulse", "version": "1.0.0", "title": "Pulse", "description": "...",
  "author": "dsomod", "dsomod": "0.9.0", "requires": "", "events": "", "problem": "",
  "on": true, "parts": ["measure", "web"]}],
 "events": ["boot", "phoenix-start", "network-up", "usb-in", "usb-out", "saved"],
 "measuring": false}
```

`problem` says why a plugin cannot be turned on (a manifest that is wrong, a dsomod that is
too old, a signature that does not match); `parts` are those of `menu`, `event`, `scpi`,
`measure`, `web` that it has. `signer` is the name of the trusted key it is signed with
(empty when it is not), `needs` its `NEEDS` line ([PLUGINS.md](PLUGINS.md#signatures)).

A `.tar` is uploaded in parts, because a request may be 16 KB at most:
`POST /api/plugins?up=OFFSET` with the bytes as the body (`application/octet-stream`).
`OFFSET` is 0 for the first part, which starts a new upload, and then the size so far;
the answer is `{"size": N}`. A wrong offset, or more than 8 MB in all, gives `400`. The
page sends parts of 12,000 bytes.

`POST /api/plugins` with a form:
* `install=1`, and `enable=1` to turn it on: installs the uploaded file and deletes it;
* `name=NAME&on=1` or `on=0`: turns a plugin on or off;
* `remove=NAME`: removes one.

They answer `{"msg": "..."}`, or `409` with the reason as text when it was refused (a bad
`.tar`, a missing requirement, a plugin that another one needs). Menu items change at
phoenix's next start (`POST /api/restart`).

`GET /plugins/NAME/PATH` serves `www/PATH` of a plugin that is on (up to 1 MB; names of
`A-Z a-z 0-9 . _ -` that do not start with `.`; `404` otherwise), with a content type by
the extension (`.js .css .html .json .svg .png .txt .csv`, else
`application/octet-stream`). The plugins' SCPI commands go through `/api/scpi` like any
other.

## Terminal: /api/term

A root shell for the web page's Terminal tab (0.11.0, [TERMINAL.md](TERMINAL.md)). On while
SSH with a password is, or as `WEB_TERMINAL` says; `403` when it is off. At most two at a time.

`POST /api/term` with `cols=C&rows=R` (20 to 200, 5 to 80) starts a login shell. The answer
(`application/x-ndjson`) stays open as long as the shell runs: one JSON object per line, each
with only what changed. Closing the connection ends the shell. `409`: two are open.

| Key | |
|---|---|
| `id` | the first line: the terminal's number for `/api/term/in` |
| `s` | `[cols, rows]`, first and after a change of size |
| `r` | `[[y, ROW], ...]`: rows of the screen that changed |
| `h` | `[ROW, ...]`: rows that left the screen at the top, oldest first (200 at most between two lines) |
| `c` | `[x, y, visible]`: the cursor |
| `k` | 1: the arrow keys send their application codes (`ESC O A` in place of `ESC [ A`) |
| `t`, `b` | a new window title; 1: the bell |
| `x` | the shell's exit status (-1: it did not end by itself); the last line |

`ROW` is `[text, style, text, style, ...]`. `style` holds attributes in its low bits: 1 bold, 2 dim,
4 italic, 8 underlined, 16 reversed, 32 hidden, 64 struck out, 128 has a text colour, 256 has a
background; the colours (0 to 255, xterm's palette) are `style >> 9 & 255` and `style >> 17 & 255`.

`POST /api/term/in?id=ID` sends the request's body to the shell as typed bytes. With
`&size=COLSxROWS` the terminal changes its size. Without both it only says that the page is still there: a
terminal that hears nothing for 150 s ends. Send one request at a time, or letters may change
places. `410`: this terminal is closed; `503`: it does not take input now, send it again.

## Measurements

`GET /api/meas?m=M1,M2`: `Mn` is a hex mask of the items wanted for CHn. The bit of an
item is its index in phoenix's list: `FREQuency PERIod VAVG VMAX VMIN VPP VTOP VMID VBASE
VAMP RMS OVERshoot PREShoot PERIodRMS PERIodMEAN RTIMe FTIMe PPULses NPULses PDUTy NDUTy
FRR FFF FOVshoot RPREshoot BWIDth FRF FFR LRR LRF LFR LFF`. The answer is JSON
`{"state": S, "ch": [CH1, CH2, CH3, CH4, Math]}`, each `null` or 32 values (`null`: not
computed). `S`: 1 values, 0 measurements are off on the scope, 2 no frame yet (try again),
−1 this phoenix has no fast measurements. The items asked for are switched on in phoenix.
How it works: [NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#scpi-over-the-network-srcdsomodpscpic-scpic).

## Address list (NET_ALLOW): tested in the emulator

2026-12-09, suniv emulator (instance 6, `USBNET=1`). The PC's connections reach the
emulated scope through QEMU's user network and podman, from the PC's own address.

* `NET_ALLOW=10.9.9.0/24` (without the PC's address): `curl` to the web port got an
  empty reply (exit 52), and a connection to port 5025 was closed without an answer.
  Through an SSH tunnel (`ssh -L ...:127.0.0.1:80`, so from `127.0.0.1` in the scope),
  `/api/la` answered `200` and `:TIMebase:SCALe?` answered on port 5025.
* `NET_ALLOW=garbage 300.1.1.1`: both entries skipped, only the scope itself allowed; the
  PC was refused.
* A changed `network.conf` applied to the next connection, without a restart.
* `/api/status` gave `net_allow` as the list in use, and `""` without one.

## HTTPS

Off by default. The web server (`dsomod web`) serves the same page and API over TLS when
it is started with `-t PORT` (443 is usual). With `-r` as well, a request on port 80 from
another host gets `301` (`308` for a POST) to the same path on `https://`, before any
password is asked for. Requests from the scope itself (`127.0.0.1`) are not redirected.
dsomod-net starts the web server; how its settings turn HTTPS on is in
[NETWORK.md](../workspace/custom_fw/docs/NETWORK.md).

Everything else is as on port 80: the same login, `NET_ALLOW`, the lock-out after wrong
passwords (counted for the browser's own address), and the same answers. SCPI over TCP
(port 5025) stays plain text.

**Certificate.** The scope uses, in this order:

1. your own: `/etc/dsomod/https/own.crt` (the certificate, PEM or DER; a chain in order,
   the server's first) and `/etc/dsomod/https/own.key` (its private key, PEM or DER,
   RSA or EC; mode 600). If one of the two is there but they cannot be used (no key in
   the file, a key of another certificate), the server says why in its log and runs
   without HTTPS; it does not fall back to its own.
2. its own: an EC P-256 key (`/etc/dsomod/https/key.der`, mode 600) and a self-signed
   certificate (`cert.der`) that it makes on first use, in about a second. The
   certificate names the scope's host name, `<host name>.local` and the addresses it had
   then; it is valid from 2024 to the year 9999, so a wrong clock does not matter.

A browser warns about a self-signed certificate. Before you accept it, compare the SHA-256
fingerprint the browser shows with the one the scope gives on its console or over SSH:

```text
# dsomod web --cert
certificate: self-made (/etc/dsomod/https/cert.der)
key:         EC
chain:       1 certificate(s)
SHA-256:     56:F7:B1:BC:...:8D:6A
```

`dsomod web --cert --new` makes a new key and certificate (for example after a change of
host name); the web server uses it from its next start. `/api/status` gives
`"https": {"port", "redirect", "cert" ("own" or "self-made"), "sha256", "this" (this
request came over HTTPS)}`, and the page's Info tab shows the port and the fingerprint
(a fingerprint read over the connection it is meant to check proves nothing; read it on
the scope).

**Python:** `Scope("https://192.168.1.50", pw, fingerprint="56:F7:...")` accepts only the
certificate with that SHA-256 and raises `ScopeError` for any other. Without a fingerprint
the certificate must pass Python's normal checks (`cafile=` names a file of trusted
certificates). See [the SDK](../workspace/sdk/python/README.md#https).

**How it works** ([`web_tls.c`](../workspace/custom_fw/src/dsomod/web_tls.c),
[BearSSL](https://www.bearssl.org/), MIT, in `workspace/custom_fw/src/bearssl`,
[licence](licenses/BearSSL.txt)): the web server accepts the connection itself (its
`NET_ALLOW` check, its client table with the browser's address), makes a socket pair,
keeps one end as an ordinary plain-text client and passes the TCP socket and the other
end to one TLS process (`dsomod-tls`). That process runs every TLS connection in one
`poll()` loop with BearSSL's engine and keeps one session cache, so a browser's further
connections resume the session instead of a full handshake. If it ends, the web server
starts it again 2 s later. TLS 1.2 only, ECDHE (X25519 or P-256) with
ChaCha20-Poly1305 first (the ARM926 has no AES instructions), then AES-GCM; no
renegotiation. No HSTS header: with a self-signed certificate it could lock browsers out.

Limits and costs:

* Each TLS connection takes 28 KB of RAM in the TLS process (BearSSL's context, a 16.7 KB
  input buffer for a full TLS record, an 8 KB output buffer). The TLS process keeps at
  most 24 connections and ends the one idle the longest when a 25th comes. The web
  server's own limit of 8 clients at once applies to HTTP and HTTPS together, as before.
  Measured: 0.7 MB RSS for the idle TLS process, 0.8 MB at most with six connections.
* A slow or stuck handshake does not hold anything else up: the TLS process handles all
  connections in one non-blocking loop, and port 80 and SCPI (5025) do not go through it
  at all. A connection that has not sent a complete request within 30 s (the web
  server's idle limit) is closed, handshake or not; the TLS process then ends it within
  3 s. A handshake's key exchange holds the TLS process for its duration (about 0.2 s
  in the emulator with the EC key), so a flood of new connections slows HTTPS, not
  port 80.
* The private key never leaves the scope: no API answer, log line or `--cert` output
  contains it; the key file the scope makes is mode 600 in a mode 700 directory.
* The `dsomod` binary grows by 88 KB (BearSSL is linked as a static library, so only
  the parts in use are in it).

### HTTPS: tested in the emulator

2026-12-09, suniv emulator (instance 6, `USBNET=1`), at a host load of 15 to 17. The
emulator forwards only ports 22, 80 and 5025, so the test ran `dsomod web -p 80 -s 0
-t 5025 -r` (HTTPS on 5025).

* The scope made its key and certificate on `dsomod web --cert`. OpenSSL read it as
  version 3, `ecdsa-with-SHA256`, `O = dsomod, CN = phoenix`, 2024 to 9999,
  `CA:FALSE`, key usage digital signature, extended key usage server authentication,
  `DNS:phoenix.local, DNS:phoenix, IP Address:10.0.2.15`; `openssl verify` with it as its
  own trust anchor: OK. `curl --cacert` with that certificate connected to
  `https://phoenix.local` without `-k`.
* `openssl s_client`: TLS 1.2, `ECDHE-ECDSA-CHACHA20-POLY1305`; `-reconnect`: the next
  five connections `Reused` (session resumption).
* A full handshake took 0.19 to 0.27 s with the EC key and 0.54 to 0.57 s with an own
  RSA-2048 key (`ECDHE-RSA-CHACHA20-POLY1305`), in the emulator.
* The page (285 KB, not compressed): 1.0 to 1.2 s over HTTP, 1.9 to 3.4 s over HTTPS.
  Six downloads at once for 40 s: 24 pages; meanwhile `:TIMebase:SCALe?` answered in
  0.46 s on average (0.33 s without them), at most 1.42 s.
* Headless Chrome (certificate accepted) on `https://`: the live screen (87 screen
  requests in 15 s), `/api/scpi`, `/api/wave`, and the Info tab's HTTPS rows.
* `-r`: `GET` on port 80 from the PC → `301` with `Location: https://127.0.0.1:5025/...`
  (path and query kept), `POST` → `308`; from `127.0.0.1` (an SSH tunnel) → `200`.
* Five different wrong passwords over HTTPS from `127.0.0.1` → `429` for the 6th
  request, as over HTTP; the PC's address was not locked by that. (From the PC the count
  never reached 5 while the PC's browser tab kept logging in successfully: a good login
  from an address clears its count, as on port 80.)
* Own certificates: RSA-2048 and EC P-384 pairs from OpenSSL (PEM, PKCS#8 keys) were
  taken, `--cert` gave the same SHA-256 as `openssl x509 -fingerprint`; an RSA
  certificate with an EC key, and with the key of another RSA certificate, were refused
  ("of different types", "does not belong to the certificate").
* Python: `fingerprint()` and `Scope(..., fingerprint=...)` read `/api/status`, SCPI and
  a record; a wrong fingerprint and no fingerprint (self-signed) were refused; an
  `http://` host with `-r` on gave `ScopeError` 301 naming the `https://` address.
* `kill -9` of the TLS process: a new one 2 s later, and the next request answered.
  Stopping the web server ended the TLS process too. The normal start (no `-t`) answered
  `"https": null`.
