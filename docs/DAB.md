# DAB: digital radio, the list of stations and their sound

**Utility → Apps → DAB** looks through Band III (174 to 240 MHz) and shows which blocks have digital radio (DAB, DAB+), how strong each one is, and the stations in it: name, bit rate, codec, kind of programme, and the ensemble's own clock.
The antenna goes into CH1 or CH2; no tuner and no other hardware is needed.

**The sound comes out of the web page.** The scope receives one station, puts its errors right and sends the packets on; the browser of a computer or phone in the same network decodes and plays them. While a station plays the scope's screen is black with only the station's name on it, because its display disturbs the reception ([why](#while-a-station-plays-only-its-name)); a key brings the picture back. Only DAB+ stations play, not the old DAB ones (MP2). There is no sound at GEN OUT: the scope's processor has nothing left to decode it with.

Status (2026-12-23, not in a release yet):

* **On a PC** the decoder read made-up blocks completely, down to about 5 dB over the noise: with echoes, 8 kHz off, among FM stations, and beside blocks four times as strong ([how it was tested](#how-it-was-tested)).
* **In the emulator** the whole screen ran with made-up blocks on its antenna: found, read, all names right.
* **On a real DSO2D15** with a plain wire at CH1 it works: three scans in a row found the same two blocks, 8 to 9 dB over the noise, and read both completely, 19 stations with names and bit rates. A scan took 38 to 63 s. When DAB closed, the scope's settings were as before. That is one place with strong transmitters; another scope, another place or the other models have not been tried.
* **The sound** played in a browser from the same scope and wire, at about 8.4 dB: stations of 24, 48 and 96 kbit/s, all HE-AAC v2, with the first sound 4 to 5 s after **▶**. In five minutes of a 96 kbit/s station 18 of 7416 packets were missing (0.2 %) and the sound never ran dry; 40 s of the smaller ones came complete. All of that was **one** of the two blocks. The other one, just as strong in the scan, cannot be played there: at the lower rate the sound needs, noise from elsewhere in the spectrum falls onto it ([why](#which-stations-can-be-played)).

## What you need

* **An antenna for Band III** at CH1 or CH2: a wire of about 32 cm (a quarter of the wave), upright, in the middle of the BNC socket or at the tip of a probe that is switched to **1X**, near a window. A rooftop antenna for this band is much better.
* A signal about 5 dB over the noise. Band III lies above the bandwidth of every model (100 or 150 MHz), so the scope hears it more faintly than FM radio.
* For the sound about 8 dB instead (measured: at 5 dB nothing plays, at 8.3 dB nearly every packet comes right), the scope in the network ([how](../README.md#network-and-web-page)), and a browser with WebAssembly: every current one.
* phoenix 20250418 with dsomod's hooks (any dsomod package installs them), and a dsomod package with DAB in it (none is released yet).
* **Never connect a transmitter's output**, and no outdoor antenna during a thunderstorm.

## Step by step

1. Connect the antenna to **CH1**.
2. Press **Utility**, then the button next to **Apps**, then the page button under the menu until **DAB** is there. Press the button next to it.
3. `Starting…` stands in the middle of the screen for a moment: the scope's settings are written down, so that they come back when DAB closes.
4. `Setting the input…`: the V/div is chosen, and the picture of the band at the top appears. A DAB block looks like a table: flat on top, 1.5 MHz wide, with steep sides.
5. `Looking for DAB: block 7B, 3 of 38`: a short record of each block, the strongest first. The row under the picture shows what was found ([colours](#the-screen)).
6. `Block 7B: waiting for its list of stations…`, then `Block 7B: collecting the names, 2 more to read`. The stations appear at the right as they come. The blocks with a signal are read one after the other, then the quiet ones are looked at.
7. At the end, in green: `3 ensembles, 16 stations. T/DIV chooses one, F1 plays it on the web page`.
8. Turn **V0** to another block, or the **trigger level** knob to the next one with a signal; turn **time/div** (the horizontal scale) to choose a station.
9. To hear a station, follow [the next part](#listen-to-a-station).
10. Press **F5** (Close), or the **Menu** key when no list is open. `Closing…`, and the oscilloscope comes back as you left it.

### Listen to a station

1. Open the scope's web page on a computer or a phone (`http://` and the scope's address, [how to find it](../README.md#network-and-web-page)), enter the name `admin` and your password, and choose the tab **DAB**.
2. If DAB is not open yet, press **Open DAB on the scope** there and wait until stations stand in the tables. That takes about a minute; the block with your station can be chosen with a click on its bar.
3. Press **▶** before the station's name. On the scope's screen only the station's name stays. After about 5 seconds the sound begins; until then `looking for it…` stands beside the name.
4. While it plays the page shows `96 kbit/s · stereo · 100 % right · 8.4 dB`: how many of the packets come right, and the signal. The slider is the volume.
5. Another **▶** changes the station, **■** stops it. The scope's picture comes back then.
6. To hear and see what the display does to the reception: **Scope shows: name** in the same line changes to `everything` and back, and **Display: on** at the top of the page switches the display off and on ([DISPLAY_OFF.md](DISPLAY_OFF.md)). Watch the dB for some seconds after each change.

At the scope: choose the station with **time/div** and press **F1** (Play), then open the page's DAB tab and press **▶** there. A browser makes no sound before somebody has clicked into the page.
If it breaks up, the signal is too weak or something disturbs it: move the antenna away from the scope, its WiFi adapter and its screen, and look at `% right`. Up to three pages can listen at once; one disturbs the reception least ([why](#one-connection-between-the-records)).
When no page has listened for five minutes the station stops by itself, and the picture comes back.

**To aim the antenna:** choose the block with V0 and set **Stay Here** to **On**. That block alone is then looked at and read again and again, and **Signal** follows the antenna.

## The screen

* **At the top** the message, and Band III as the scope hears it. Under it a mark for each of the 38 blocks: an empty box is not looked at yet, a dash has no DAB, a dark box has DAB that is too weak, a bright box in the accent colour waits to be read, a dark green one is being read, a bright green one is complete. The line under a box is the block that is looked at now, the frame the one that is shown below.
* **Bottom left** the chosen block: its middle frequency, **Signal** (over the noise and all that falls onto it), **Off by** (the transmitter's frequency against the scope's clock), **Lists read** (of how many records), and the turns of the carriers from symbol to symbol: four separate heaps are a good signal, one cloud is none.
* **Bottom right** its stations. In the first line the ensemble's name and its clock, in the second how many stations, their bit rates together, how full the block is, and the ensemble's identifier. A name that has not come yet shows as the station's identifier with `…`. `data` is a service without sound.

| Key | What it does |
|---|---|
| **F1** Play, Stop | the chosen station plays on the web page; 2.5 s later only its name stays on the screen. Any key brings the picture back for 12 s, and does nothing else then |
| **F2** Scan Again | everything from the start |
| **F3** Stay Here | `On`: only the chosen block, again and again |
| **F4** Display Off | the display goes dark until the next key ([DISPLAY_OFF.md](DISPLAY_OFF.md)) |
| **F5** Close | back to the oscilloscope |
| page 2, **F1** Input | `CH1` or `CH2`; the other channel is switched off |
| page 2, **F2** Range | `Auto`, or a V/div from 2 mV to 10 V |
| **V0** | the next or the previous block; while a list is open: the next or the one before in it |
| **trigger level** knob | the next or the previous block with a signal |
| **time/div** knob | the next or the previous station |
| **CH1**, **CH2** | the input |
| **Menu** | closes an open list; otherwise closes DAB |

A mouse works as on the other screens of dsomod ([mouse](guides/mouse.md)): a click on a block chooses it, the wheel over the stations scrolls them.
The settings stay in `/etc/dsomod/dab.conf`; the stations that were found are forgotten when the screen closes.

## The web page

The tab **DAB** opens and closes the screen, shows the blocks as bars (a click chooses one) and the stations of all of them as tables, with the protection level and the language as well. **▶** plays a station ([how](#listen-to-a-station)). **.csv** saves the tables. The web API is in [WEB_API.md](WEB_API.md#dab-apidab).

## Messages

| Message | What it means, what to do |
|---|---|
| `Setting the input…` | the V/div is chosen: a few records |
| `Looking for DAB: block 9D, 20 of 38` | a record of 5 ms of each block, a second one where something faint is heard |
| `Block 7B: waiting for its list of stations…` | the list is on the air 5 of every 96 ms, and a record at 250 MSa/s lasts 32 ms: about one in four has it |
| `Block 7B: collecting the names, 2 more to read`, `Block 7B: collecting the names` | the names take turns in the list. Once the first one was read the scope knows when the next ones come |
| `Block 7B: DAB is there, 3.1 dB; its list needs about 5. Move the antenna` | with **Stay Here** on: the block is heard, but too faintly |
| `Block 7B: nothing heard yet. Move the antenna, Signal shows what helps` | the same, nothing found in this block so far |
| `3 ensembles, 16 stations. T/DIV chooses one, F1 plays it on the web page` | done |
| `The list of block 7B comes first, then it plays` | **▶** was pressed before the scope knew where the station is in its block: it waits, up to a minute |
| `Its block's list did not say where it is` | the minute is over. Too weak, or the list has changed: **Scan Again** |
| `Radio One: looking for its place in the block…` | the first 3 to 4 s |
| `Radio One plays on the web page, tab DAB. Soon only its name stays here: less noise` | it plays |
| `The display does not take the command` | **Display Off** did not work: the kernel has no such switch |
| `Radio One: at 50 MSa/s, the rate for its sound, other signals cover block 7B` | this block's list can be read, its sound can't, and another station of the same block will say the same: [why](#which-stations-can-be-played). Choose a station of another block |
| `Stopped: no web page has listened for five minutes` | press **▶** on the page to go on |
| `Stopped: Radio One is gone` | it played, and then nothing was heard of it for two minutes: antenna, or the transmitter |
| `Radio One: too weak, 40 % comes right. Move the antenna` | the signal is under about 8 dB, or something disturbs it |
| `This station still sends the old way (DAB, MP2): only DAB+ can be played` | choose one with `DAB+` in its line |
| `This station sends 384 kbit/s, 1-A: more than the scope can read` | its part of the signal is longer than the wire carries |
| `The short records stopped`, `The scope does not start the short records`, `The scope does not take records for this station`, `No time base for this station` | the scope's program did not do what it was asked for: press **▶** again, or open DAB again |
| On the page: `Three pages listen already: close one of them.` | as it says |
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
dsomod dab set play 7B:1201      # a station's identifier in block 7B; 1201 alone: in the block that has it; off
dsomod dab set screen full       # the whole picture while a station plays, for a comparison; name: only its name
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

### The sound

A block carries its sound in 72 of the 76 symbols of each frame. One station is a small part of that, at 96 kbit/s one and a half of the 18 symbols of every 24 ms, but that part has to come every 24 ms.

The wire from the FPGA to the processor carries 12 million samples a second. That is too slow for a stream in which a block stands alone: at 12 MSa/s the whole FM band and all other blocks lie on top of it. But the station's own symbols are only 4 of the 24 ms. So the scope takes **short records**: it stops phoenix's own captures, works out when the station's next symbols are on the air, starts a capture at that microsecond, reads it at 100 MHz while the next one is waited for, and does that 41.7 times a second (`cuts()` in [proll.c](../workspace/custom_fw/src/dsomod/proll.c)). The rate is the one of 125, 62.5, 50 and 25 MSa/s at which the least falls onto the block and the record can still be read in time.

1. **Where a frame begins.** Short records sweep through the 96 ms until one has the 1.3 ms of silence in it; one more shows the list, and eight reference symbols in a row say how fast the transmitter's clock runs against the scope's (some millionths) and what the way of the radio wave did to each of the 1536 carriers. From then on every record corrects both. That takes 3 s.
2. **One block out of the record** ([ddcb.h](../workspace/custom_fw/src/dsomod/ddcb.h)): a filter that mixes and leaves 2.5 million pairs a second, 11 processor cycles a sample ([filter.py](../workspace/custom_fw/tests/dab/filter.py) has its design).
3. **Bits** ([dabsnd.c](../workspace/custom_fw/src/dsomod/dabsnd.c)): a Fourier transform of 2500 points in 16 bits, the carriers' angles, and for each bit how sure it is. A symbol with more noise than the others counts less. The bits of 16 parts are put in order, a Viterbi decoder makes bytes of them, five frames make a superframe, a Reed-Solomon code puts up to five wrong bytes in 120 right, and every packet has a checksum. Only right ones are sent on; for the others the page plays silence as long.
4. **The page** decodes the packets (HE-AAC v2) with [FAAD2](../workspace/custom_fw/src/faad2/README.md), compiled to WebAssembly: about 6 ms of a PC's time for half a second of sound.

The scope's processor is nearly full with that: a station of 48 kbit/s takes about three quarters of it, one of 96 kbit/s all. When something else needs it (a login by SSH, for some seconds), every fourth record is left out until it has caught up; the code gets over that when the signal is good.

#### Which stations can be played

The list needs one record now and then, so it is read at 250 MSa/s, where every block stands alone. The sound needs one every 24 ms, and at 250 MSa/s such a record would take 77 ms to read. At 50 MSa/s it takes 16, but there everything between 0 and 500 MHz lies folded onto 25 MHz, and whether a block is clean is a matter of its frequency. The FM band alone covers 12.5 of the 25. The block that could not be played on the real scope was beside that. A broad noise some 90 MHz below it, four times as strong as the block itself, fell onto it: the data of the scope's own display ([DISPLAY_OFF.md](DISPLAY_OFF.md#what-the-display-disturbs)). With the display off that was 11 dB less, but another signal 9 MHz above it, which falls onto it as well, was still as strong as the block: about -2 dB, and it did not play. At 83 MSa/s it would have been clean, but there a record takes 26 ms to read.
From the spectrum of the scan the scope works out how far the block stands over all that falls onto it at each rate. On the real scope what was measured then was some 7 dB better than that estimate in both blocks: 0 dB gave 8, and it played; -8 dB gave about -1, and nothing could be heard. About 7 dB are needed. So with less than -4 dB a station is not tried, and the message says so; one that is tried and not found is given up after 25 s.
A filter before the input that lets only Band III pass should change this. It has not been tried.

#### While a station plays only its name

The display disturbs Band III in two ways: with the picture's data on their way to it, and with its light. In a record the data are a broad hump at 118 to 125 MHz that pulses with 31.25 kHz, the rate of the display's lines, and changes with what is drawn. Measured on the real scope, one station of 96 kbit/s, one state after the other in turns, some 10 s each:

| Display | Signal | Packets right |
|---|---|---|
| switched off | 8.1 to 8.25 dB | all of 732 |
| black, the light off | 8.0 dB | all of 261 |
| black with the name in dark green, the light at 10 or 25 % | 7.7 dB | 418 of 423 |
| the same, the light at its usual 80 % | 7.0 dB | 294 of 327 |
| black with the name in white | 6.4 dB | 156 of 429 |
| black with the name in grey, smooth letters | 6.2 dB | 171 of 291 |
| the usual picture | 4.2 dB | 73 of 141, lost twice |
| the usual picture, the light off | 4.7 dB | 18 of 72, lost twice |

So the usual picture costs about 3 dB and the light about 1. Black costs nothing: no data line moves. The letters are therefore dark green (`0x008000`) with hard edges: that is one of the display's 16 data lines, and it cannot be told from black. The light goes down to a quarter meanwhile.
The name, the signal and the share of right packets are what stays; only the line with the numbers is drawn again, when they change. The picture and the light come back when the station stops, when DAB closes, and when the program ends in any other way (what the light was is in `/tmp/dsomod-light` until then).

For the last half dB: [switch the display off](DISPLAY_OFF.md).

#### One connection, between the records

What the scope sends over its network adapter is heard by the antenna as well. In a first version the page asked for every half second of sound and for the state: 2 to 8 of 100 packets were lost, and next to none as long as no page listened. Now everything goes through one connection that stays open, and the web server sends only between two records.

## How it was tested

* `make test-dab` on a PC: [dabgen.h](../workspace/custom_fw/tests/dab/dabgen.h) makes blocks as a transmitter does, with a real list and noise for the sound. They are decoded over noise from 40 to 0 dB, 8 kHz off, with echoes of 18 and 90 µs, turned round, at 2 to 5 million pairs a second, and through a model of the scope's converter: 8 bits, 250 or 50 MSa/s, four FM stations ten times as strong, neighbours on both sides. All lists came out right down to 5 dB, none at 0 dB. Noise and a single carrier are not taken for DAB. The names, bit rates, protection, kinds, languages and the time are compared with what was sent.
* The same command takes in 1.2 million blocks of nonsense with right checksums, with a guarded page behind the memory they lie in: a list comes out of the air, so it must not be able to break anything. It also draws the screens in every theme.
* The sound, in the same command: [snd_host.c](../workspace/custom_fw/tests/dab/snd_host.c) is a transmitter for one station (superframes, Reed-Solomon, the coder, all eight protection levels, the spreading over 16 parts) and sends it as records with times like the scope's: over noise, with echoes, a wrong clock, clicks, noise for a part of a symbol, records missing, and through the converter with a strong FM station. Every packet that arrives has to be the one that was sent. [fuzz_snd.c](../workspace/custom_fw/tests/dab/fuzz_snd.c) feeds it nonsense.
* In the emulator: `air` kind `dab` ([README](../workspace/custom_fw/emu/suniv/README.md)).

The standard is EN 300 401 (transmission mode I, the only one in use). DAB+'s sound is TS 102 563. The station's slideshow, text and traffic services are not decoded.
