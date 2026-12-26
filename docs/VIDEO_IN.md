# Video in: composite video on the scope's screen

**Utility → Apps → TV → Source → Video in** shows the picture of a composite video signal (CVBS) on the scope's LCD: the yellow socket of a home computer, a game console, a camera or a video recorder. PAL, NTSC, SECAM and black and white, with any usual number of lines.
It also says what the signal is made of: the lines and fields a second, and how high the syncs, the white and the colour burst are. That is meant for repairs: you see the picture and the numbers while the probe is on the board.

It is the second source of the [TV screen](TV.md); the first one is an antenna.

**Status (new in version 0.18.0): it runs on a real scope.** On a DSO2D15 it showed the test pictures of a video generator, NTSC (525 lines), SECAM (312 lines) and PAL M (262 lines), in the right colours and with the system found by itself. A real home computer, console or camera has not been tried yet, and neither has PAL as Europe has it (312 or 625 lines).

**How fast:** it is no television. Version 0.18.0 draws 2.4 fields a second in SECAM, the slowest system, and 4 to 5 in NTSC. The version after it draws about 7.5 in SECAM (NTSC was not measured again), and 13 to 15 with **System → B/W** (measured with 312 lines). A picture that stands still, or text that is typed, is fine; movement is not smooth.

## What you need

* A DSO2000 with dsomod, and phoenix 20250418 (as for the [SDR](SDR.md)). No other hardware.
* A cable from the video output to the scope's **CH1** or **CH2**: an RCA to BNC adapter with an RCA cable, or a probe.
* Better also: a **75 Ω terminator** and a BNC T-piece. A video output expects 75 Ω at the other end. The scope has 1 MΩ, so without the terminator the signal is twice as high as it should be. The picture comes all the same, and the top line says `75 Ω missing?`.

| How you connect | 75 Ω | Probe setting of the channel |
|---|---|---|
| RCA cable, adapter, T-piece with a terminator at the scope | yes | 1X |
| the monitor stays connected, the scope taps the cable with a T-piece | the monitor has it | 1X |
| RCA cable and adapter only | no: the signal is twice as high | 1X |
| probe on the socket or on the board, switch at 10X | as the board has it | 10X |

**Before you connect:**

* The outside of the scope's BNC sockets and the probe's clip are the scope's ground, and through the mains plug the earth of your house. Clip it only to the ground of a device with its own isolated power supply. **Never to the chassis of an old television set or monitor**: it can be connected straight to the mains.
* The **aerial socket** of a home computer is not a video output. It carries a TV channel, usually in the UHF range, which the scope cannot receive. Take the video before the modulator.
* RGB, S-Video and component outputs are other signals. The luminance pin of S-Video is a black and white video signal and should work as such (not tried).

## Step by step

1. Connect the signal to **CH1** and switch the device on.
2. Press **Utility**, then the button next to **Apps**, then the page button under the menu until **TV** is there. Press the button next to it. `Starting…` stands in the middle of the screen for a moment, and the oscilloscope's screen goes away.
3. Press **F1** (**Source**). A list opens. Turn **V0** to **Video in**, or press **F1** once more. The keys change, and the line at the top begins with `Video CH1`.
4. Wait up to about six seconds. The scope looks for the right V/div by itself, a step every two seconds, and the line at the top goes from `Starting the stream…` over `10.4 MSa/s · looking for the picture's syncs` and `… looking for the vertical sync` to something like:

   `PAL · 312 lines · 50.08 Hz · 15.63 kHz · 9 fields/s · sync 0.30 V`

   The picture stands under it.
5. No picture, or a poor one: see [When something is wrong](#when-something-is-wrong).
6. To look at a still picture press **Run/Stop**, or **F1** (Hold) on page 3. The same key lets it go on.
7. **F2** (Close) on page 3, or the **Menu** key when no list is open, goes back to the oscilloscope as you left it.

The settings stay in the scope: the next time the TV opens with **Video in**.

## The keys

| Key | Page | What it does |
|---|---|---|
| **F1** Source | 1 | `Antenna` or `Video in` |
| **F2** System | 1 | `Auto`, `PAL`, `NTSC`, `SECAM`, `B/W`. Auto finds it from the colour signal behind each line's sync |
| **F3** Mode | 1 | `Fast` or `Sharp` ([below](#fast-and-sharp)) |
| **F4** Input | 1 | `CH1` or `CH2`; the other channel is switched off |
| **F5** Range | 1 | `Auto`, or a V/div from 2 mV to 10 V |
| **F1** Tint | 2 | turns the colours, for NTSC: −50 to +50 in steps of 10. PAL and SECAM do not need it |
| **F2** Brightness, **F3** Contrast, **F4** Saturation | 2 | −50 to +50 in steps of 10 |
| **F1** Hold | 3 | `On`: the picture stands still. **Run/Stop** does the same |
| **F2** Close | 3 | back to the oscilloscope |
| page button | | the next page |
| **V0** | | while a list is open: the next or the one before |
| **CH1**, **CH2** | | the input |
| **Menu** | | closes an open list; otherwise closes the TV |

### Fast and Sharp

| | **Fast** (the first one) | **Sharp** |
|---|---|---|
| Samples | 10.4 million a second, without gaps | 20.8 million a second, about half of the time |
| What you see | whole fields, one moment each. The processor leaves out the fields it has no time for | the picture put together from bands of about 15 lines, from different moments |
| Good for | everything that moves; the first look | still pictures with fine detail: 80-column text, test pictures |

In Fast, detail above 5.2 MHz comes out as a false pattern, because nothing in front of the converter takes it away. Fine text of a home computer can have that; Sharp does not.

## What the numbers say

The scope's top line has the most important ones. The web page's **TV** tab has all of them.

| Number | Should be | When it is not |
|---|---|---|
| **sync** (from its bottom to blanking) | 0.30 V in PAL and SECAM, 0.29 V in NTSC | about 0.6 V: the 75 Ω are missing. Much less: a weak output stage or a bad cable. A monitor may not hold the picture then |
| **brightest** (web page): the brightest part above blanking | 0.7 V for full white | a darker picture has less. Much more than 0.7 V while the sync is right: the colour or the brightness part of the output is wrong |
| **burst** (web page), from its top to its bottom | 0.3 V in PAL, 0.29 V in NTSC | none: `B/W`; the colour part does not work, or the device sends none |
| **Hz** | 50.00 (625 lines) or 59.94 (525 lines) | home computers are a little off: 312 lines give 50.08, 262 lines 59.92 |
| **kHz** | 15.625 (PAL, SECAM), 15.734 (NTSC) | far off: the wrong crystal, or a wrong divider |
| **lines** | `625 lines interlaced`, `525 lines interlaced` from a camera or a recorder; `312 lines`, `262 lines` or one more or less from most home computers and consoles | |
| **colour carrier** (web page) | 4.4336 MHz (PAL), 3.5795 MHz (NTSC) | off by more than a few hundred hertz: a monitor may show no colour. Turn the trimmer at the crystal. The scope's own clock has an error too (a few parts in a million to some tens of them) |

The volts are what the channel measures; the channel's **Probe** setting must match the switch on the probe, or they are off by ten. The picture does not depend on it.

## When something is wrong

| What you see | What it means, what to do |
|---|---|
| `No signal at CH1` | nothing but noise at the socket. The cable, the device's switch, the other channel (**F4**) |
| `… looking for the picture's syncs` and it stays | there is a signal, but no lines of about 64 µs in it. Is it the video output, not sound or the aerial socket? Is it RGB without a sync? Set **Range** by hand if the signal jumps |
| `… looking for the vertical sync` and it stays, or `no vertical sync` | the lines are there, the longer pulses between the fields are not. The picture is drawn but may stand at the wrong height or roll. On a board: the vertical sync does not reach the output |
| `sync 0.60 V: 75 Ω missing?` | the signal is about twice as high as usual. Put a 75 Ω terminator at the scope. It is only a hint: the picture is right either way |
| black and white, `B/W` in the top line | no colour burst found. Set **System** by hand; when that does not help the signal has no colour |
| wrong colours in NTSC | **Tint**. A cable or an output stage can turn them |
| colours come and go, coloured stripes on fine detail | normal for composite video: fine stripes look like colour to every decoder. **System → B/W** shows the detail without them |
| the picture is in bands that do not fit together | **Sharp** with something that moves. Take **Fast** |
| the picture is dark although the signal has a bright spot | when something is brighter than white should be, the whole picture is turned down so that it keeps its detail. **Contrast** brings it up |
| `The stream stopped: …`, `No stream: …` | as for the antenna: [messages of the TV](TV.md#messages) |

## The web page

The tab **TV** has the same settings (**Source**, **System**, **Mode**, **Input**, brightness, contrast, saturation, **Tint**), the picture once a second, a button **.bmp** that saves it, and a line with all the numbers:

`Video in at CH1: PAL, 312 lines, not interlaced, 50.08 Hz, 15.625 kHz lines, colour carrier 4.4336 MHz; sync 300 mV, brightest 700 mV, burst 300 mV p-p, noise 4 mV; 9 fields drawn a second.`

There is no sound: composite video carries none.

## Commands

```sh
dsomod tv set source video       # or antenna; the TV must be open (dsomod tv on)
dsomod tv set system auto        # pal, ntsc, secam, b/w
dsomod tv set mode fast          # or sharp
dsomod tv set tint 10            # -50 .. 50 in steps of 10
dsomod tv status                 # everything as JSON
dsomod tv set record /mnt/udisk/video.tvr   # up to 8 MB: 0.8 s in Fast
dsomod tv play /mnt/udisk/video.tvr         # on the screen instead of the input
```

A recording is the best thing to send with a report about a signal that is not shown right. On a PC, `tests/tv/cv_host replay FILE OUT.ppm` decodes it. The file's format is the TV's ([TV.md](TV.md#recording-and-playing)), with flag 4 (composite video) and 0 as the carrier.

## How it works

The decoder is [`cvbs.c`](../workspace/custom_fw/src/dsomod/cvbs.c); the screen, the stream and the range are the TV's ([`tv_job.c`](../workspace/custom_fw/src/dsomod/tv_job.c)).

1. **Levels.** Sums of a few samples find the lowest level that comes back at the pace of the lines (the syncs' bottom) and the level right after it (blanking). The threshold in between follows each sync, so hum and the drift behind the scope's AC coupling do not move the picture.
2. **Lines.** The edge of each sync is found between two samples, and a straight line is laid through all edges of a piece: a missing or disturbed pulse does not move a line.
3. **Fields.** The first long pulse after a short one starts a field. How many half lines lie between two of them is counted, not assumed: that is why 262, 263, 311, 312 or 313 lines work, with or without interlace and with a plain long pulse instead of the standard's ladder.
4. **Colour.** PAL and NTSC: the burst behind each sync gives the phase and the height of the colour signal; in PAL two lines are averaged, as a television set's delay line does. SECAM: the colour is the frequency of its carrier, one of the two colours a line, the other one from the line before. PAL with 525 lines (PAL 60, PAL M) and PAL N work too.
5. **Brightness.** White is where it belongs above the sync's depth. When the signal is brighter than that, the picture is turned down; it follows within about half a second.
6. **Time.** In Fast the stream has no gaps, so the place of every field is known. A decoder that is slower than the signal goes from one whole field to the newest one, and with interlace takes odd and even ones in turn.
7. **Range.** A sync is 0.3 of the signal whatever the picture shows, so the V/div is chosen by it: 20 to 50 of the converter's 256 steps for the sync.

The channel is set to AC coupling and its 20 MHz limit is on while **Video in** is open; both come back as they were.

## How it was tested

`make test-tv` runs all of this on a PC in about a minute.

* **28 made-up signals** ([`cvgen.h`](../workspace/custom_fw/tests/tv/cvgen.h)): colour bars, grey steps, fine stripes and letters, in PAL (311, 312, 312.5 lines), NTSC (262, 262.5, 263), SECAM, PAL 60, PAL M, PAL N and black and white; as a station sends them and with the long vertical sync of home computers; with noise, 0.2 V of hum, a small signal, too much white, half a burst, clocks 100 ppm apart. In each one the system, the lines a field and the frequencies were found, and the colour bars came out within 18 of 255 of what was sent.
* **The screen's program with a live stream** ([`tv_live.c`](../workspace/custom_fw/tests/tv/tv_live.c)): the samples come in real time and the decoder is held back to 300 ns a sample, about what the antenna's decoder took on a real scope. Six signals: the range found by itself (0.2 V/div for 1 V, 0.5 V/div without the 75 Ω, 20 mV/div with a 10X probe), fields left out, a gap in the stream, a recording without holes, Hold, no signal and back. And a recording played round and round: its length is not a whole number of fields, and the picture must not move when it begins again.
* **In the emulator**, with recordings: the picture, the keys and lists, Hold, the stored settings and the web page's tab. The emulator cannot stream, so a live signal does not run there.

* **On a real scope** (DSO2D15, 2026-12-26 and 27), a generator's test pictures at CH1: NTSC with 525 lines, SECAM with 312 and PAL M with 262, without the 75 Ω at the end. Fields drawn a second in **Fast**, SECAM, the same signal within the same hour: 2.4 with version 0.18.0, 7.5 with what came after it; 13 to 15 in black and white. PAL M in colour: 12, without a gap in the stream. The top line shows them (`fields/s`).

**Not tested:** a real computer, console, camera or recorder; PAL with 312 or 625 lines and **Sharp** on a real scope with a signal.
