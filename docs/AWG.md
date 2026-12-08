# Arbitrary waveforms (ARB1–ARB4)

The signal generator of the D models has four slots for arbitrary waveforms, ARB1 to
ARB4 (Wave Gen → Wave). phoenix plays them, but has no way to make one on the scope. A
slot can only be filled from a PC over USB (`:DDS:ARB:DAC16:BIN`), or from a file with
Wave Gen → Recall. dsomod fills a slot from the scope itself:

* one of 12 built-in shapes;
* one period of CH1;
* a CSV file on the USB stick;
* from a console, also a formula.

Status: **tested in the suniv emulator with phoenix 20250418. Not yet tested on a real
scope.** D models only (DSO2D10, DSO2D15); the C models have no generator.

Code: [`arb.c`](../workspace/custom_fw/src/dsomod/arb.c). The SCPI command that fills a
slot goes through nograb.so, which checks it first
([`pscpi.c`](../workspace/custom_fw/src/dsomod/pscpi.c), see
[PHOENIX_HOOKS.md](PHOENIX_HOOKS.md)). The menu items are in
[`60-dsomod.menu`](../workspace/custom_fw/mods/60-dsomod/rootfs/usr/share/dsomod/menu.d/60-dsomod.menu).

## Use

The items are on page 3 of the Wave Gen menu:

| Item | What it does |
|---|---|
| `Arb Slot` | ARB1 … ARB4: the slot the next three items write. It only chooses; the message says what the slot holds now (`ARB2: Gauss`, `no file (never written)`, `not written by dsomod (phoenix Recall or USB)`) |
| `Arb Shape` | `-` or one of the shapes below, into the slot. The shape is written 1.2 s after the last press, so stepping through the list writes only the shape it stops on. `-` leaves the slot as it is |
| `CH1 to Arb` | one period of CH1 into the slot. The generator's frequency, amplitude and offset are set to match CH1 |
| `USB to Arb` | `/mnt/udisk/arbN.csv` (N = the Arb Slot) into the slot |
| `Bode Range` | the Bode plot's range ([BODE.md](BODE.md)) |

Writing a slot sets Wave to that slot, so the generator plays the new waveform at once, at
Wave Gen's frequency, amplitude and offset. A message gives the result, for example
`ARB2: Gauss`, with `(output off)` when the generator's output is off. A preview of the
slot is shown at the top of the wave area for 10 s.

As with every dsomod choice item, the first press on `Arb Slot` or `Arb Shape` only
selects it. The next press changes it.

The slot is kept: phoenix saves it to its own file and loads it when it starts. After a
slot is changed with Recall or from a PC, `Arb Slot` says `not written by dsomod`, and
`Arb Shape` shows `-` for it.

## Shapes

Each shape is one period of the generator. It is scaled so that its lowest point is at
−Amp/2 and its highest at +Amp/2 (Wave Gen's amplitude, peak to peak, around the
offset).

| Shape | What it is |
|---|---|
| `Sinc` | sin(πu)/(πu), u = 16 (x − 0.5): the main lobe in the middle and 7 side lobes each side |
| `Gauss` | a Gaussian pulse, σ = 0.1 period |
| `Lorentz` | a Lorentzian pulse, half width 0.05 period |
| `Exp Fall` | exp(−x / 0.2), x = 0 … 1: a jump up at the start of each period, then a fall |
| `Half Rect` | a half-wave rectified sine |
| `Full Rect` | a full-wave rectified sine, one hump per period |
| `Trapezoid` | rise 10 %, high 40 %, fall 10 %, low 40 % |
| `Stairs` | 8 steps up |
| `Damped` | 10 cycles of a sine falling as exp(−5x) |
| `Cardiac` | an ECG-like beat: P, Q, R, S and T waves as Gaussian bumps |
| `AM` | 10 cycles of a sine, 50 % amplitude modulated |
| `Sine+H3` | a sine with 10 % third harmonic (H3 at −20 dBc); a test signal for Math → Harmonics |

Shapes that are not symmetric are scaled the same way. The flat part of `Gauss` is
therefore at −Amp/2, not at 0 V. Use Wave Gen's offset to move it, or write the slot from a
console with `-r` (see below).

Wave Gen's frequency is the frequency of the whole period. `Damped` and `AM` hold 10
cycles each, so at 1 kHz their sine is at 10 kHz.

## CSV files

`USB to Arb` and `dsomod arb write N -f FILE` read one period from a text file:

* one value per line. The last number on a line is used, so a `time,value` file from a
  spreadsheet or from Quick Save works. A line without a number (a header) is skipped;
* a `.` as the decimal point, and `,` `;` tab or space between the columns;
* 2 to 1 000 000 values, any range. They are scaled like the shapes (the lowest value to
  −Amp/2, the highest to +Amp/2);
* resampled to the slot's 4096 samples: a straight line between the values when there
  are fewer, the average of each stretch when there are more.

```text
index;value
0;0
1;1
2;0.5
3;1
4;0
5;-1
```

## CH1 to Arb

`CH1 to Arb` takes one period of CH1 from the record (as Quick Fetch reads it,
[QUICK_FETCH.md](QUICK_FETCH.md)):

* The period runs from one rising crossing of the middle level, (max + min) / 2, to the
  next. The length comes from all the crossings in the record. A pulse crosses the
  middle level once per period, as a sine does.
* The record needs at least 2 periods and at least 40 samples per period, a signal
  0.64 div tall or more, and no clipping.
* The samples between the record's points are interpolated linearly. The record has
  8 bits, so the slot gets the record's steps and noise too.
* The generator's frequency is set to the measured frequency, its amplitude to the
  period's peak-to-peak and its offset to its middle (`:DDS:FREQ`, `:DDS:AMP`,
  `:DDS:OFFSet`). phoenix keeps them within its own limits. The message shows what
  phoenix set, for example `ARB2: CH1, 1 period, 1 kHz 1.52 Vpp offset 0 mV`.

Only 4K memory has been tested.

## Console

```text
dsomod arb status                 what each slot holds, and the last menu request
dsomod arb shapes                 the shapes
dsomod arb write N SHAPE          a shape into ARBn
dsomod arb write N -e 'EXPR'      a formula of x (0 … 1 is one period)
dsomod arb write N -f FILE        a CSV file
dsomod arb capture N [-c 1|2] [-p PERIODS]
                                  PERIODS periods (default 1) of CH1 or CH2
dsomod arb export N FILE.csv      the slot, one value per line, -1 … 1
dsomod arb export N FILE.arb      the slot as phoenix's file (for Recall)
dsomod arb show [N]               the preview for 10 s
options: -r  (write) the values -1 … 1 are used as they are, not scaled; values outside
             are cut, and the count is printed
         -q  no preview
```

A formula can use `x`, `pi`, `e`, numbers (`1e-3`), `+ - * / % ^`, the comparisons
`< <= > >= == !=` (1 or 0), and these functions:

* `sin cos tan asin acos atan sinh cosh tanh exp log ln log10 sqrt abs sgn floor ceil
  round frac`;
* `sinc(u)` = sin(πu)/(πu), `gauss(u)` = exp(−u²/2), `rect(u)` = 1 for |u| < 0.5,
  `tri(u)` = max(0, 1 − |u|), `saw(u)` = 2 frac(u) − 1, `sq(u)` = ±1 (+1 in the first
  half of each unit);
* `min max pow atan2` (two arguments) and `rnd()`, −1 … 1, the same sequence each time.

```sh
dsomod arb write 1 -e 'sin(2*pi*x)^3'
dsomod arb write 2 -e '(x<0.25)*2-1'                  # a 25 % pulse
dsomod arb write 3 -e 'sin(2*pi*x) + 0.3*rnd()'       # a noisy sine
dsomod arb write 4 -e '0.5*sin(2*pi*x)' -r            # half the amplitude, not scaled
```

A console write takes the same lock as the menu's job. While the job is writing it says
`the menu's job is writing a slot; try again`.

## How it works

**phoenix's slots.** A slot holds 4096 samples, unsigned 0 … 4095, with 2048 = 0 V.
1 … 4095 is −Amp/2 … +Amp/2. phoenix keeps each slot in `/dso/app/home/wave/N.arb` (on the
scope `/dso/app/home` is a link to `/data`): `arb\0`, a 32-bit 0x1100, then the 4096
samples as 16-bit little endian, 8200 bytes. Before it loads a slot into the generator,
phoenix turns each sample into the generator's 12-bit two's complement code, (u + 2048)
mod 4096 (at 0x77cc8). Its own Sine, Square and Ramp tables are two's complement too;
that is what the emulator's memory showed. A signed sample (−2047 … 2047) would come out
with the halves of the wave swapped.

**Writing.** phoenix's only way to fill a slot is `:DDS:ARB:DAC16:BIN #48192<8192 bytes>`.
It fills the slot of the current Wave type, saves the file and loads the generator.
dsomod does this:

1. It refuses while a Bode sweep is running (the sweep owns the generator).
2. It asks nograb.so `#CAPS`. A nograb.so without the block guard (below) does not
   answer `arb`, and nothing is sent.
3. It sets Wave to the slot (`:DDS:TYPE ARBn`) and waits 1.5 s. phoenix loads the new
   Wave into the generator after the command has returned. In the emulator, a block sent
   during that load mixed the two loads, 2 times out of 3, and the generator played
   neither. With the wait it was right every time (7 of 7).
4. It sends the 8192 bytes in one block.
5. It reads phoenix's file back and checks that it holds the samples sent.
6. It records the shape, a CRC of the samples and their source in
   `/etc/dsomod/arb.conf`.

**The menu items** must not use SCPI
([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#what-the-command-must-do)). They
write a request to `/tmp/dsomod-arb.req` and start the background job (`dsomod arb job`).
The job writes the slot and tells the result in a toast. A shape request waits until the
item has rested for 1.2 s. A newer request replaces an older one that has not run yet.

**The guard in nograb.so.** phoenix's DAC16 handler copies the block into a buffer of 8192
bytes without checking its length. A longer block would overwrite phoenix's memory. Before
nograb.so passes a command line to phoenix, it searches the whole line for `DAC16:BIN`
(any case). It refuses the line (no answer, nothing runs) when the block after it is
longer than 8192 bytes, when the text is there twice, when no well-formed `#<d><len>`
block follows it, or when phoenix's handler is not the expected one. It also sets the
buffer's fill level back to 0 when the block would not fit after what an earlier,
unfinished command left. phoenix's own USB path from a PC has no such check; that is
phoenix's own behaviour. Details: [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md).

Files:

| Path | What |
|---|---|
| `/dso/app/home/wave/N.arb` | phoenix's slot files (phoenix writes them) |
| `/etc/dsomod/arb.conf` | `SLOT`, `SHAPE` (what the items show); `SHAPEn`, `CRCn`, `SRCn` for each slot dsomod wrote |
| `/tmp/dsomod-arb.req` | the menu's request: `SEQ`, `T` (when it may run), `SLOT`, `SRC` |
| `/tmp/dsomod-arb.state` | the job: `DONE` (the last request), `PID`, `LAST` (its message) |
| `/tmp/dsomod-arb.lock` | one writer at a time |

## Messages

| Message | Cause, what to do |
|---|---|
| `ARBn: a Bode sweep is using the generator` | wait for the sweep to end, or turn Bode Plot off |
| `ARBn: this nograb.so cannot send waveforms (update dsomod)` | nograb.so is older than `dsomod`, or phoenix's DAC16 handler is not the expected one |
| `ARBn: no answer from the generator (:DDS:TYPE?)` | phoenix's SCPI does not answer |
| `ARBn: phoenix did not switch Wave to ARBn` | `:DDS:TYPE` did not take |
| `ARBn: phoenix did not save the slot (/dso/app/home/wave)` | the block was sent, but the file does not hold it |
| `ARBn: no arbN.csv on the USB stick`, `Arb: no USB stick` | `USB to Arb` without the file |
| `ARBn: … fewer than 2 values`, `the wave is flat (all values …)` | the file or formula gives no waveform |
| `ARBn: CH1 is off`, `CH1 under 0.64 div`, `CH1 is clipped`, `no periodic signal on CH1`, `N samples per period: use a faster time base`, `fewer than N periods after a rising edge: slower time base` | `CH1 to Arb` cannot take a period from the record |
| `Arb: phoenix's SCPI hook is not running` | phoenix is not running with dsomod's nograb.so |

## Limits

* **Not tested on a real scope.** The emulator's generator plays the table exactly
  (no DAC, no output filter, no offset). How a real D model's output follows sharp edges
  (`Exp Fall`, `Stairs`, `Trapezoid`) is not known.
* The slot is one period of 4096 samples. At high frequencies the generator steps
  through it faster than its DAC can follow.
* Writing a slot sets Wave to that slot, so the output changes at once. When Wave is set
  to a slot that has never been filled, phoenix shows "Please download data from the host
  computer or get data from the U disk" until the block arrives.
* The `Arb Slot` item shows its own choice. It does not follow Wave Gen → Wave.
* Only the latest menu request waits. Choosing a shape, then another slot and a shape
  within 1.2 s, writes only the second.
* A block whose data happen to hold the text `DAC16:BIN` is refused by the guard. This
  needs samples that spell it out in ASCII.
* Recall in phoenix loads `.arb` files. `dsomod arb export N FILE.arb` writes them, but
  phoenix's Recall of such a file has not been tested.
* A web editor is planned for phase 6 ([ROADMAP.md](ROADMAP.md)).

## Tested in the emulator

2026-12-08, suniv emulator (`DUT_FC=1000`), phoenix 20250418, 4K memory. The emulator's FPGA
model now plays the generator's table on CH1, and on CH2 through the RC
([emulator.md](emulator.md)).

* **Format.** phoenix's memory showed its own Sine, Square and Ramp tables as 12-bit two's
  complement, and a slot loaded through the conversion at 0x77cc8. A slot written by
  dsomod reached the generator as written: `Gauss` with a mean of −0.4987 (the expected
  value), `Cardiac` −0.6664, `Trapezoid` 0.0000.
* **`Sine+H3` in ARB2**, 1 kHz, 1.52 Vpp: Math → Harmonics (`dsomod harmonics run`) gave
  H3 at −20.3 dBc on CH1 (theory −20.0) and −26.7 dBc on CH2 after the RC (theory
  −27.0). CH1 was 0.597 Vrms, as expected.
* **Round trip.** ARB1 held `Cardiac`. `dsomod arb capture 2` took one period of CH1 into
  ARB2; the two slots correlated 0.9990, with an rms difference of 0.9 % of full scale.
  `CH1 to Arb` from the menu, on a 1 kHz sine, set 1 kHz, 1.52 Vpp, 0 mV and wrote a clean
  sine (harmonics −51 to −56 dBc, the 8-bit record's).
* **Menu.** `Arb Slot` ARB2: the message `ARB2: Gauss`, and `Arb Shape` changed to
  `Gauss` with it. Three quick presses on `Arb Shape` (Lorentz, Exp Fall, Half Rect)
  wrote only Half Rect, 1.2 s after the last press. `CH1 to Arb` and `USB to Arb` (a
  6-line `arb2.csv`) wrote the slot, with a toast and the preview. `USB to Arb` without
  the file: `ARB1: no arb1.csv on the USB stick`.
* **Writes into slots that had never been filled**, after a type switch: right in 7 of 7
  with the 1.5 s wait. Before the wait was added, 2 of 3 had reached the generator mixed.
* **Persistence.** After `dsomod phoenix-restart`, phoenix loaded the slots from their
  files (the generator played ARB2's `Gauss` at start).
* **Guard** (phoenix's fill level read from its memory after each command): 4000 bytes,
  then 6000 more (the level was set back to 0 first: 6000, no overflow); a 10000-byte
  block, the same after `:DDS:TYPE?;`, `#0`, and the command twice in one line were all
  refused, and the level did not change; lower case with a tab before the block was
  taken. phoenix kept running.
* Errors: the formula's (`')' expected`, `unknown function`), a flat formula, a file with
  no numbers, a missing file, CH2 off for a capture, a wrong slot or shape.
* `make test-native` passed.
