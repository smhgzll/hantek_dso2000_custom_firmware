# TV: an analog PAL television on the scope

**Utility → Apps → TV** shows an analog PAL B/G station from the VHF bands (channels E2 to E12) on the scope's LCD: the picture in colour, and its FM sound on the scope's [web page](#the-web-page), because the scope has no loudspeaker.
The antenna goes into CH1 or CH2. There is no tuner: the scope's converter takes the whole channel and the arithmetic does the rest ([how](#how-it-works)).

The same screen also shows a **composite video signal**, the yellow socket of a home computer, a camera or a recorder: **Source → Video in**, with a page of its own, [VIDEO_IN.md](VIDEO_IN.md) (since 0.18.0). This page is about the antenna.

Both are different things from the web Analyzer's [Analog TV](EXPERIMENTAL.md#analog-tv), which turns one record of a composite video signal (from a camera or a VCR's video output, not from an antenna) into one black-and-white picture.

Status (version 0.16.0, an experiment):

* **On a PC** the decoder turned a made-up PAL station into its picture and its sound, in both modes, on eleven channels, with noise, with a station whose clock is 40 ppm off, and without a sound carrier ([how it was tested](#how-it-was-tested)).
  The same code built for the scope's processor and run under `qemu-arm` gave byte for byte the same pictures.
* **In the emulator** the screen, its keys, the web page's picture and its sound have run with recordings of that station (`dsomod tv play`). The emulator cannot stream: it has no DMA controller, so the stream stops with `no long pieces of the FPGA's ring`.
* **On a real DSO2D15** (2026-12-22, without an antenna, so without a picture): the stream comes without a loss in both modes, but the processor is too slow for all of it. After the speed-ups it decodes the picture from about one sample in five (Colour) or six (Gapless): by the numbers the frame is renewed about three times a second in Colour and four in Gapless, in bands; with the sound on in Gapless the sound takes nearly all of what is left, and part of the stream is lost ([Measured on a real scope](#measured-on-a-real-scope)).
* Most countries have switched analog television off. What is left to receive may be a local low-power transmitter, a cable network, or an RF modulator (of an old game console, a video recorder or a test generator) set to a VHF channel. UHF (channel 21 and up) is out of reach: the scope's converter takes 250 MHz at most.

## Two modes

The FPGA's wire to the processor carries about 12 million samples a second. A PAL channel is 7 MHz wide and needs at least 14 million to be taken whole ([why](#the-wire-is-too-slow-for-a-whole-channel)). So the TV has two ways of reading, and you choose:

| | **Colour** (the first one) | **Gapless** |
|---|---|---|
| Sample rate | 17.9 to 31.25 MSa/s (250 MHz ÷ 8 to 14) | 8.06 to 10.42 MSa/s (250 MHz ÷ 24 to 31) |
| What is read | runs of 20,480 samples (about 15 lines each), with the samples between two runs left out | every sample |
| Picture | the whole channel: colour and full sharpness (5 MHz). A still picture is complete after a few fields; one that moves is put together from bands of lines of different moments | black and white, 1.6 to 2.8 MHz wide (depending on the channel): about half the sharpness of a TV set |
| Sound | in pieces, as the runs come | without gaps |

The receiver's [FM radio with parts left out](SDR.md#fm-radio-with-parts-left-out) read 50 % of the time at 17.9 MSa/s and 30 % at 27.8 MSa/s with runs of 13,600 samples, on a real DSO2D15. The TV's runs (20,480 samples) came 52 % of the time at 20.8 MSa/s on a real DSO2D15.

The rate is chosen for each channel so that the channel lands where the arithmetic wants it ([Which rate](#which-rate)):

| Channel | Picture carrier | Colour | Gapless |
|---|---|---|---|
| E2 | 48.25 MHz | 22.73 MSa/s | 9.26 MSa/s, 2.1 MHz wide |
| E3 | 55.25 MHz | 20.83 MSa/s | 9.62 MSa/s, 1.8 MHz wide |
| E4 | 62.25 MHz | 27.78 MSa/s | 8.06 MSa/s, 1.7 MHz wide |
| E5 | 175.25 MHz | 19.23 MSa/s | 8.06 MSa/s, 1.6 MHz wide |
| E6 | 182.25 MHz | 17.86 MSa/s, black and white | 9.26 MSa/s, 2.3 MHz wide |
| E7 | 189.25 MHz | 17.86 MSa/s, black and white | 10.42 MSa/s, 2.8 MHz wide |
| E8 | 196.25 MHz | 22.73 MSa/s | 9.26 MSa/s, 2.2 MHz wide |
| E9 | 203.25 MHz | 25.00 MSa/s | 8.06 MSa/s, 1.9 MHz wide |
| E10 | 210.25 MHz | 31.25 MSa/s | 10.42 MSa/s, 2.6 MHz wide |
| E11 | 217.25 MHz | 25.00 MSa/s | 8.62 MSa/s, 2.0 MHz wide |
| E12 | 224.25 MHz | 31.25 MSa/s | 9.26 MSa/s, 2.0 MHz wide |

**E6 and E7 have no colour**: at none of the rates the whole channel lands where the filter passes it, and the colour's side band is cut. On a PC their colour bars came out wrong (off by 109 and 78 of 255), so the TV shows them in black and white and says `Black and white: the colour does not fit at 17.86 MSa/s`. The same happens with any rate chosen by hand where the colour does not fit (`tv_fits()`).

Band III (E5 to E12) lies above the bandwidth of every model (100 or 150 MHz): the signal arrives weaker there, more so the higher the channel. The standard is PAL B/G: 625 lines, 50 fields a second, the sound 5.5 MHz above the picture's carrier. The second sound channel (stereo, NICAM) and teletext are not decoded.

## What you need

* **An antenna or a wire** at CH1 or CH2. For band I (E2 to E4) about 1.4 m of wire, for band III (E5 to E12) about 0.4 m, into the middle of the BNC socket; a probe with only a wire at its tip works too, with its switch at **1X**. An outdoor TV antenna for that band with a 75 Ω cable is much better.
* The same as the [SDR](SDR.md): phoenix 20250418 with dsomod's hooks (any dsomod package installs them), and dsomod 0.16.0 or later. For the sound: the scope in the network ([network and web page](../README.md#network-and-web-page)) and a browser.
* **Never connect a transmitter's output**, and no outdoor antenna during a thunderstorm.

## Step by step

1. Connect the antenna to **CH1**.
2. Press **Utility**, then the button next to **Apps**, then the page button under the menu until **TV** is there (page 2). Press the button next to it.
3. `Starting…` stands in the middle of the screen for a moment; phoenix's settings are written down, so that they come back when the TV closes. The oscilloscope's screen goes away.
4. The TV's screen: the picture on the left, the soft keys on the right, a line at the top. The line says `Starting the stream…`, then `20.8 MSa/s · looking for the picture's syncs`.
5. Press **F2** (Channel). A list of the channels opens; turn **V0** to your channel, or press **F2** again for the next one. The list closes by itself after 4 seconds, or with **Menu**.
6. When a station is there the line at the top shows the rate, the share of the time that is read, the lines a second and the strength of the syncs over the noise, for example `20.8 MSa/s · 38 % · 4200 lines/s · 24 dB`.
   The picture builds up over a few seconds.
7. If the picture is noisy or the line says `no vertical sync`: move the antenna, or press **F5** (Range) on page 2 and try a smaller or larger V/div. **Auto** chooses by itself: one step larger when the signal is clipped, one smaller when it uses less than a quarter of the converter.
8. For the sound, open the scope's web page, click **TV** and press **Play the sound** ([below](#the-web-page)).
9. Press **F3** (Close) on page 3, or the **Menu** key when no list is open. `Closing…`, and the oscilloscope comes back as you left it.

**Gapless:** press **F3** (Mode) and choose **Gapless**. The rate goes down to 8 to 10.4 MSa/s, the picture becomes black and white and less sharp, and the sound on the web page has no gaps.

## The screen's keys

| Key | Page | What it does |
|---|---|---|
| **F1** Source | 1 | `Antenna`, or `Video in`: composite video, with [other keys](VIDEO_IN.md#the-keys) (since 0.18.0; before, the keys of this page began with Channel) |
| **F2** Channel | 1 | E2 to E12 (the list shows each picture carrier). `dsomod tv set freq` sets any other frequency from 40 to 245 MHz |
| **F3** Mode | 1 | `Colour` or `Gapless` ([two modes](#two-modes)) |
| **F4** Input | 1 | `CH1` or `CH2`; the other channel is switched off |
| **F5** Sound | 1 | `Web page`: the sound is made while the web page plays it; `Off`: never, and the processor only makes the picture |
| **F1** Colour | 2 | `On` or `Off` (black and white). In Gapless: `—`, there is no colour |
| **F2** Brightness, **F3** Contrast, **F4** Saturation | 2 | −50 to +50 in steps of 10 |
| **F5** Range | 2 | `Auto`, or a V/div from 2 mV to 10 V |
| **F1** Rate | 3 | `Auto`, or one of the rates of the mode. Another rate folds the channel to another place: try one when a strong signal from elsewhere lies on the picture |
| **F2** Hold | 3 | `On`: the picture stands still (the stream goes on). **Run/Stop** does the same |
| **F3** Close | 3 | back to the oscilloscope |
| page button | | the next page |
| **V0** | | while a list is open: the next or the one before; otherwise the next or the previous channel. The **trigger level** knob changes the channel too |
| **CH1**, **CH2** | | the input |
| **Menu** | | closes an open list; otherwise closes the TV |

A mouse works as on the other screens of dsomod ([mouse](guides/mouse.md)): a click on a key opens its list, a click into the list chooses, the wheel turns the channel.
The settings stay in `/etc/dsomod/tv.conf` for the next time.

## The web page

Click **TV** in the scope's web page.

* **Open the TV on the scope** opens the screen on the scope, as the menu does (and closes it again).
* **Play the sound** plays the sound as it comes, in pieces of half a second, each fetched once it is ready. The **Volume** slider is the page's own.
* The **picture** is fetched once a second, 600 × 576 pixels (690 KB each, so that WiFi has room for the sound as well). **.bmp** saves the one on the page.
* At the right: the settings, as on the scope's keys, and what it receives.

The scope makes the sound and the picture for the page **only while a page asks for them** (every 0.4 s); otherwise its processor does the LCD's picture alone. In Colour mode the sound comes with holes, a few milliseconds long, between the runs; in Gapless it is whole.
The web API is in [WEB_API.md](WEB_API.md#tv-apitv).

## Messages

| Where | Message | What it means, what to do |
|---|---|---|
| top line | `Starting the stream…` | phoenix goes to roll mode and the reader in phoenix starts. Wait a second |
| top line | `… looking for the picture's syncs` | no PAL station found yet: another channel, the antenna, the Range |
| top line | `no vertical sync` | lines are there, but the 50 Hz pulses between the fields are not found: the picture may roll; a weak or disturbed station |
| top line | `The stream stopped: no long pieces of the FPGA's ring` | the DMA reader could not read the FPGA's ring in long pieces. In the emulator it always happens (no DMA). On a real scope it could happen up to version 0.18.0 when the TV was the first to use the reader after a start; close and open the TV did not help then, switch the scope off and on. Corrected after 0.18.0 |
| top line | `The stream stopped: the processor could not keep up` | the reader in phoenix fell behind. Close the web page's other tabs, use Gapless, or another rate |
| top line | `No stream: the TV needs phoenix 20250418 with dsomod's hooks` | after 8 s without a stream: phoenix's version or the dsomod package is not the right one |
| top line | `Black and white: the colour does not fit at 17.86 MSa/s` | on E6 and E7, or at a rate chosen by hand: the colour's side band lies outside what the filter passes ([two modes](#two-modes)). The picture is fine, in black and white |
| top line | `The sound folds onto itself at this rate` | at the rate chosen by hand the sound carrier lands too near 0 or half the rate: take **Rate → Auto** |
| toast | `TV needs phoenix 20250418 with dsomod's hooks` | the TV did not open: as above |
| toast | `TV: another screen is still closing` | another screen of dsomod (SDR, spectrum, camera …) was just closed; open the TV again in a few seconds |
| toast | `TV: the scope does not answer` / `TV: the scope stopped answering` | phoenix does not answer its SCPI commands; restart the scope if it stays so |
| toast | `The TV stopped with an error; the settings are back` | the TV's program ended badly; phoenix's settings were put back. Please report it with `/tmp/dsomod-tv.log` (below) |

## Recording and playing

A short recording of what the stream brings can be played back on the screen, and decoded on a PC:

```sh
dsomod tv set record /mnt/udisk/e3.tvr   # while the TV runs: up to 8 MB, then it stops by itself
dsomod tv set record off                 # or earlier
dsomod tv play /mnt/udisk/e3.tvr         # on the screen instead of the antenna, again and again
dsomod tv bench /mnt/udisk/e3.tvr        # decoded as fast as it goes, timed (JSON)
```

The top line says `Recording to …`, then `Recorded 8.0 MB to …`. Write to a USB stick where you can: `/tmp` is in the scope's 64 MB of memory. 8 MB are about 0.8 s of Gapless, or 400 runs in Colour.
While a recording plays, the top line shows `File` and its carrier, and Channel, Mode, Input, Range and Rate show what it was made with. On a PC, `tests/tv/tv_host replay FILE OUT.ppm` makes its picture ([how it was tested](#how-it-was-tested)).
The format: `TVR1`, the rate and the picture carrier (two doubles), flags (32 bits; 1: without gaps, 2: colour, 4: [composite video](VIDEO_IN.md), the carrier is 0 then), then for each run its first sample (64 bits), its length (32 bits) and its samples, little endian ([`tv.h`](../workspace/custom_fw/src/dsomod/tv.h)).

## Files and commands

```sh
dsomod tv on                     # open the screen (the menu item)
dsomod tv off                    # close it
dsomod tv status                 # what it receives, as JSON
dsomod tv set channel E3         # also: freq 55.25M, mode colour|gapless, colour on|off, sound on|off,
                                 # input ch1|ch2, range auto, rate auto|8..14 (gapless: 24..31),
                                 # bright|contrast|saturation -50..50, hold on|off, record FILE|off;
                                 # source antenna|video, and what goes with video (VIDEO_IN.md)
dsomod tv play FILE              # a recording instead of the antenna
dsomod tv bench FILE             # the decoder's speed on this processor
```

With the file `/tmp/dsomod-tv.debug` present when the TV opens, it writes every 2 seconds to `/tmp/dsomod-tv.log` what came and what was decoded:
`measured: 7.21 MSa/s came (34.6 % of the time), picture from 0.74 MSa/s, sound from 0.00; 515 lines/s, 469 drawn/s, job 56.8 %, reader 0.0 %, …` (this line is from the emulator, which decodes much more slowly than a scope).

| File | |
|---|---|
| [`tv.c`](../workspace/custom_fw/src/dsomod/tv.c), [`tv.h`](../workspace/custom_fw/src/dsomod/tv.h) | the decoder: picture, colour, sound, recordings |
| [`tv_job.c`](../workspace/custom_fw/src/dsomod/tv_job.c) | the screen, the keys, the stream, the web page's files |
| [`proll.c`](../workspace/custom_fw/src/dsomod/proll.c) | in phoenix: reads the FPGA's ring (`dreq.raw`) into a ring of 4 MiB in shared memory |
| [`tests/tv/`](../workspace/custom_fw/tests/tv) | the made-up station and the tests (`make test-tv`) |

## How it works

### The wire is too slow for a whole channel

A PAL B/G channel holds the picture from 1.25 MHz under its carrier to 5 MHz above it, with the colour at 4.43 MHz and the sound at 5.5 MHz: 7 MHz in all.
To keep a band of 7 MHz apart from everything else, a converter must sample it at least 14 million times a second, more with room for the filters. The scope's converter runs at up to 1 GSa/s, but the wire from the FPGA to the processor carries about 12 million bytes a second, one sample a byte ([what it took to get there](SDR.md#fm-radio-the-fast-stream)). So either a part of the time is read at a rate that takes the whole channel (**Colour**), or all of the time at a rate that takes a part of the channel (**Gapless**).

### Which rate

Nothing in front of the converter keeps other frequencies out, so the channel folds down: at 20.83 MSa/s the carrier of E3 (55.25 MHz) appears at 55.25 − 2 × 20.83 = 13.6 MHz, folded once more to 7.2 MHz, which is 2.0 MHz above a quarter of the rate (5.2 MHz). The TV takes the rate where the picture from 0.9 MHz under its carrier to 5 MHz over it lies within 0.184 times the rate around a quarter of the rate (what the filter in step 1 below passes whole), with the sound carrier clear of 0 and of half the rate; of those, a low rate (more of the time is read) with room to spare (`tv_pick()` in [`tv.c`](../workspace/custom_fw/src/dsomod/tv.c)). For E6 and E7 none of the rates from 17.9 to 31.25 MSa/s does that; they get the best one, without colour.
That is band-pass sampling (undersampling): the converter itself is the mixer. In Gapless (`tv_pick_gapless()`) the channel does not fit; the rate is chosen so that as much of the picture above its carrier as possible fits, and the sound folds onto a part of the picture where it can be taken out again.

### From samples to a picture

Everything runs in integers: the scope's processor has no floating point unit.

1. **Down to 0 Hz.** The samples are multiplied by a wave of a quarter of the rate: 1, 0, −1, 0 for one half, 0, 1, 0, −1 for the other, which costs nothing. A filter with 4 coefficients (a half-band filter) keeps the band around the carrier.
2. **The picture is the length** of each pair (I, Q): PAL sends the picture as the strength of its carrier, sync tips strongest, white weakest. A table and the processor's count of leading zeros give the square root.
3. In **Gapless**, two more zeros: one where the folded sound lies on the picture, and one where the folded colour does (it would make a pattern of fine stripes).
4. **Syncs.** A sliding mean over 0.5 µs finds the line pulses; the short ones of the field change tell the fields apart. The lines' places are fitted to a straight line through many pulses, so that a missing or disturbed pulse does not move the picture. When a field's pulses are not found for 200 runs, the picture goes on by the clock.
5. **Lines into the frame.** Lines 23 to 310 and 336 to 623 of the 625 are the picture; each goes into its row of the frame (600 × 576). A row that has not come for six fields is filled with its neighbour of the other field, so that a run that is missing does not leave a black line.

**Colour** (in Colour mode): the burst at the start of each line gives the colour carrier's phase. PAL turns the V part round every second line; which line is which is found from the bursts of two neighbouring lines. The reference phase is the mean of the bursts of ±2 lines, so that noise on one burst does not colour a whole line. U and V come out of the line with that phase, and a notch at 4.43 MHz takes the colour carrier out of the brightness.

### The sound

FM at 5.5 MHz above the picture's carrier, ±50 kHz:

1. Groups of 8 samples are multiplied by the sound carrier's wave (16-bit numbers, 8 at a time) and added up; each group's sum is turned by the carrier's phase at the start of the group. The converter's zero (its middle code) is taken out first.
2. Two stages of comb filters (CIC) bring it down to about 330,000 and then 32,000 samples a second.
3. The frequency is how far the angle went from one sample to the next: an angle table of 1025 entries and a table of reciprocals, no division.
4. De-emphasis of 50 µs, a high-pass at 20 Hz. The result: 31 to 33 kHz, 16 bits, half a second a WAV file.

In Colour mode each run is a piece of sound of its own: about 1 ms of sound, then a hole. Its first few samples, while the filters fill up, are dropped.

### Two threads, one ring

The reader of the stream runs inside phoenix ([`proll.c`](../workspace/custom_fw/src/dsomod/proll.c)), as for the receiver's fast FM: phoenix goes to roll mode, the FPGA writes its ring of 80 KB on and on, and the reader takes long pieces of it by DMA at 100 MHz, at real-time priority. In the TV's mode (`dreq.raw`) it does not mix: the samples go unchanged into a ring of 4 MiB in shared memory, which holds 0.4 s at 10.4 MSa/s.
The TV's program reads them from there without copying them again (except at the ring's end), turns them into lines, and draws the rows that changed, 25 times a second. When it falls behind, it takes the newest runs and leaves out older ones (counted in `skipped`); in Gapless the sound gets every sample, and the picture the newest ones there is time for.

## A faster wire: what was tried and what not

The wish was 7 to 8 MHz of the air without gaps: a whole channel, in colour, with all its sound. That needs about 14 to 16 MB a second over the wire. What there is, and what each way would bring:

| Way | State | For the TV |
|---|---|---|
| **DMA, long pieces** | done before ([SDR](SDR.md#fm-radio-the-fast-stream), [spectrum](SPECTRUM_ARCHITECTURE.md#100-mhz-and-dma)) | 27 KB in one transfer at 100 MHz, 12.2 MB a second measured on a real DSO2D15. The wire is busy 90 % of the time already; the rest is the command before each piece and the processor's turn. Nothing more to gain here |
| **The first bytes of a read** | done before ([`pbulk.c`](../workspace/custom_fw/src/dsomod/pbulk.c)) | at 100 MHz the controller takes each bit half a cycle later (its register TCR, bit 11), and the first two bytes of a read are still wrong: the read starts 8 bytes early and those are dropped. 0 wrong bytes in 16 MB on a real scope |
| **A ring in shared memory, one copy** | done | the samples are copied once, out of the DMA's page into the 4 MiB ring; the TV reads them where they lie |
| **Zero copy** | not done | the DMA's pages are seen without the cache; reading them costs about 16 ns a byte. For the receiver this was measured on a real scope: 0.12 s of 1.55 s per record. Without the copy the DMA would have to write into cached memory, with the cache cleaned by the kernel before each piece: a kernel module, so only with dsomod's own kernels. Worth it only if the real scope shows the copy as the limit |
| **Fewer bits a sample, faster read modes** | none known | phoenix reads the ring only as bytes, one sample each (bulk `A1`); nothing in its code writes another format, and the registers it never writes are listed in [FPGA_INTERFACE.md](FPGA_INTERFACE.md#unused-registers). The bitstream is decoded down to the SPI port's read side, not its sample paths ([Unknown](FPGA_INTERFACE.md#unknown)). Writing unknown registers was not tried: they may drive the input stage or the generator |
| **One channel** | done | the other channel is switched off, so the ring holds only the antenna's samples |
| **Undersampling** | done | the whole TV works this way ([Which rate](#which-rate)) |
| **SPI above 100 MHz** | 200 MHz tried later that day with the owner's yes: [the FPGA cannot follow](FPGA_INTERFACE.md#reading-while-the-fpga-writes) | below |
| **A tuner or an IF from outside** | not in scope | it needs other hardware |

**The SPI clock.** The port's clock comes from a 200 MHz source (inferred: the kernel's 50 MHz is divider value 1, 200 ÷ (2 × 2)). The port divides it by 2 × (n + 1) or by 2ⁿ: 100 MHz is the highest of the first kind, and the only step above it is 200 MHz itself. 120, 125, 133, 150 or 166 MHz would need that source, the processor's bus clock, at 240 to 333 MHz, which moves every device that hangs on it (the DMA controller, USB, the display, the serial console behind it).
The gain, by calculation: at 125 MHz about 15 MB a second, enough for 14.2 MSa/s, the least that takes a whole channel without gaps; at 150 MHz about 18. At 100 MHz the first bytes come wrong already, so a faster clock may need a longer lead or a different sampling point, and each step must be checked against the slow way as `pbulk.c` does now (it falls back by itself when they differ).
Nothing of this raises a voltage or writes to the flash, and a reboot undoes it; but it is a change of clocks that the scope was not made for, so it is not done without the owner's decision.
200 MHz itself needs no other bus clock. It was tried on the real scope: the FPGA misses its own signal for the end of a byte, so most reads are wrong ([what was seen](FPGA_INTERFACE.md#reading-while-the-fpga-writes)). The steps between would meet the same limit.

## Measured on a real scope

On the owner's DSO2D15 (2026-12-22), with the TV installed and no antenna at CH1, so no picture to lock to: what was measured is the stream and the processor's time.

**The stream** (the log of `/tmp/dsomod-tv.debug`, E3, 20 s each):

| | Colour, 20.83 MSa/s | Gapless, 9.62 MSa/s |
|---|---|---|
| came | 10.8 million samples a second, 52 % of the time | 9.62 million, 100 % of the time |
| lost, gaps | 0, 0 | 0, 0 |
| the reader (phoenix's thread) | 28 % of the processor | 20.5 % |
| the TV's job | 48 % | 54 % |
| picture decoded from, first build | 1.67 million samples a second (15 %) | 1.3 million (13.5 %) |
| picture decoded from, after the speed-ups below | 2.3 million (21 %) | 1.67 million (17 %) |
| with the sound on (the web page listening) | | first build: sound from 5.5 million a second, about 4 million a second lost; now: sound from 6.7 million, the picture almost none, about 3 million a second lost |

The processor was busy all the time (0 % idle): the job, phoenix and the kernel share it. After the TV, phoenix's settings came back as they were (time base, trigger, channel 1's range, coupling and offset).

**The decoder's time** (`dsomod tv bench` on the PC test recordings, processor time a sample):

| | E3 colour (20.83 MSa/s, runs) | E7 Gapless (10.42 MSa/s) |
|---|---|---|
| picture, as committed first | 448 ns | 502 ns |
| picture now | 374 ns | 316 ns |
| sound, as committed first | 61 ns | 69 ns |
| sound now | 48 ns | 55 ns |

About 40 to 50 times what a PC takes. The picture's steps now (ns a sample, E3 / E7, timed with a clock read at every step, which adds 5 to 8 %): the envelope 94 / 137, the pixels with the luminance's gain 89 / 64, the chroma 87 / 7, the sync pulses 32 / 34, the luminance's filter 28 / 32, the levels 21 / 20, the lines 14 / 23, the rest under 15 each. As committed first they were: the envelope 152 / 209, the luminance 54 / 97, the chroma 86 / 7, the pixels 54 / 40, the sync pulses 48 / 51, the levels 21 / 20, the line lattice 12 / 55. The same with phoenix stopped, so the time is the code's, not phoenix's.

What the processor is like (small tests on the scope): a simple instruction a cycle at 408 MHz, a taken branch three; reading memory that the cache does not hold costs about 8 ns a byte (a 32-byte line about 250 ns), and a store to memory the cache does not hold waits for the memory, because the cache takes lines in only on reads. So the code has to read each sample once and keep what it makes in few, small places.

**What was made faster**, each giving byte for byte the picture and the sound it gave before (checked on four recordings, on a PC and under `qemu-arm`):

* the sound's first step and the envelope multiply two halves of a register at a time (ARMv5's one-cycle 16 × 16 multiplies: two samples in one word, two coefficients in one word); the envelope's 32-bit multiplies became 16-bit ones where every value provably fits;
* the sync pulses with a sum that runs along instead of an array of 160 KB; the line syncs paired in integers instead of doubles, which this processor does in software;
* the luminance of each sample once instead of twice a pixel, two pixels in one store.

Tried and slower on the scope, so left out: the sound's turn in a loop of its own and all its steps in one loop; fewer, 32-bit stores in the envelope; the luminance made as the pixels go without a buffer. On this processor, what helps is what saves instructions in the loops that run for every sample; a buffer that the cache holds costs little.

**Still to measure:** a real station (picture and sound), recorded with `record` and decoded on a PC as well.

## How it was tested

**On a PC** ([`tests/tv/`](../workspace/custom_fw/tests/tv), `make test-tv`): a made-up PAL B/G station ([`tvgen.h`](../workspace/custom_fw/tests/tv/tvgen.h)) with colour bars, eight grey steps, gratings of 1 to 4 MHz and a moving white square, its sound 1 kHz at 30 kHz deviation, 14 dB under the picture. It goes through a model of the converter (8 bits, the folding at the chosen rate, noise) and is cut into runs as the FPGA's ring gives them, at a share like a real scope's. Each case checks that the syncs lock, the line period, that every row was drawn, the colour of the bars, the grey steps, and the sound's tone and how clean it is:

| Case | Picture | Sound |
|---|---|---|
| E3 colour, 20.8 MSa/s | locked, bars off by 16 at most (mean 8) | 1 kHz, 27 to 32 dB clean |
| E3 at 25 and 31.25 MSa/s (folded back) | locked, colour | 22 to 27 dB |
| E3, the station's clock 40 ppm off | locked, line period within 2.3 ppm | 31 dB |
| E3, weak (10 dB over the noise) | locked, bars off by 62 | 32 dB |
| E3, short runs (13,600) | locked | 27 dB |
| E5 (band III), E2 without a sound carrier | locked, colour | 35 dB (E5) |
| E6 and E7 in Colour mode (17.86 MSa/s, the channel does not fit) | locked, the grey steps right, the colour wrong: off by 109 and 78. Hence black and white there | 31 dB |
| E3, E7 and E10 Gapless | locked, black and white, bars off by 8 to 17 | 49 to 57 dB, without gaps |

(Bars off by: how far the colour bars' red, green and blue lie from what was sent, in steps of 255. The test fails above a limit for each case.)

**On the scope's processor, emulated:** the decoder built for ARM and run with `qemu-arm` on two recordings (E3 colour, E7 Gapless) gave the same picture as on the PC, byte for byte.

**In the emulator** (2026-12-22), [`air` = `pal:55.25e6:300`](../workspace/custom_fw/emu/suniv/README.md): the live stream stops at once (no DMA), as it should. With `dsomod tv play` and 4 MB recordings of E3 (Colour) and E7 (Gapless):

* the syncs locked at once, the colour bars, the steps, the gratings and the square in their places, Gapless 2.8 MHz wide; Channel, Mode, Input, Range and Rate showed the recording's values;
* the emulator decoded 0.7 to 2 million samples a second of the 7 to 8 that came, so the picture stood in bands (the real scope is not much faster: 1.7 to 2.3 million, [Measured on a real scope](#measured-on-a-real-scope));
* the web page's picture (BMP, 600 × 576, colours right) and the sound pieces (WAV, 32,552 samples a second, the 1 kHz tone at the right level);
* the keys: pages, lists with **V0**, brightness, a list over the picture without the picture drawn over it, Close.

The emulator's station ([`hantek-dso-fpga.c`](../workspace/custom_fw/emu/suniv/qemu/hw/misc/hantek-dso-fpga.c), kind `pal`) is the same as the PC tests' generator.
