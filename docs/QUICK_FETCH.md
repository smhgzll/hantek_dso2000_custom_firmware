# Quick Fetch: the waveform record, fast

phoenix keeps the whole record of the last acquisition in memory: up to 8M points with
one channel on and 4M per channel with two, depending on Acquire → memory depth. Reading
it over USB SCPI from a PC takes one round trip per packet of a few KB, so a long record
takes minutes. Quick Fetch reads it inside the scope, where a round trip costs little, and
writes it to a USB stick or sends it over the network as one file.

| | |
|---|---|
| Where | Save/Recall → **Quick Save**; `dsomod wave` in a console or over SSH |
| Package | 60-dsomod (the network part also needs 70-network) |
| Firmware | phoenix 20250418 with `nograb.so` (its SCPI socket, `pscpi.c`) |
| Emulator | tested (2026-12-07) |
| Real scope | **not tested yet** |
| Fallback | phoenix's own Save → waveform; `PRIVate:WAVeform:DATA:ALL?` over USB from a PC |

## Use

* **On the scope:** plug in a USB stick and press Save/Recall → **Quick Save**. A message
  says "Quick save: saving the record to USB ...". When the file is written, a second
  message gives its name, size and the time it took, for example `Saved
  dsomod_wave_001.bin (7 KB, 1.2 s)`. Files are numbered `dsomod_wave_001.bin` to
  `dsomod_wave_999.bin`. Without a stick the message says so.
* **Over the network:** `ssh admin@SCOPE dsomod wave - > rec.bin`.
* **In a console on the scope:** `dsomod wave FILE` (or `-` for stdout); `dsomod wave
  --usb` does what the menu item does. `WAVE_DEBUG=1` prints each answer's header to
  stderr.
* **As a WAV file:** `dsomod wave --wav FILE` (or `--wav --usb`, which writes
  `dsomod_audio_NNN.wav`) writes 16-bit PCM at the record's sample rate, CH1 left and CH2
  right. With the experimental feature `AUDIO` on, Save/Recall → **Save WAV** does it
  from the menu ([EXPERIMENTAL.md](EXPERIMENTAL.md#audio-analyzer)).
* **On the PC:** `workspace/tools/dsomod_wave.py rec.bin > rec.csv` writes time (s) and
  volts per channel. `--raw` gives ADC counts, and `--info` prints only the record's
  settings. It needs Python 3 and nothing else. `workspace/tools/dsomod_rate.py rec.bin`
  tells whether the record's samples were all measured at its stated rate, or one in two
  is a copy or computed, and how the even samples differ from the odd ones (offset, gain,
  timing, and the image and fs/2 tone that makes), which at 1 GSa/s is the mismatch of the
  ADC's two interleaved converters ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#which-chip-is-which-inferred)).

## How it works

`dsomod wave` sends phoenix's own command `PRIVate:WAVeform:DATA:ALL?` again and again on
one connection to `nograb.so`'s SCPI socket. That is the same parser a PC reaches over
USB. Each answer is one packet of the record, and the position field says which.
`dsomod` stops when it has as many bytes as the header's total. The file it writes is the
first answer's 128-byte header followed by the data of all answers.

The menu item must return at once: phoenix waits for it, and the fetch needs phoenix. So
`dsomod native quick-save` starts `dsomod wave --usb` as a detached process and returns.
That process reports through the toast file (`/tmp/dsomod-toast`, see
[NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md)).

## File format

What phoenix 20250418 sends, checked in the emulator against phoenix's own settings and
measurements. The SCPI manual's description differs in places, marked below.

Header (128 bytes; ASCII fields are not NUL-terminated):

| Bytes | Content |
|---|---|
| 0–1 | `#9` |
| 2–10 | length of this answer, header included (9 digits) |
| 11–19 | total bytes of samples in the record (9 digits) |
| 20–28 | position of this answer's samples in the record (9 digits) |
| 29 | running state (`0`/`1`) |
| 30 | trigger state |
| 31–38 | time base in picoseconds, unsigned 64-bit little-endian. The manual calls bytes 31–46 "channel offsets"; these 8 bytes follow the time base (2 µs/div → 2,000,000; 200 µs/div → 200,000,000; 10 ms/div → 10,000,000,000, which needs more than 32 bits) |
| 39–46 | offset (position) of CH1 to CH4 in ADC counts, signed 16-bit little-endian each (CH1 at 0.5 V offset and 0.5 V/div → 25) |
| 47–74 | V/div of CH1 to CH4, 7 characters each (`5.0e-01`); the probe factor is included (10x probe at 0.5 V/div → `5.0e+00`) |
| 75–78 | channels on, `1`/`0` for CH1 to CH4 |
| 79–87 | sample rate in Sa/s (`1.250e+08`) |
| 88–93 | "sampling multiple" (6 digits) |
| 94–102 | trigger time of the frame (NUL in every test) |
| 103–111 | start time of the frame (`+0.00e+00` in every test) |
| 112–127 | reserved |

The manual says the answers after the first have a 29-byte header. phoenix 20250418
sends the full 128-byte header on every answer. `dsomod wave` checks the position field
of each answer, so a different layout ends with an error, not with a corrupt file.

**A read that ends half way.** phoenix stops its acquisition with the first answer of a
record and sets it going again with the last one. A reader that goes away in between
(killed, a web client that left, Harmonics turned off) would leave the scope in STOP, and
the next reader in the middle of the old record; and a packet read after the acquisition
was started again (Run, a V/div knob) makes phoenix crash. phoenix has a cleanup, but only
for its own USB reader, after 5 s. `nograb.so` does the same for dsomod's readers
([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#calls-into-phoenix-pscpic)): at once when a reader says so
(`#REC`), after 5 s of silence otherwise, and when a knob, a key or a command changes a setting:
the change is made at once, and the record is given up. `dsomod wave` then ends with "the scope was used while its record was
read"; read it again. Between two packets the web page and the other commands get their
answers (each packet is a connection of its own).

**No record.** While the scope waits for a trigger its memory is being written, so the record
on the screen is no longer in it. `dsomod wave` then ends with "no record: the scope waits
for a trigger, or was stopped while it did". To keep the long record of one event, use
Single: the scope stops by itself with the record in its memory. Hantek's own software
hangs when a record is read in that state
([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#calls-into-phoenix-pscpic)).

Samples: signed bytes, 25 counts per vertical division. They come in blocks of 2000
bytes that take turns between the channels that are on: CH1, CH2, CH1, CH2, ... With one
channel on, all blocks are that channel.

```text
volts = (sample - offset) / 25 * V/div
```

## Checks done (emulator)

All in the suniv emulator ([emulator.md](emulator.md)) with its test signals: on CH1 a
1 kHz sine of 1.5 V amplitude, on CH2 a 1 kHz square from 0 to 2 V.

| Setting | phoenix's measurement | From the file |
|---|---|---|
| 200 µs/div, 1 V/div, offsets 0 | CH1 Vmax 1.48, Vmin −1.48; CH2 Vmax 2.00, Vmin 0.00 | the same |
| CH1 0.5 V/div offset 0.5 V; CH2 1 V/div offset −1 V | CH1 ±1.50; CH2 0.00 to 2.00 | the same; offsets in the header 25 and −25 |
| CH1 10x probe (5 V/div), CH2 off, 40k points | CH1 ±15.0 | V/div in the header `5.0e+00`, enabled `1000`, 40,000 bytes, all CH1 |
| CH1 + CH2, 40k points | — | 80,000 bytes in 40 blocks; CH1 is continuous across its blocks |
| 200 µs/div | — | rising zero crossings of the sine exactly 1.000 ms apart |
| CH1 + CH2, 40k points, 200 µs/div | — | 12.5 MSa/s in the header, 3.2 ms; the sine at 1000 Hz |
| CH1 + CH2, 40k points, 5 µs/div, position −3.3 µs | — | 500 MSa/s, 80 µs; no break in the sine (largest step between samples 1 count) |
| CH1 + CH2, 400k points, 200 µs/div | — | 125 MSa/s, 3.2 ms, 1000 Hz |
| CH1 + CH2, 4M points, 200 µs/div | — | 4,000,000 samples per channel, 125 MSa/s, 32 ms: 32 periods at 1000 Hz, no break |
| CH1 alone, 8M points, 200 µs/div | — | 8,000,000 samples, 250 MSa/s, 32 ms, 1000 Hz, no break |

The rows from 40k points on were checked with
[`tests/instruments/rec_check.py`](../workspace/custom_fw/tests/instruments/rec_check.py)
(sample rate, length, frequency and breaks from the file alone), and they test the
emulator's own FPGA model: it computes each sample from its time, as described in
[suniv/README.md](../workspace/custom_fw/emu/suniv/README.md). They show that phoenix's
whole path (registers, deep memory, the record) works at every depth; they do not show what
a real FPGA sends.

Speed is not listed: the emulator's numbers say nothing about a real scope
([BENCHMARKS.md](BENCHMARKS.md)).

## Limits and known problems

* When the record has not been read for a while, phoenix first answers `#9000000000` (no
  data yet). In the emulator it took 3 answers, about 1 s. `dsomod wave` asks again for
  up to 10 s.
* In the emulator phoenix stopped once, about 10 s after a Quick Save from the menu; see
  [KNOWN_ISSUES.md](KNOWN_ISSUES.md).
* Whether a new acquisition can replace the record halfway through a fetch, while the scope
  keeps running, has not been checked. In the emulator, records fetched while running
  were continuous. Press Stop first to be sure.
* While phoenix hands over a record, it pauses its acquisition, and its status label
  shows STOP. Its UI waits until each answer is sent (the SCPI hook holds phoenix's event
  lock, as phoenix's USB SCPI thread does).
* An older emulator froze phoenix when a record was read after the memory depth had gone
  400K → 4K → 40K. The cause was the emulator's FPGA model: it did not say when the
  compressed view of a deep record was ready, so phoenix waited for it for ever. With the
  model fixed, the same steps worked three times out of three. Still, do not change the
  memory depth during a read.
* Deep records are slow to read through phoenix. In the emulator 400k points with both
  channels took 44 s and 8M points 4.4 min; on a real scope the time is not known.
  Everything that reads a record (`dsomod wave`, Quick Save, the web Analyzer) waits that
  long, and phoenix does not acquire meanwhile.
* The time column of the CSV counts from the first sample. It is not relative to the
  trigger, because the trigger fields of the header were empty in every test.
* Records of more than 64 MB are refused (2 × 4M points is about 8 MB).

## Credits

The command, the 2000-byte channel blocks and the 25 counts per division come from
phmarek's [hantek-dso2000-quick-fetch](https://github.com/phmarek/hantek-dso2000-quick-fetch)
(GPL-3.0). dsomod's code (`src/dsomod/wave.c`, `workspace/tools/dsomod_wave.py`) is a
separate implementation; no code was taken from it.
