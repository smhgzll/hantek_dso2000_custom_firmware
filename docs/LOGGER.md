# Measurement logger

The logger writes the measurements on the scope's screen to a CSV file on the USB stick,
one row every 1 to 60 seconds, while phoenix runs.

Status: **tested in the suniv emulator with phoenix 20250418, not yet on a real scope.**
Code: [`logger.c`](../workspace/custom_fw/src/dsomod/logger.c), with the measurement list
from [`pscpi.c`](../workspace/custom_fw/src/dsomod/pscpi.c) (`#MEAS`).

## Use

1. Put a USB stick in the front port.
2. Tick the measurements in **Measure → Type**, as for the screen.
3. **Measure → Logger** (page 2): `On`. The message says how often a row is written. At the
   top right of the wave area, `LOG dsomod_log_001.csv: 12 rows, every 1 s` shows the file
   and its rows (with a display theme, on a rounded card in its colours:
   [OWN_SCREENS.md](OWN_SCREENS.md#the-overlays-panels)).
4. **Measure → Logger**: `Off`. The message gives the rows and the file.

**Measure → Log Every** sets the time between rows: 1, 2, 5, 10, 30 or 60 s. A change
applies from the next row, also while the logger runs. The setting is kept in
`/etc/dsomod/logger.conf`. After a reboot the logger is off.

The first press on `Logger` (Off, On) only selects it, the next press changes it. `Log Every`
opens a list: turn V0, push it to take a value.

The web page has a Logger tab too: the same measurements logged in the browser, with a
chart and a CSV download ([WEB_ANALYZER.md](WEB_ANALYZER.md#the-logger-tab)). Both can run
at the same time.

## The file

Files are named `dsomod_log_001.csv`, `dsomod_log_002.csv` and so on, at the top of the
stick; the logger takes the first free number. A file looks like this:

```text
time,seconds,CH1 PKPk (V),CH1 Freq (Hz),CH1 +Duty (%)
2026-12-07 22:24:19,49.000,0.04,0,0
2026-12-07 22:24:21,51.000,0.28,0,0
```

* `time` is the scope's local time; `seconds` counts from when the logger was turned on.
* There is one column per measurement on the screen, in the order of Measure → Type.
  The names are phoenix's own (PKPk, Freq, +Width, FRR ...), with the channel.
* Values are in V, s, Hz or %. That is the unit phoenix's SCPI query
  `:MEASure:CHANnel<n>:ITEM?` answers in, and the values are the same ones it answers.
  For a frequency it cannot measure, phoenix shows `*****` on the screen but answers `0`;
  the file has `0` there too. An empty cell means no value at all.
* Lines end in CR LF, for spreadsheet programs.

If the measurements on the screen change while the logger runs, it goes on in a new file
with a new header. So each file has one set of columns. phoenix's own SCPI query `ITEM?`
also adds the item it is asked for to the screen, so asking for one over SCPI starts a new
file too.

## When rows are written

* **While the scope runs** (RUN, AUTO or NORMAL trigger): one row per interval, from the
  latest frame. If no frame comes (NORMAL trigger with nothing to trigger on), there is no
  row; the overlay says `no new frame`.
* **When it stops** (STOP, or a SINGLE capture is done): one more row, with the values of
  the last frame. Then no rows until it runs again, and the overlay says `scope stopped`.
  phoenix measures a stopped record again and again; without this rule the file would fill
  with copies of the same row.
* **While phoenix is stopped** (the dsomod menu or the logic analyzer screen is open): no
  rows. The logger waits and goes on when phoenix is back.

## Pulling the stick

Turn the logger off before you pull the stick. Rows reach the stick at least every 10 s
(`fsync`), so a stick pulled while the logger runs loses at most the last 10 s.

While a file on the stick is open, Linux cannot unmount it, and phoenix's own unmount after
the stick is pulled fails. The logger therefore checks every interval that the stick's
block device still exists (`/sys/class/block/sda1`). When it is gone, the logger closes the
file and stops with the message `Logger stopped: USB stick removed`. phoenix's next unmount
attempt then works. The check runs every second, whatever the interval. This was tested
in the emulator with `sunivctl.py usb-unplug`, with rows every 60 s: the logger stopped
within 2 s and the stick was unmounted.

## Test

In the suniv emulator started with `USB=1` ([emulator.md](emulator.md)), with dsomod
installed:

```bash
cd workspace/custom_fw/emu
podman exec dsomod-suniv python3 suniv/tests/logger_usb.py
```

It adds CH1 Vpp to the screen over SCPI and logs a row every second: a new
`dsomod_log_NNN.csv` on the stick, whose header names the measurement and whose rows have
every column, a second apart. Turned off, the file holds the rows the logger counted. CH2
Vpp added while it runs gives a new file with both columns. With rows every 60 s it pulls
the stick: the logger stops with "USB stick removed", the stick is unmounted, and it is
mounted again when put back. It removes its files and puts Log Every back; CH1 and CH2 Vpp
stay on the screen. Last run (2026-12-10, the current emulator image): 14 of 14 checks,
the stop 2 s after the pull. The emulator's USB stick is not a real one; on a scope, try
a pull by hand before relying on it.

## Console

```text
dsomod logger start      start in the background (what Logger On does)
dsomod logger stop
dsomod logger status     on/off, interval, file, rows, why it last stopped
dsomod logger every N    seconds between rows: 1 2 5 10 30 60
dsomod logger run        in the foreground: the rows are also printed
```

`/tmp/dsomod-logger.state` (`RUNNING`, `PID`, `FILE`, `ROWS`, `EVERY`, `ERROR`) is what the
Logger item shows. `/tmp/dsomod-logger.lock` keeps a second logger from starting.

## How it works

Each interval the logger asks phoenix two things through `nograb.so`'s SCPI socket:

1. `:RUNning?`: `ON` or `OFF`, for the rules above.
2. `#MEAS`: all automatic measurements of one frame at once, as for the web page's
   Measure panel ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#calls-into-phoenix-pscpic)). Its
   answer now ends with the list of measurements on the screen. phoenix keeps that list
   at `0x98ce90 + 0x40` (a count) and `+ 0x44` (`{channel, item}` pairs). The function
   `0x54228`, which Measure → Type calls, adds an entry there or removes it. The list's
   addresses are checked with the other `#MEAS` addresses. An older `nograb.so` answers
   without the list; the logger then writes nothing.

`#MEAS` sets a flag that has phoenix's acquisition thread hand over a copy of each frame's
measurements while it is asked at least every 4 s. The web page's Measure panel does the
same. That costs a little time per frame while the logger runs.

## Statistics

phoenix has its own statistics: **Measure → Statistics** `ON` shows Cur, Avg, Max, Min
and Rmse of the first measurement in the list. (In the emulator, turning it on also turned
All Measure off.) dsomod does not add a second statistics display; since 0.12.2 phoenix's
shows as many digits as the values' spread holds
([MEASUREMENTS.md](MEASUREMENTS.md#statistics-the-digits-the-values-hold)). The logger's file
holds every value, to compute statistics of any measurement on a PC.
