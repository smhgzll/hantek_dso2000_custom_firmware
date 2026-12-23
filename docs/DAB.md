# DAB: the digital radio stations that are on the air

**Utility → Apps → DAB** looks through Band III (174 to 240 MHz) and shows which blocks have digital radio (DAB, DAB+), how strong each one is, and the stations in it: name, bit rate, codec, kind of programme, and the ensemble's own clock.
The antenna goes into CH1 or CH2; no tuner and no other hardware is needed.

**There is no sound.** The names come from the part of the signal that lists the stations, 5 of every 96 ms. The sound needs all of the signal without a gap, and the wire from the FPGA to the processor is too slow for that ([why](#why-there-is-no-sound)).

Status (2026-12-23, not in a release yet):

* **On a PC** the decoder read made-up blocks completely, down to about 5 dB over the noise: with echoes, 8 kHz off, among FM stations, and beside blocks four times as strong ([how it was tested](#how-it-was-tested)).
* **In the emulator** the whole screen ran with made-up blocks on its antenna: found, read, all names right.
* **On a real DSO2D15** with a plain wire at CH1 it works: three scans in a row found the same two blocks, 8 to 9 dB over the noise, and read both completely, 19 stations with names and bit rates. A scan took 38 to 63 s. When DAB closed, the scope's settings were as before. That is one place with strong transmitters; another scope, another place or the other models have not been tried.

## What you need

* **An antenna for Band III** at CH1 or CH2: a wire of about 32 cm (a quarter of the wave), upright, in the middle of the BNC socket or at the tip of a probe that is switched to **1X**, near a window. A rooftop antenna for this band is much better.
* A signal about 5 dB over the noise. Band III lies above the bandwidth of every model (100 or 150 MHz), so the scope hears it more faintly than FM radio.
* phoenix 20250418 with dsomod's hooks (any dsomod package installs them), and a dsomod package with DAB in it (none is released yet).
* **Never connect a transmitter's output**, and no outdoor antenna during a thunderstorm.

## Step by step

1. Connect the antenna to **CH1**.
2. Press **Utility**, then the button next to **Apps**, then the page button under the menu until **DAB** is there. Press the button next to it.
3. `Starting…` stands in the middle of the screen for a moment: the scope's settings are written down, so that they come back when DAB closes.
4. `Setting the input…`: the V/div is chosen, and the picture of the band at the top appears. A DAB block looks like a table: flat on top, 1.5 MHz wide, with steep sides.
5. `Looking for DAB: block 7B, 3 of 38`: a short record of each block, the strongest first. The row under the picture shows what was found ([colours](#the-screen)).
6. `Block 7B: waiting for its list of stations…`, then `Block 7B: collecting the names, 2 more to read`. The stations appear at the right as they come. The blocks with a signal are read one after the other, then the quiet ones are looked at.
7. At the end, in green: `3 ensembles, 16 stations. The list only: …`.
8. Turn **V0** to another block, or the **trigger level** knob to the next one with a signal; turn **time/div** (the horizontal scale) to scroll through a long list.
9. Press **F5** (Close), or the **Menu** key when no list is open. `Closing…`, and the oscilloscope comes back as you left it.

**To aim the antenna:** choose the block with V0 and set **Stay Here** to **On**. That block alone is then looked at and read again and again, and **Signal** follows the antenna.

## The screen

* **At the top** the message, and Band III as the scope hears it. Under it a mark for each of the 38 blocks: an empty box is not looked at yet, a dash has no DAB, a dark box has DAB that is too weak, a bright box in the accent colour waits to be read, a dark green one is being read, a bright green one is complete. The line under a box is the block that is looked at now, the frame the one that is shown below.
* **Bottom left** the chosen block: its middle frequency, **Signal** (over the noise and all that falls onto it), **Off by** (the transmitter's frequency against the scope's clock), **Lists read** (of how many records), and the turns of the carriers from symbol to symbol: four separate heaps are a good signal, one cloud is none.
* **Bottom right** its stations. In the first line the ensemble's name and its clock, in the second how many stations, their bit rates together, how full the block is, and the ensemble's identifier. A name that has not come yet shows as the station's identifier with `…`. `data` is a service without sound.

| Key | What it does |
|---|---|
| **F1** Scan Again | everything from the start |
| **F2** Stay Here | `On`: only the chosen block, again and again |
| **F3** Input | `CH1` or `CH2`; the other channel is switched off |
| **F4** Range | `Auto`, or a V/div from 2 mV to 10 V |
| **F5** Close | back to the oscilloscope |
| **V0** | the next or the previous block; while a list is open: the next or the one before in it |
| **trigger level** knob | the next or the previous block with a signal |
| **time/div** knob | scrolls the stations |
| **CH1**, **CH2** | the input |
| **Menu** | closes an open list; otherwise closes DAB |

A mouse works as on the other screens of dsomod ([mouse](guides/mouse.md)): a click on a block chooses it, the wheel over the stations scrolls them.
The settings stay in `/etc/dsomod/dab.conf`; the stations that were found are forgotten when the screen closes.

## The web page

The tab **DAB** opens and closes the screen, shows the blocks as bars (a click chooses one) and the stations of all of them as tables, with the protection level and the language as well. **.csv** saves the tables. The web API is in [WEB_API.md](WEB_API.md#dab-apidab).

## Messages

| Message | What it means, what to do |
|---|---|
| `Setting the input…` | the V/div is chosen: a few records |
| `Looking for DAB: block 9D, 20 of 38` | a record of 5 ms of each block, a second one where something faint is heard |
| `Block 7B: waiting for its list of stations…` | the list is on the air 5 of every 96 ms, and a record at 250 MSa/s lasts 32 ms: about one in four has it |
| `Block 7B: collecting the names, 2 more to read`, `Block 7B: collecting the names` | the names take turns in the list. Once the first one was read the scope knows when the next ones come |
| `Block 7B: DAB is there, 3.1 dB; its list needs about 5. Move the antenna` | with **Stay Here** on: the block is heard, but too faintly |
| `Block 7B: nothing heard yet. Move the antenna, Signal shows what helps` | the same, nothing found in this block so far |
| `3 ensembles, 16 stations. The list only: the sound needs more than the scope can read` | done |
| `DAB is there, but too weak: a better antenna, or another place for it` | blocks were found, none strong enough. **Stay Here** helps to find a better place |
| `No DAB found. Is the antenna at CH1? …` | nothing in any block |
| `The input is too strong: choose a larger Range or a shorter antenna` | the converter is at its ends, mostly because of a near FM transmitter |
| `The signal became stronger: once more from the start` | the same, later on, with Range on Auto |
| `DAB: another screen is still closing` | a second after another app: open DAB again |
| `DAB: the scope does not answer`, `DAB: the scope stopped answering` | phoenix did not take the settings; open it again |
| `DAB needs phoenix 20250418 with dsomod's hooks` | another version of the scope's program, or the safe mode |
| `DAB stopped with an error; the settings are back` | the program ended by itself; please report it |

## Files and commands

```sh
dsomod dab on                    # opens the screen, as the menu does
dsomod dab status                # JSON: every block, every station
dsomod dab set block 7B         # or next, prev
dsomod dab set stay on           # off
dsomod dab set input ch2
dsomod dab set range auto        # "20 mV" ...
dsomod dab set scan 1
dsomod dab off
```

With an empty file `/tmp/dsomod-dab.debug` there before it opens, it writes what it does into `/tmp/dsomod-dab.log`.

## How it works

1. **The band.** Four records of 16 µs at 1 GSa/s give the spectrum from 0 to 500 MHz: the picture, and what the [choice of the rate](#which-rate) needs.
2. **Is it DAB?** Every symbol of 1.246 ms begins with its own last 246 µs. So the record is compared with itself 1 ms later, over the place in a symbol. How alike the two are there, less how alike they are elsewhere (a carrier is alike everywhere), is a measure of the signal over the noise. 5 ms are enough.
3. **The list.** A record goes through the reader inside phoenix ([pdeep.c](../workspace/custom_fw/src/dsomod/pdeep.c)), which mixes the block down while the samples come out of the FPGA's memory; 2.5 million pairs a second are left. [dab.c](../workspace/custom_fw/src/dsomod/dab.c) finds the 1.3 ms of silence at the start of a frame, the frequency, the reference symbol and the echoes, takes four Fourier transforms, and turns 9,216 bits with a Viterbi decoder into twelve blocks of 32 bytes, each with a checksum. Only blocks with a right checksum count.
   All of it is done in integers: the processor has no floating point unit.
4. **Only what is needed.** After the first list the scope knows when the next ones come, exactly 96 ms apart. A record that does not have one is not read at all, and of the others only 9.3 ms (`dreq.per_us` in [spec_shm.h](../workspace/custom_fw/src/dsomod/spec_shm.h)). On the real scope the forecast was right to 6 µs.
   Before the first list it remembers which milliseconds of the 96 it has seen without one, and reads only records that show others. Without that it can wait long: on the real scope the records once followed each other every 14 frames, and 17 in a row had the same gap.
5. A block is done when every station has its name and its bit rate and six lists in a row brought nothing new. After four lists that were there but could not be read, or 25 records without one, it counts as too weak. What counts is the rate at which it was heard best, not the last one that was tried.
6. **Too weak, or nothing?** The filter's edge lets a little of a strong block into its neighbours, and a harmonic of an FM station is alike here and there for a millisecond. So something faint only counts as DAB when two records show it, both halves of each record agree, and no block beside it is much stronger. One harmonic still passed for a weak block in one of the three scans on the real scope.

### Which rate

Nothing in the scope keeps the rest of the spectrum away from the converter. At 250 MSa/s all of Band III lands between 10 and 76 MHz, once, with nothing but noise on top of it. At a lower rate a record of 8 million samples lasts longer, up to the point where every record has a list, but the FM stations and the other blocks fall onto the one that is wanted. For every block the scope weighs the sixteen rates 250 MSa/s ÷ 1 to 16: how much signal is left over the rest, from the spectrum of step 1 and then from what was measured, against how many lists a second it gives.

### Why there is no sound

A block carries its sound in 72 of 76 symbols of each frame, spread over 16 frames of 24 ms and protected across them; DAB+ then puts five of those together. One station is a small part of that, at 96 kbit/s one and a half of the 18 symbols of every 24 ms, but that part has to come every 24 ms, for half a second before the first sound and for as long as it plays.

The scope can do one of two things. It can record at 250 MSa/s, where a block stands alone: then 32 ms are followed by a pause of several hundred milliseconds. Or it can stream without a pause, as fast as the wire from the FPGA goes, about 12 million samples a second. At 12 MSa/s or less, 250 MHz fold into 6 MHz: the whole FM band, all other blocks and 20 times the noise lie on top of the 1.5 MHz of the block. With a filter for one block in front of the socket this would be different; that is other hardware, and has not been tried.

## How it was tested

* `make test-dab` on a PC: [dabgen.h](../workspace/custom_fw/tests/dab/dabgen.h) makes blocks as a transmitter does, with a real list and noise for the sound. They are decoded over noise from 40 to 0 dB, 8 kHz off, with echoes of 18 and 90 µs, turned round, at 2 to 5 million pairs a second, and through a model of the scope's converter: 8 bits, 250 or 50 MSa/s, four FM stations ten times as strong, neighbours on both sides. All lists came out right down to 5 dB, none at 0 dB. Noise and a single carrier are not taken for DAB. The names, bit rates, protection, kinds, languages and the time are compared with what was sent.
* The same command takes in 1.2 million blocks of nonsense with right checksums, with a guarded page behind the memory they lie in: a list comes out of the air, so it must not be able to break anything. It also draws the screens in every theme.
* In the emulator: `air` kind `dab` ([README](../workspace/custom_fw/emu/suniv/README.md)).

The standard is EN 300 401 (transmission mode I, the only one in use). The station's slideshow, text and traffic services are not decoded.
