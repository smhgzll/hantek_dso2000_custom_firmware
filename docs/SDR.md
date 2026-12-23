# SDR: a radio receiver in the scope

**Utility → Apps → SDR** tunes to a radio station, shows its spectrum and turns it into sound: FM radio with its station name and texts (RDS), narrow FM, AM, upper and lower side band, and Morse code (CW).
The sound plays on the scope's [web page](#hearing-it-the-web-page), because the scope has no loudspeaker, comes out of the signal generator's socket ([Sound at GEN OUT](#sound-at-gen-out), DSO2D models), or goes to the USB stick as a WAV file.

**The sound comes in pieces.** The scope takes up to 0.8 s of the signal, reads it out of the FPGA's memory, which takes several times as long, and makes the sound. So this is for finding out what is
there, who is on it and what is being said at the moment; it is not for listening to a song. [Why](#why-there-are-gaps).

**Without gaps: Pieces → Gapless.** AM, USB, LSB, CW and narrow FM go on without a break. So does FM radio (WFM), for most stations at a rate that is faster than the wire, with [short holes](#fm-radio-short-holes) that are calculated from the signal, or without dsomod's kernel module with [longer ones](#fm-radio-with-parts-left-out) that the web page fills in: with a plain wire 22 of a full band's stations went on without a gap, some of them clean, some with noise. [A tuned antenna](#fm-radio-without-gaps) should make it better.
The receiver finds out by itself and stays in pieces where a station is not heard that way. [How to turn it on](#gapless-step-by-step).

Status (version 0.15.0):

* All modes, RDS, the web page and the keys have run **in the emulator**, with made-up stations at the input, and the arithmetic [on a PC](#how-it-was-tested).
* The arithmetic has also worked on **recordings of a real DSO2D15** with a wire at CH1: five FM stations gave clear speech and music, two of them a station name or parts of it. The recordings were turned into sound on a PC,
  before the app existed.
* **Gapless** has run on a real DSO2D15 (2026-12-21): **FM radio with a plain wire at 10 MSa/s, 95 s without a gap** while the web page's way of playing took every piece; narrow FM, USB and AM at about 1.2 MSa/s with a strong steady carrier. [What was measured](#how-it-was-tested).
* **FM radio with parts left out** has run on a real DSO2D15 (2026-12-21), up to 25 MSa/s: 22 stations with a plain wire, 14 s each and one for over a minute, no gap. How good it sounds depends on the station: [what is left out](#fm-radio-with-parts-left-out).
* **It runs on a real DSO2D15** (2026-12-20, about a metre of wire in CH1, over WiFi): FM radio with the stations' names by RDS, and the sound on the web page. [What was measured](#how-it-was-tested).

## What it can receive

| Band | Range | Mode it starts with | Stations there |
|---|---|---|---|
| Free | 5 kHz to 250 MHz | AM, 10 kHz | everything. Above the bandwidth of your model (100 or 150 MHz) it gets weaker and weaker |
| VLF | 5 to 148.5 kHz | CW, 500 Hz | time signals (DCF77 at 77.5 kHz), transmitters for submarines |
| Long Wave | 148.5 to 283.5 kHz | AM | a few broadcasters |
| Medium Wave | 526.5 to 1606.5 kHz | AM, 9 kHz steps | broadcasters, at night from far away |
| Shortwave | 2.3 to 26.1 MHz, eleven parts (75 m to 11 m) | AM, 5 kHz steps | broadcasters from all over the world |
| Amateur | 1.81 to 146 MHz, twelve parts (160 m to 2 m) | the usual one of each part: LSB on 160, 80 and 40 m, CW on 30 m, NFM on 2 m, USB on the others | radio amateurs |
| CB Radio | 26.965 to 27.405 MHz | NFM | CB; some use AM: set Mode |
| FM Radio | 87.5 to 108 MHz | WFM, 100 kHz steps | broadcasters with RDS |
| Air Band | 118 to 137 MHz | AM, 8.33 kHz steps | pilots and towers |
| Weather Sat | 137 to 138 MHz | NFM, 40 kHz | satellites, only with a proper antenna |
| Marine | 156 to 162.025 MHz | NFM, 25 kHz steps | ships and harbours |

Each band keeps its last frequency. The ranges are those of Europe; with **Free** you can go anywhere and set everything yourself.

**What it cannot receive:**

* **Above 250 MHz**: no PMR446, no LoRa, no mobile phones, no digital television.
* **DAB+** (174 to 240 MHz), as sound: it needs half a second and more without a gap, at a rate where nothing else falls onto the block, and the wire between the scope's chips is too slow for that ([why](DAB.md#why-there-is-no-sound)). The **names** of the digital stations are another matter: [Utility → Apps → DAB](DAB.md).
* **Weak stations.** The scope's input is made for volts, and has eight bits. A cheap RTL-SDR stick, with its amplifier and its tuner, hears far weaker signals. Local FM stations are strong enough with a metre of wire; for shortwave you
  need a long wire outside, and the air band needs a plane or a tower nearby.
* **Digital speech** (DMR, TETRA and others) and data. You see them in the spectrum and hear a buzz.

> [!IMPORTANT]
> What you may listen to depends on the country you are in. Broadcasts and radio amateurs are for everybody. In many countries it is not allowed to listen to the radio of ships, planes, the police or companies,
> or to tell others what you heard.

## Connecting an antenna

Put one or two metres of wire into the middle of the BNC socket of **CH1**; a probe with nothing but a wire at its tip works as well. For FM radio 75 cm is the right length. Set the probe's switch to **1X** and Probe in the CH1 menu to the
same, because at 10X only a tenth of the voltage arrives.

* Hang the wire at a window, away from the scope, its mains cable, the PC and LED lamps. They all make noise.
* For long, medium and shortwave take as much wire as you can, and connect the scope's ground to something that is earthed.
* **Never connect an antenna outside during a thunderstorm**, and never connect the output of a transmitter: 5 W of a hand-held radio would be 16 V into 50 Ω, and more on the 1 MΩ input.

## The first station, step by step

1. Connect the antenna to CH1. Press **Utility**, then **Apps**, go to page 2 with the key under the menu, then press **SDR**. `Starting…` stands on the screen for a moment. Other screens of dsomod that use the channels close.
2. The pill at the top right says **INPUT** while the scope chooses V/div and looks at everything up to 500 MHz, then **SCAN** while it looks for the stations of the band.
3. The first time it opens the **FM Radio** band and goes to the strongest station. If the band is another one, press **F1** (Band) until **FM Radio** is marked, or turn **V0** while the list is open.
4. The pill says **LISTENING**. The green bar at the bottom shows how much of the piece has been read. At the bottom left is the channel itself, at the bottom right the sound.
5. Now [open the web page and press Play](#hearing-it-the-web-page).
6. After one to three pieces the station's name stands at the top right, after some more its radio text under the frequency.

Push **Auto** at any time to go to the strongest station again, and turn the **trigger level** knob to go to the next one. On FM radio both leave out a station that did not come through in Gapless, for ten minutes; tuning to it by hand always works.

## Gapless, step by step

1. [Open the receiver](#the-first-station-step-by-step) and choose the band with **F1**, for example **FM Radio** or **Medium Wave**.
2. Press **Auto** for the strongest station, or tune with **V0**.
3. Go to page 3 of the menu with the key under it and press **F1** (Pieces) until **Gapless** is marked. The list closes by itself after a few seconds.
4. The scope switches to roll mode by itself; on the other bands than FM radio it looks at the spectrum once more before that. After one to two seconds **gapless** stands over the picture of the sound at the bottom right.
5. On the web page click **Play**. The sound starts 1.5 seconds late, on purpose: that time covers a piece that comes late over WiFi. From then on it goes on without a break.
   The page has the same setting: **Pieces → Gapless**.
   On FM radio another station is there after about a second (at GEN OUT and on the web page one to one and a half later). If it is not heard at the rate that was [chosen for it](#fm-radio-the-map-of-the-band), the receiver tries one more. If it is heard at neither, it goes on in pieces and [says so](#fm-radio-without-gaps).
   After an update of dsomod load the page again (**F5**): the part that fills in what is missing is in the page.
6. To go back, choose **Auto** or **Long** under Pieces. Tuning to another station or closing the receiver ends roll mode too; the scope's own time base comes back.

What is different meanwhile:

* The upper spectrum and its waterfall stand still, because the scope cannot record them while it streams. They are taken anew each time you tune. The picture of the channel goes on, on FM radio only every 20 seconds: the processor is needed for the sound.
* On FM radio the card at the bottom right has no picture of the sound, for the same reason. It says in words how it goes: `Gapless`, then `all of the sound is received` or, for example, `48 % received, the web page fills in the rest`, and `no gaps so far` or how many there were.
* `gapless, 3 gaps` means that three times something was lost. One gap is about a hundredth of a second. After four gaps within a quarter of a minute, or when the processor is busy for more than 80 %, the receiver halves the rate by itself (from at most 1.6 MSa/s down to 200 kSa/s at the lowest). FM radio's fast stream goes down in steps of 5 % from 10.4 to 7 MSa/s when there are four gaps within six seconds.
* A lower rate lets [more other stations fall onto yours](#which-rate). If a station is clear with Clean and has whistles or a second voice with Gapless, it cannot be had without gaps at that place on the band.

| Message | What it means |
|---|---|
| `In pieces: this station needs a tuned antenna for Gapless (now -3 dB, 4 needed)` | You are on FM radio, and at every rate that can be used without gaps the other stations together are about as strong as this one, or stronger. It goes on in pieces and looks again: after half a minute if the spectrum said so, after five if the sound did ([what helps](#fm-radio-without-gaps)) |
| `Gapless did not start: Pieces is Long for now (…)` | dsomod's part in the scope's program did not answer. Restart the scope and choose Gapless again |
| `Gapless stopped: the scope's processor could not keep up. Pieces is Long for now` | Not even the lowest rate went through. Close other things that work in the background (web pages, the logger), then choose Gapless again |

### FM radio without gaps

Gapless can read up to 10.4 million samples a second. The FM band is 20 MHz wide, so at that rate it lies [about four times over itself](#which-rate), and a station is heard as long as it is stronger than all that lies on top of it. For most stations a higher rate is better: up to 27.8 million, faster than the wire, with [short holes](#fm-radio-short-holes) or [longer parts left out](#fm-radio-with-parts-left-out). The receiver takes what should sound best.

What to expect with about a metre of plain wire and a full band (measured on a real DSO2D15):

| How strong it is over the rest | How it sounds |
|---|---|
| 10 dB and more | no ticks. With all of the sound received it is clean; with parts left out the low tones are, and the high ones are rough, the more the less is received; with short holes only very loud high tones are rough |
| 7 to 10 dB | now and then a tick; at 7 dB about 60 a second (calculated) |
| 4 to 7 dB | noise and ticks all the time; speech can be understood |
| under 4 dB | not heard: it goes on in pieces |

How strong a station is changes with the place of the wire and with who stands next to it: one of them had 7.6 dB and ten minutes later 3.8. So move the wire first. If that does not help, the other stations have to go **before** they reach the scope. Three ways:

* **A tuned loop antenna**, the ring below: antenna and filter in one. By calculation, on the spectrum of a full FM band measured with a real scope, a ring of quality 20 brings 20 of the band's 30 strongest stations over 4 dB, one of 30 brings 28, one of 50 all of them (without it: 7). A ring as below should reach 50 easily. **Nobody has built it yet.**
* **A signal that is alone**, for example a small FM transmitter next to the probe.
* **The 10.7 MHz intermediate frequency** of an old FM radio, behind its filter: tune to 10.7 MHz in the band **Free**, mode **WFM**. Not tried either.

The loop, step by step:

1. Bend a ring of about 10 cm across from bare or enamelled copper wire of 2 to 3 mm. Leave a gap of 1 cm between its ends.
2. Solder a small **trimmer capacitor of 3 to 20 pF** across the gap (one with air between its plates is best). Short, thick joints: every bit of resistance makes the ring less sharp.
3. Bend a second ring of about 2 cm from thin wire. Its two ends go to the probe (switch on **1X**): one to the tip, one to the ground clip. The two rings must not touch.
4. Hang the small ring inside the large one, at its edge. Closer gives more signal but makes the filter less sharp.
5. Connect the probe to **CH1**. Open **SDR**, band **FM Radio**, tune to the station and leave **Pieces** on **Auto** for now.
6. Turn the trimmer slowly, with a plastic or wooden tool (metal and your hand detune it), until the **dBm** number at the top is highest.
7. Page 3 → **F1** (**Pieces**) → **Gapless**. The scope measures the input again and starts if the station stands out. If not, the line at the bottom says how much it has, for example `now +2 dB, 4 needed`. Turn the trimmer a little further, move the small ring away, and choose **Gapless** once more. It also tries by itself about every 30 seconds.
8. For another station turn the trimmer again.

Meanwhile there is no station name (RDS), the sound goes up to 13 kHz and is mono.

## The screen

* **At the top:** the frequency, under it the mode, the bandwidth and the step of the knob. At the right the strength in dBm, how far the station is above the noise, the name of the station and what it plays. Under them the radio text and the station's clock.
  Letters that the screen's font does not have are shown without their marks (`Şarkı` is `Sarki`); the web page has them all. `…` is a part of the text that has not come yet.
* **The spectrum** around the frequency. The band in the middle is the channel, the small triangles at the top are the stations of the list. Under it runs the waterfall: the newest line is at the top.
* **Channel:** the spectrum of the last piece, close up, and its waterfall from the piece's start (top) to its end.
* **Sound:** the loudness over the piece. It is grey when the squelch is shut.
* **The bar** shows how far the next piece has been read, and the line under it says what to do.

The pills at the top: **CH1** or **CH2** is the input, **WEB** means that a web page is playing the sound, **GEN OUT** that it comes out of the generator, **REC** how much has been saved, and the last one what it is doing (INPUT, SCAN, SPECTRUM, LISTENING, QUIET).

## Keys and knobs

| Key or knob | What it does |
|---|---|
| **V0** (the knob beside the screen) | one step up or down; faster when you turn faster. In an open list: the next entry |
| push V0 | onto the band's nearest channel; closes an open list |
| **Horizontal position** | a tenth of a step, for a station between the channels or a side band that sounds like Donald Duck |
| push Horizontal position | onto the nearest channel |
| **Trigger level** | the next or the previous station of the list |
| push Trigger level, or **Auto** | the strongest station |
| **Time base** (T/DIV) | span: how wide the spectrum is |
| push Time base | the band's usual span |
| **Run/Stop** | Listen on or off. Off, the spectrum and the waterfall run live, several a second |
| **Save** | starts and ends saving the sound to the USB stick |
| **CH1**, **CH2** | which input the antenna is at |
| **F1** to **F5** | the menu beside the screen; again: the next entry of its list |
| the key under the menu | the next page |
| **Menu** | closes an open list, then the receiver |

With a [USB mouse](USB_INPUT.md#mouse): click a station's triangle or any place in the spectrum to tune there, turn the wheel over the spectrum for the span, click the menu, the mode, the bandwidth or the step. The right button is Menu.

### The menu

| Item | What it does |
|---|---|
| **Band** | [the bands](#what-it-can-receive). Band and mode change together, with the usual bandwidth and step |
| **Part** | Shortwave and Amateur: which part of the band |
| **Mode** | **WFM** FM radio; **NFM** narrow FM (amateurs on 2 m, CB, ships); **AM**; **USB**, **LSB** the two side bands; **CW** Morse code, heard as a tone of 700 Hz |
| **Bandwidth** | how wide the channel is. Narrower: less noise and fewer neighbours, but a duller sound |
| **Step** | of the V0 knob |
| **Listen** | Off: only the spectrum, live |
| **Gen Sound** | the sound at the generator's socket too, 0.1 to 2 Vpp, or Off ([step by step](#sound-at-gen-out)). DSO2D models |
| **Strongest** | goes to the strongest station; looks for the stations first when the list is empty |
| **Pieces** | **Auto**; **Long**: longer pieces that may have more noise; **Clean**: shorter ones with as little as possible from other stations; **Smooth**: the largest share of the time heard, at a lower rate, so much less clean, and without RDS ([why](#which-rate)); **Gapless**: no gaps; WFM where the station stands out, else it stays in pieces ([step by step](#gapless-step-by-step)) |
| **Squelch** | no sound as long as the station is weaker than this above the noise. For radio traffic with breaks: 6 or 10 dB |
| **Save Sound** | On: every piece goes into a WAV file on the USB stick, one file per frequency |
| **Span** | how wide the spectrum is, 50 kHz to 200 MHz |
| **Input** | CH1 or CH2 |
| **Range** | Auto, or a fixed V/div. Fix it when a strong transmitter comes and goes |
| **De-emphasis** | WFM only: 50 µs for Europe and most of the world, 75 µs for America and Korea |
| **Close** | closes the receiver and puts back all settings of the scope |

The settings are kept in `/etc/dsomod/sdr.conf`.

## Hearing it: the web page

1. The scope needs a network, see [first steps](../README.md#first-steps). Open its web page and log in.
2. Click **SDR** at the top. If the receiver is closed, click **Open the SDR on the scope**.
3. Click **Play**. The button becomes **Stop**, and the pill **WEB** appears on the scope's screen. Each piece plays as soon as it is there; between them it is quiet. With [Gapless](#gapless-step-by-step) they follow each other without a break.
4. **Fill the gaps** (not with Gapless) repeats the last piece until the next one comes. For a song this sounds like a jumping record, but a short piece of speech is easier to understand when you hear it several times.
5. Set the **Volume**. The sound of weak and strong stations is already about equally loud.
6. **.wav** saves everything that this page has played since **Play** in one file, without the gaps.

To tune, type a frequency into the large number and press Enter (`98.1`, `1008k`, `14.074M`; a number under 1000 alone means MHz), click a station under the spectrum, click into the spectrum, or turn the mouse wheel over it for the span. The
settings at the right are those of the scope's menu.

| What you see | What it means |
|---|---|
| `SDR: phoenix's SCPI hook is not running` | dsomod's part in the scope's program has not started. Restart the scope |
| `SDR: no freq ...` | The frequency is not a number or not between 5 kHz and 250 MHz |
| Play is grey | The receiver is closed: click **Open the SDR on the scope** |
| Nothing is heard, but pieces are counted | The volume of the page, the browser tab or the PC; a browser may also mute a page until you click something |
| `Squelch: too weak to open` | The station is weaker than Squelch asks. Choose Off |

### Sound at GEN OUT

The scope has no loudspeaker, but the models with a signal generator (DSO2D10, DSO2D15) have an output that can play: **Gen Sound** sends the sound to the **GEN OUT** socket, in mono, with or without a web page.

You need: headphones or an amplifier (active PC speakers, a stereo's AUX input), and a way from the BNC socket to its plug, for example a BNC to RCA adapter, or the BNC cable with two clips.

1. Turn the volume of the headphones or the amplifier **down**.
2. Connect the BNC's middle contact to the plug's tip (for both ears: to its tip and its middle ring), and the BNC's outside to the plug's long sleeve. Do not connect a loudspeaker without an amplifier: the output is too weak for it.
3. Open the receiver and tune to a station that you can hear on the web page or see in the list.
4. Go to page 2 of the menu with the key under it and press **F2** (Gen Sound). The list opens; press F2 again until the voltage is marked: **0.2 Vpp** for headphones, **0.5** or **1 Vpp** for an amplifier. It closes by itself.
5. **GEN OUT** appears at the top right of the screen, and the line at the bottom says `The sound is at GEN OUT, up to 0.5 Vpp: headphones or an amplifier`. It appears when the generator plays; until then, for up to a few seconds, the line says `Gen Sound: the generator is being set, a few seconds…`.
6. Turn the volume up slowly.
7. For sound without breaks choose **Pieces → Gapless** (page 3, F1). In pieces it plays each piece once and is silent until the next.

To end it choose **Off**. The generator then has its earlier wave, frequency, voltage, offset and burst settings back, and it is on again if it was on. The same happens when the receiver is closed, and also if its program dies.

* While Gen Sound is on, the generator belongs to the receiver: what you set in the Wave Gen menu is overwritten.
* The voltage is the largest the sound can reach, from peak to peak, with nothing connected. Headphones make it less.
* The sound comes 1.1 seconds late in Gapless, so that a piece that takes longer leaves no hole.
* The option stays on for the next time, as the other settings do.

| Message | What it means |
|---|---|
| `Gen Sound: this scope has no signal generator` | phoenix did not answer the generator's commands: a model without a D in its name |
| `Gen Sound: the generator is being set, a few seconds…` | Nothing to do: the scope's program sets its generator one to three seconds after it was asked |
| `Gen Sound: the generator did not start (dsomod report tells why)` | dsomod's part in the scope's program could not take it over. Choose Off, then the voltage again. If it stays so, restart the scope |

[How the generator plays sound](#sound-out-of-the-generator)

## Messages on the scope

| Message | What to do |
|---|---|
| `Looking for stations…` | Nothing: it takes a second or two |
| `No station found in this band` | A longer wire, another place, another time of day (medium wave at night). Tune by hand with V0: the list only has stations that stand out from the noise |
| `Waiting for the first piece of sound…` | Nothing: the bar shows how far it is |
| `Only noise here. Auto goes to the strongest station, the Level knob to the next one` | There is no station at this frequency, or it is too weak |
| `The input is too strong: choose a larger Range or a shorter antenna` | With Range on Auto it is set by itself after a moment. It stays when a fixed Range is too small |
| `Squelch: too weak to open` | Squelch: Off, or wait for someone to talk |
| `Listen is off: press Run/Stop to hear this station` | Press Run/Stop |
| `To hear it: the scope's web page, SDR, Play. Or Gen Sound: at GEN OUT` | [Hearing it](#hearing-it-the-web-page), [Sound at GEN OUT](#sound-at-gen-out) |
| `Save Sound: no USB stick` | Put a FAT32 stick into the front port |
| `Save Sound is off: the USB stick did not take it` | The stick is full or write-protected |
| `Save Sound is off: the USB stick was pulled out` | What was saved up to then is on it. Plug it in again and turn Save Sound on: the next pieces go to a new file |
| `Saved to dsomod_103.600MHz_001.wav` | The file is closed and on the stick |
| `This frequency cannot be received` | Other stations fall onto this one at every rate. Choose Pieces → Long, or a narrower bandwidth |
| `This bandwidth is too wide` | Choose a narrower one |

If a station sounds noisy although it is strong: Pieces → **Clean**. If FM radio crackles on loud passages: Bandwidth 250 kHz. If speech on a side band is too high or too low: turn the Horizontal position knob.

## How it works

### Why there are gaps

A radio has a tuner in front of its converter that takes one station out and brings it down to a low frequency. The scope has none: its converter gets the whole range at once. To keep the stations of the FM band apart it has to run at
10 million samples a second at least ([why](#which-rate)). Getting them out of the FPGA's memory is slower than that, so the receiver works like the normal screen: the FPGA fills its memory, up to 8 million samples, then they are read, then the next ones are taken. What is on the air meanwhile is not recorded anywhere.

| On the way | Million samples a second |
|---|---|
| Into the FPGA's memory | up to 250 |
| Needed for an FM station | 10 to 30 |
| The wire between the FPGA and the processor at its best: one line, 100 MHz | 12.5 |
| What comes over it, by DMA | about 8 |
| With the station picked out of them on the way | about 6 |

(The last two measured on a real DSO2D15, [with the DMA](SPECTRUM_ARCHITECTURE.md#100-mhz-and-dma) and [the faster mixer](SPECTRUM_ARCHITECTURE.md#the-mixer); before them 3.3 and 1.8.) The processor is the limit now, all of the time: for a piece of 0.9 s of sound, about 1 s goes into reading and mixing, 0.35 s into the demodulator (0.47 s with RDS; measured with a made-up station), and the rest into the screen and phoenix. The wire alone is too slow for the rate that every station needs, so no program can close these gaps, and neither can one in the browser: the sound that is missing was never taken. A station that stands out at 10 MSa/s is another matter: [Gapless](#fm-radio-the-fast-stream). Shortwave and medium wave need less, but there too the memory is either filled or read.

On that scope a piece of 7 million samples comes every 2.05 s (2.8 s before the faster mixer, 5.3 s before the DMA): 0.9 s of sound with **Pieces → Long** at 7.8 MSa/s, 0.6 s at 13 MSa/s, 0.26 s at 31 MSa/s. With phoenix's way of reading and the first version of the arithmetic it was about 9 s, by calculation. What was gained: the memory is [read without the kernel's stops](SPECTRUM_ARCHITECTURE.md#faster-records),
the mixer's table lies in the order it is used (16 KB read in strides did not fit the processor's cache), the filters use the processor's multiply-and-add for halves of words ([`fir16.h`](../workspace/custom_fw/src/dsomod/fir16.h)), and the mixer keeps its sums in registers and its second stage in 32 bits ([`ddc.h`](../workspace/custom_fw/src/dsomod/ddc.h)).

### Gapless: the ring in roll mode

In roll mode the FPGA goes on writing its ring of 80 KB while it is read. phoenix uses that at 2,500 samples a second. With a divider of our own it also works much faster. Tried on a real DSO2D15 (2026-12-20), before it became part of the app:

| Rate | Came through in 3 s | Fullest the ring got |
|---|---|---|
| 1.0 MSa/s | all of it | 40 % |
| 1.5 MSa/s | all of it | 57 % |
| 2.0 MSa/s | 1.8 million a second | overrun |
| 2.5 MSa/s | 1.9 million a second | overrun |

So 1.5 MSa/s can be had without a gap, for a third of the processor. That was read by the processor at 50 MHz. Gapless uses the DMA at 100 MHz, 16,000 samples at a time, and mixes one piece while the next one flies: 25 to 28 % at 1.55 MSa/s on a real scope (45 % when it woke up for every 4,000). The FPGA's long memory is of no use here: it is not written in roll mode, and [while a normal capture runs it cannot be read](FPGA_INTERFACE.md#reading-while-the-fpga-writes).

How **Pieces → Gapless** does it:

1. The receiver chooses a divider of 250 MHz for a rate between a quarter of the highest one and the highest one (1.6 MSa/s), where the least falls onto the station (`sdr_gapless()`), and sends phoenix to roll mode.
2. A thread of its own in phoenix ([`proll.c`](../workspace/custom_fw/src/dsomod/proll.c)) writes that divider to the FPGA and reads the ring as it is written, at real-time priority: at 1.5 MSa/s the ring holds 55 ms. It mixes the station down on the way and leaves the pairs in a ring in shared memory, with room for ten seconds and more.
3. The receiver takes half a second to a second out of it at a time. What the filters, the mixer's phase, the de-emphasis and the volume need from the piece before is kept (`sdr_cont_t` in [`sdr.h`](../workspace/custom_fw/src/dsomod/sdr.h)), so the sound of two pieces fits together to the sample.
4. The web page fetches every piece in order and starts each one exactly where the last one ends.

FM radio has a demodulator of its own in a stream (`fm_lite()` in [`sdr.c`](../workspace/custom_fw/src/dsomod/sdr.c)), since the usual one takes 54 % of a real scope's processor, and the ring's reader needs its share too. The light one takes 20 %: 250,000 pairs a second and not more, filters whose taps are the same from both ends, a phase out of two small tables,
and the reports from every 16th pair. Its own noise lies 47 dB under a loud tone. While it streams, phoenix makes 3 captures a second in place of 57 (nobody sees them), only the parts of the screen that a new piece changes are drawn, and the receiver goes before the other programs.

For FM radio straight from a wire this is not enough. At 1.5 MSa/s the whole FM band folds into 0.75 MHz. By calculation, on the spectrum of a full FM band measured with this scope, the clearest station is then 6 dB **weaker** than all that lies on top of it, and software cannot take them apart afterwards. So FM radio has a faster stream.

### FM radio: the fast stream

At 10 MSa/s the ring is full after 8 ms, and the wire gives 12 MB a second at most. What it took, each measured on a real DSO2D15:

1. **Long pieces.** The DMA fetches a third of the ring at a time (27 KB, seven pages of memory in a row) instead of 4 KB. The wire is busy 90 % of the time, and the reader wakes up 370 times a second instead of 2,500. At 100 MHz the first two bytes of a piece come wrong, so the first eight are read once more by the processor.
2. **A mixer that takes eight samples at once** ([`ddcw.h`](../workspace/custom_fw/src/dsomod/ddcw.h)): 18 to 19 ns a sample with its second stage, against 60 to 74 with the usual one. Its table repeats after 512 samples at most, so it can only sit within a few hundred Hz of a station; the demodulator takes the rest out.
3. **Nobody may hold up the reader for more than 4 ms.** phoenix's threads share the FPGA's port: who has it is lent the reader's priority until it is done, and the reader lets them in between two pieces (without that, phoenix's main thread stood still for a minute). The web server sends three packets at a time while the receiver runs: a piece of sound in one go kept the kernel's network code busy for up to 10 ms, and nothing else ran.
4. **phoenix keeps its hands off the rate.** A second after it went to roll mode it writes its own sample rate into the FPGA, at 1 ms/div 12.5 MSa/s, more than can be read. The receiver's rate goes out in its place ([`pdeep.c`](../workspace/custom_fw/src/dsomod/pdeep.c)).
5. **Less of everything else.** phoenix makes a capture every two seconds and naps longer, the receiver draws only the card with the sound and the strength, every five seconds and in words, and the sound has 31,000 samples a second, enough for its 13 kHz.

The reader takes 36 to 41 % of the processor then, the demodulator about 18 %, and 9 % are left with a web page listening.

The spectrum tells which rate should be good for a station. That is not always so: what a strong neighbour has beside its own place counts for a weak station as well. So the first sounds decide, from how steady their strength is, and nothing of them is played before.
If the sound is not clean, the next best rate is tried, four at most, and the cleanest is kept (`try_next()` in [`sdr_job.c`](../workspace/custom_fw/src/dsomod/sdr_job.c)).

A signal that is already filtered needs none of this: for example the 10.7 MHz intermediate frequency of an FM radio, behind its ceramic filter.

### FM radio: with parts left out

At 10 MSa/s only the strongest stations stand out. At 13 to 28 MSa/s many more do, but that is more than the wire carries. So the receiver does not take all of it: it reads a **run** of 13,600 samples from the ring, leaves out what the FPGA writes meanwhile, and reads the next run. Each run lasts about half a millisecond, and the holes between them up to a millisecond.

| Rate | Of the sound received |
|---|---|
| 13.2 MSa/s (250 / 19) | 72 % |
| 15.6 | 58 % |
| 17.9 | 50 % |
| 20.8 | 44 % |
| 25.0 | 35 % |
| 27.8 (the highest that is used) | 30 to 32 % |

1. **The scope** knows to the sample where each run began, so the sound stays in step. Every run is demodulated by itself (`fm_runs()` in [`sdr.c`](../workspace/custom_fw/src/dsomod/sdr.c)): a sound sample is how far the phase went in 1/19,000 s, which takes the stereo pilot, the stereo signal and RDS out without a long filter. The length of the holes changes at random, so that no tone comes from their rhythm.
2. **The WAV file** of a piece says which of its samples are real ([the chunk `dsmd`](WEB_API.md#sdr-apisdr)); between them there are straight lines.
3. **The web page** fills the holes (`dFiller()` in [`web_index.html`](../workspace/custom_fw/src/dsomod/web_index.html)). It takes the sound as noise with a spectrum of its own, and learns that spectrum in turns: guess it, find the likeliest sound that goes through every real sample, take its spectrum, again. It works on 63 ms at a time and takes less than half of one core of a PC; a slower computer takes fewer turns.

**What it can do and what not.** With 74 % received, made-up speech comes out 26 dB clean, with 56 % 17 dB (straight lines: 14 and 5). With 35 %, on recordings of music and speech from the scope with holes cut into them: 11 dB over all, 12 to 13 below 1 kHz, 5 from 1 to 3 kHz, and only 2 to 3 above that. So the low tones and a voice come through, and high tones, cymbals and an s are rough. That is not a fault of the page: fewer samples arrive than such a sound has.

**Which rate is best** is therefore a balance (`sdr_clean()`): a higher one leaves more out, a lower one lets more stations fall onto this one. Below 10 dB FM **ticks**, because for a moment the others are stronger together and the phase slips by a turn. By calculation with music and with noise on top: none a second at 10 dB, 20 at 8, 60 at 7, 280 at 5. An ear forgives a tick much less than something missing in the high tones. The first version counted only the power of what is wrong and took 22.7 MSa/s for a station that had 8 dB there; it ticked. At 25 MSa/s the same station had 14 dB, with 35 % received in place of 40, and no ticks.

What a station of 5 dB in a whole stream had above 4 kHz was 13 to 16 dB more noise than at 9 dB with half of it left out, on a real DSO2D15. So parts left out are not only for the weak ones.

### FM radio: short holes

The holes above are long: in half a millisecond a sound does what it likes, and the web page has to guess. When the holes are shorter than what a sound can do in them, nothing has to be guessed. That is what the receiver does since 2026-12-22, when the kernel module `dsomod_ring.ko` is there (it comes with the network kernel's modules); without it, it goes on [as above](#fm-radio-with-parts-left-out).

At 25 MSa/s it reads **992 samples of every 2,560, about 9,800 times a second**. 40 µs are read, 62 µs are not.

1. **The module** ([`dsomod_ring.c`](../workspace/custom_fw/kernel/ring/dsomod_ring.c)) gets a list of up to 128 places in the ring. One DMA transfer takes the bytes of all of them, and the interrupt at the end of a read starts the next one. A program that started each read by itself would have to wake up 9,800 times a second.
2. **The reader** in phoenix's process (`hole_loop()` in [`proll.c`](../workspace/custom_fw/src/dsomod/proll.c)) mixes each run down and makes nine points of it, 3.8 µs apart ([`ddch.h`](../workspace/custom_fw/src/dsomod/ddch.h)). When something held it up, it reads shorter runs until it has caught up, so none is lost.
3. **The decoder** ([`fmh.c`](../workspace/custom_fw/src/dsomod/fmh.c)) knows from a run's points where the station's phase is and how fast it turns. Between two runs the phase goes on by an amount that is known but for whole turns, and how many of those there were follows from the speed before and after the hole. So the phase is followed through all holes, and with it the sound: 29,300 samples a second, all of them calculated from the signal. The stereo pilot and the stereo signal, which would look like sound in so short a run, are taken out by their place in the pilot's turn. RDS is not decoded this way.

**How good it is** (a record of a full FM band from a real DSO2D15, with every sample; from it only the runs were used, and the sound was compared with the one from all samples):

| Station | With parts left out, long holes | Short holes |
|---|---|---|
| the five clearest | 4 to 8 dB | 15, 23, 24, 25 and 32 dB |
| one with very loud high tones | about 4 dB | 4 dB |

**Loud high tones are its limit.** A cymbal or an s can turn the phase by more than a whole turn within a hole, and then nobody can tell which turn it was. The receiver counts how often that was not sure. Above a tenth it changes to runs **half as long, twice as often** (480 of 1,280 samples, 19,500 times a second), where a hole is 32 µs, looks whether that helped, and goes back if it did not, or when the music has become quiet. On made-up stations with loud high tones: 20 dB in place of 12, and 10 in place of 7. On a real DSO2D15 at one very loud station: 12 to 18 % not sure in place of 27. It only does so when a quarter of the processor is idle: with the sound at GEN OUT it is not, and on a real scope the sound then broke off every few seconds. Rough high tones are the smaller evil. If the sound breaks twice within half a minute all the same, it goes back at once and stays there.

### FM radio: the map of the band

A city's FM band has a station on nearly every second channel. The receiver used to look for stations in a coarse spectrum and listed those that stood out from the quiet channels. In a full band there are hardly any quiet ones, so most stations were missing, and after each change it took a new spectrum twice before it chose a rate.

Now **one record of 1.6 ms at 250 MSa/s** is the map for everything. It takes 0.8 s, when the receiver opens the FM band and whenever it looks for the stations again:

1. The hook in phoenix hands the record over at an eighth of its rate, in overlapping parts around the band and around what folds onto it. 96 spectra are averaged, with a line every 30.5 kHz. How strong a channel is comes out the same to within 0.7 dB from record to record.
2. **What a station is** (`sdr_band()` in [`sdr.c`](../workspace/custom_fw/src/dsomod/sdr.c)): a channel that is stronger than the ones beside it, 3 dB over the quietest four of the band, and 4 dB over everything that falls onto it at the best of the 24 rates that short holes can be read at. The last point is what counts in a full band: a strong station that others cover at every rate cannot be heard, a weaker one with a free rate can.
3. **The rate** for a station comes out of the same map, in about 0.15 s. No new spectrum is taken, and the scope does not leave roll mode: only the divider and the mixer change.

Measured on a real DSO2D15 with a plain wire (2026-12-23), a full band:

| | Before | With the map |
|---|---|---|
| Stations in the list | 22 | 62 to 69 |
| The new station's first sound is ready | 3 s after the change, up to 9 s when several rates were tried | 1.1 s (nine of ten within 1.4 s, the slowest 1.6 s) |

**Not each of them is a pleasure to hear.** All 64 of the list were tuned to, one after the other, for 2.3 s each: 55 came through, 44 of them with a signal-to-noise of 6 dB or more, 25 with 8 or more. The nine others are weak or disturbed at the place of the wire already, also in a record that nothing folds onto. The receiver tries one other rate, says so, and leaves them out with **Auto** and the knob.

The map is as old as the last look at the band. When the wire has moved, click **Look again** on the web page's tab SDR (in the box **Station**, next to **Strongest**); on the scope press **Close** on page 4 of the menu and open the receiver again. On the console it is `dsomod sdr do scan`.

### Which rate

Nothing in front of the converter keeps other frequencies out. At 50 MSa/s a station at 103.6 MHz shows up at 3.6 MHz, which is useful: a low rate makes the piece long. But every other station at the same distance from a multiple of 50 MHz shows up there too, together
with the noise of the whole input. A low rate means a long piece with more noise and the risk of a second station, a high rate a clean but short one.

So the receiver looks at the whole range up to 500 MHz once ("INPUT"), and then calculates for each rate what would fall onto the station. It takes the one with the most sound for the time that it costs, as long as the station stands far enough above the rest:
14 dB for FM, 12 dB for narrow FM, 18 dB for AM and the side bands, 10 dB for CW. **Pieces → Long** asks for 7 dB less, **Clean** for 10 dB more. **Smooth** asks for 11 dB less and takes the rate with the largest share of the time heard: on the spectrum of a full FM band measured with a real DSO2D15, by calculation, 28 to 33 % instead of 23 to 26 % with Long, with 3 to 5 dB more of other stations in it. Measured on a real DSO2D15 with a wire, the same station for 45 s each: Long took 7.8 MSa/s, 0.9 s of sound every 2.05 s (44 % heard), signal-to-noise 8.6 to 9.1 dB; Smooth took 5.2 MSa/s, 0.77 s every 1.5 s (51 % heard), 6.4 to 7.0 dB. Before the faster mixer it was 32 and 41 %. Below 15 MHz the scope's own 20 MHz filter is on, so that FM stations stay out of the shortwave.

**Rates between the scope's own.** The scope offers 125, 50, 25 and 10 MSa/s. In a full FM band that is not enough: a station at 100.4 MHz has the one at 99.6 MHz on top of it at 50, 25 and 10 MSa/s, and only 125 MSa/s were left, for pieces of 0.03 s. The FPGA divides 250 MHz by any whole number, so the receiver writes its own number just before
a capture starts (`pdeep_before()` in [`pdeep.c`](../workspace/custom_fw/src/dsomod/pdeep.c)). On the real scope that station came in at 250 / 8 = 31.25 MSa/s, 0.26 s a piece and every RDS block right, or with Long at 250 / 19 = 13.2 MSa/s, 0.6 s a piece with more noise. When the receiver closes, the scope's own number goes back in the same way.

The spectrum on the screen uses a rate that folds nothing, where there is one. A long record has 250 MSa/s at most, which is not enough above about 122 MHz. There the picture is made from a folded record as well, at the rate where the least falls into it, and turned round again (`sdr_look()`).

### From samples to sound

Everything runs in integers, because the processor has no floating point unit:

1. While the samples come out of the FPGA, the hook in phoenix mixes the station down to 0 Hz and keeps only a narrow band around it ([`pdeep.c`](../workspace/custom_fw/src/dsomod/pdeep.c), the same code as the spectrum's zoom). 8 million samples become a few hundred thousand pairs of 16 bits.
2. [`sdr.c`](../workspace/custom_fw/src/dsomod/sdr.c) corrects the rest of the frequency, filters the channel, and demodulates: FM with the angle between two pairs, AM with the length of each pair, the side bands by shifting them, so that only one remains.
3. A low-pass, de-emphasis for FM radio, the volume, and a WAV file of 16 bits at 8 to 42 kHz in `/tmp`. The last eight stay there.

### Station name and radio text

RDS is a slow data signal (1187.5 bits a second) inside every FM station, at 57 kHz above its sound. [`rds.c`](../workspace/custom_fw/src/dsomod/rds.c) decodes it from each piece by itself: it finds the clock and the carrier again every time, then the start of the blocks from their check bits.
A piece of 0.16 s has six blocks, one of 0.8 s has 35. The name needs four certain groups out of them, the radio text sixteen, so they fill up from piece to piece; `…` stands for what is missing. A block with a wrong symbol is repaired when one of the three weakest ones explains it.

On a PC with made-up stations every block is right at 15 dB over the noise, two of five are lost at 12 dB, and at 9 dB nothing comes, while the sound is still good there.

Decoded are the name, the radio text, the kind of programme, the traffic signs and the station's clock. Not decoded: the list of other frequencies, and TMC.

### Sound out of the generator

The generator repeats a table of 4096 points, at most as fast as it is told to: with 9.5 repetitions a second it is a converter for 39,000 samples a second. The table can be written while it is being played ([seen on a real scope](FPGA_INTERFACE.md#the-table-while-it-plays)), so `pgen.c` in phoenix writes the quarter that was played last, over and over. A quarter lasts 26 to 35 ms and there are 60 to 80 ms to replace it.

Nothing tells where in the table the generator is. So the start has to be exact: a burst "by hand" begins at the table's first point, and from then on the place is counted by the FPGA's own clock, which the stream from the ring shows as well. A burst has at most 65,536 repetitions, about two hours; before that, in a pause of the sound, a new one is started. Where no stream tells the clock (in pieces), that happens after a minute and a half.

Writing takes 0.33 ms for a quarter, about 1 % of the wire. It has one side effect: the FPGA cannot make its [small picture of a long record](FPGA_INTERFACE.md#the-small-picture-of-a-long-record) meanwhile, and phoenix waits for that for ever. Behind the receiver's screen nobody sees the picture, so it is left out there.

### Files and commands

| File | What it is |
|---|---|
| `/etc/dsomod/sdr.conf` | the settings and each band's frequency |
| `/tmp/dsomod-sdr.json` | what the receiver hears, for the web page ([`GET /api/sdr`](WEB_API.md#sdr-apisdr)) |
| `/tmp/dsomod-sdr-0.wav` to `-7.wav` | the last eight pieces |

```
dsomod sdr on                       open it (off: close it)
dsomod sdr status                   everything it knows, as JSON
dsomod sdr do best                  the strongest station; next, prev, scan
dsomod sdr set freq 102.6M          also: band fm (air, lw, mw, sw, ham, ...), part 49m, mode am, bw 10k, step 9k, span 5M,
                                    listen off, gen 0.5, pieces gapless, squelch 6, input ch2, range auto, deemph 75, save on
```

The job is a process of its own; phoenix goes on underneath. Before it changes anything it writes the scope's settings to `/tmp/dsomod-sdr.saved`, and a second process puts them back if the job dies. The generator's settings are in `/tmp/dsomod-sdr.gen` while Gen Sound is on.

## How it was tested

* **On a PC**, `make test-sdr`: stations made up in every mode, sampled as the scope does it at 10, 25 and 50 MSa/s, on both sides of a fold, with neighbours twice as strong. The tone in the sound is 44 to 60 dB above everything else. RDS: a whole name, text and clock from 24 pieces of 0.16 s at
  a weak signal, no wrong block in 146. Noise gives no station in 20 bands and no name. The screens are drawn in all ten themes.
* **Gapless on a PC**: AM, narrow FM and USB cut into pieces of all sizes give as many samples as in one go, and the tone is as clean (36, 44 and 44 dB, 0.2 dB less than in one go), also when the signal is scaled down in the middle.
* **Gapless in the emulator** (2026-12-21): AM at 1008 kHz, narrow FM at 145.5 MHz and USB at 14.2 MHz, one station at a time, at 500 to 790 kSa/s (the emulator has no DMA and is slower than a real scope). Six pieces put together: the tone is 34 to 36 dB above everything else, and at the joints it is no noisier than elsewhere.
  In the browser 44 pieces, 27 s, followed each other to the sample. With strong FM stations added to the AM one, the lower rate let one of them fall onto it, and it was clearly heard. Going back to Long, WFM and closing brought phoenix's own mode and settings back.
* **With recordings of a real scope** (2026-12-20), as said [at the top](#sdr-a-radio-receiver-in-the-scope).
* **In the emulator** (2026-12-20), with [made-up stations at CH1](../workspace/custom_fw/emu/suniv/README.md): FM with name and text, AM on medium wave and at 121.5 MHz, narrow FM at 145.5 MHz, LSB at 7.1 MHz, USB at 14.2 MHz and CW at 14.02 MHz were found by the station search at their frequency and gave the right tones.
  Squelch, the knobs, the menu, the web page with Play and Fill the gaps, and closing with every setting as before. Save Sound on a stick, also with the stick pulled out in the middle. A mouse: a click into the spectrum tunes, a click on a key opens its list.
* **On a real DSO2D15** (2026-12-20), CH1 at 1X with about a metre of wire, in a full FM band, with a station every 200 kHz: 19 to 22 FM stations in the list, at their frequencies; the name came after three to ten pieces; with the rate chosen by Auto nearly every RDS block was right (at three stations 40 of 41, 41 of 41 and 20 of 20).
  The web page had each piece within 0.1 s. After closing, all 32 settings that were compared were as before. Air band: one carrier; what it was is not known. Medium wave: only the hum of switching power supplies, 100 times a second, which the list shows as stations. Nothing on shortwave, CB and long wave with that wire.
* **Gapless on a real DSO2D15** (2026-12-21), a strong steady carrier at the input: narrow FM for more than a minute at 1.24 MSa/s, no gap, signal-to-noise 51 dB; USB at 1.16 and AM at 1.24 MSa/s, shorter, no gap; CW began at 683 kSa/s.
  The thread that reads the ring took 30 to 34 % of the processor, and with the rest of the receiver and phoenix nothing was left idle.
  A change of the mode first took about 14 s: phoenix leaves roll mode in its own time and then overwrites the time base and depth it was just sent. The receiver now notices that and sends them again: 2.2 to 2.8 s. Closing brought the time base, the mode and the sample rate back.
* **FM radio in Gapless** (2026-12-21). On a PC: the tone 47 to 48 dB above everything else, also between neighbours twice as strong; with another station 8 dB weaker on the same place 34 dB, as with the usual demodulator; in 147 pieces as in one go.
  In the emulator, one station alone: 27 pieces, 12.6 s, the tone 41 dB above the rest in every tenth of a second, no step at the joints. On a real DSO2D15 with a plain wire, told to go on although it is not enough: 1.55 MSa/s for 40 s without a gap, each piece fetched over WiFi in time; what is heard there is noise from the other stations, as calculated.
  Narrow FM and AM at 1.59 MSa/s: no gap in 17 s each.
* **FM radio in the fast stream** (2026-12-21). On a PC: the tone 45 to 50 dB above everything else at dividers 24 to 30, as clean as with the usual mixer, 37 dB with another station 9 dB weaker on the same place. On a real DSO2D15 the assembly gives the same numbers as the C in 3,348 runs.
  With about a metre of wire, a full FM band, and a program that takes every piece from the web page as a browser does: 39 s and 95 s without a gap at 10 MSa/s, 99 % of the time heard, signal-to-noise 10 dB (before the changes above: a gap every 6 s). The same station in one record of 0.8 s at 10 MSa/s: also 10 dB, and 21 to 32 of 35 RDS blocks right, so what is heard is the station.
  At four more places of the band the sound went on without gaps at 5 to 7 dB; weaker stations stayed in pieces by themselves. Nobody has listened to it by ear for this text; the sound was judged by numbers.
* **FM radio with parts left out** (2026-12-21). On a PC: a tone is 42 to 49 dB above the rest within the runs at 13.9 to 31.3 MSa/s, and in step to a thousandth of a turn over all of them. On a real DSO2D15 with about a metre of wire and a full band: 22 stations went on without a gap, 13 to 14 s each, where five did before; eight stayed in pieces by themselves. One of them at 25 MSa/s for 74 s: no gap, 35 % received, signal-to-noise 14 dB.
  The owner listened to that one: at 22.7 MSa/s it ticked and jumped. The ticks were in the signal, which had 8 dB there; how the rate is chosen was changed for that. The way of filling in was made better the same day, by 2.5 dB on recordings.
  The reader takes 53 to 55 % of the processor, the demodulator 19 to 21 %, and with a web page listening 1 to 8 % are left idle.
* **FM radio with short holes** (2026-12-22). On a PC: a tone is 43 to 52 dB above the rest at 8 to 25 MSa/s; with noise, with runs that were cut short, and with runs that were lost it goes on in step (`make test-sdr`).
  On a real DSO2D15 with a plain wire at 25 MSa/s: no run lost in 20 s but for one moment, both with 9,800 and with 19,500 runs a second. The processor is as busy as with parts left out (82 to 84 %): the reader takes less and the decoder more. The reader's first version lost 1 to 14 % of the runs, because it sometimes finished its arithmetic before it started the next list; now a list never waits for that.
* **Sound at GEN OUT** (2026-12-23). On a PC (`gen_host`, part of `make test-sdr`) a model of the generator plays what the thread writes: 15 minutes with clocks 80 ppm apart, 5 minutes with hold-ups of 45 ms, and 40 separate pieces came out sample for sample, whole and in order.
  On a real DSO2D15 it played FM radio in Gapless for minutes with no quarter too late and no gap in the stream, and in pieces through 30 changes between the two. Switching it off and killing the receiver's program both brought the generator's ten settings back. That was judged by the program's own numbers: nobody has reported yet how it sounds.
* **Not tried yet:** a loop antenna, a better antenna, speech on the air band, amateur stations, Save Sound on a real scope.
