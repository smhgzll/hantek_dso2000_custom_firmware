# RTL-SDR: a radio stick at the scope's USB port

**Utility → Apps → RTL-SDR** is the [radio receiver](SDR.md) with another source: an RTL-SDR stick at the front USB port in place of a wire at CH1. The screen, the knobs, the web page and the sound at GEN OUT are the same.

| | SDR (a wire at CH1) | RTL-SDR (the stick) |
|---|---|---|
| Range | 5 kHz to 250 MHz | 24 to 1766 MHz |
| FM radio | with [holes that are calculated](SDR.md#fm-radio-short-holes), or in pieces | every sample is there: no holes, no pieces |
| Weak stations | the input is made for volts | an amplifier and a tuner in the stick |
| Below 24 MHz (short, medium, long wave) | yes | no |
| The scope's channels | are used | are free, but the screen is the radio's |
| Costs | nothing | a stick, about 10 to 40 € |

> [!NOTE]
> **Status: runs on a real DSO2D15 since 2026-12-23, with one stick.** FM radio plays there at GEN OUT without a gap ([the figures](#how-it-was-tested)). The other bands and modes were only tried in the emulator.

> [!IMPORTANT]
> What you may listen to depends on the country you are in. Broadcasts and radio amateurs are for everybody. In many countries it is not allowed to listen to the radio of ships, planes, the police or companies, or to tell others what you heard.

## Which sticks work

Sticks with an **RTL2832U** and one of the tuners **R820T, R820T2, R860 or R828D**. Nearly all that are sold as "RTL-SDR" are of this kind; Linux shows them as `0bda:2838` or `0bda:2832`, and about forty other names are known as well.

* **Other tuners** (E4000, FC0012, FC0013, FC2580) do not work: `This stick has a tuner that dsomod does not know (R820T, R820T2 and R828D work)`.
* **Not tried:** any other stick than one `0bda:2838` with an R820T. The additions of the RTL-SDR Blog V4 (short wave through an upconverter) are not supported.
* Airspy, HackRF, SDRplay and others are different devices.

## Plug it in

The scope has one USB port at the front, and WiFi adapters use it too.

1. Take the WiFi adapter out.
2. Connect the antenna to the stick, then put the stick into the scope's **front** USB port.
3. Open **Utility → Apps → RTL-SDR** ([the first station](#the-first-station)).
4. The web page is not reachable meanwhile. Listen at [GEN OUT](SDR.md#sound-at-gen-out) (DSO2D models), or look at the spectrum, the station's name and its texts on the scope.
5. Afterwards take the stick out and put the WiFi adapter back. It connects by itself, as after a start.

**With a hub, the stick and WiFi together:** put both into a USB hub with its own power supply, any sockets, and the hub's cable into the front port. The web page stays reachable, and you can listen there too. This was done on a real DSO2D15 with an AR9271 WiFi adapter and a 7-port hub. It takes dsomod's network kernel and dsomod 0.16.0 or later, which loads a [module for the hub](#a-hub-at-the-scopes-port) at each start; with older versions the adapter does not work behind such a hub.

![The hub on the bench: WiFi adapter, the receiver of a wireless keyboard and the stick; the scope above it plays FM radio](../gallery/dso2d15-usb-hub.jpeg)

**A keyboard or a mouse in the same hub** works too: 0.16.0 [makes room for it](#a-hub-at-the-scopes-port). A wireless keyboard's receiver, the WiFi adapter and the stick ran together on a real scope.

**Close the web page's tab Scope while you listen.** The picture of the scope's screen that it shows takes about 18 % of the scope's processor all the time. The radio then has nothing in reserve: the sound had three short gaps in five and a half minutes. Without it 20 % of the processor were free. The page's other tabs do not fetch that picture.

**After the scope was switched off or restarted with the stick in a powered hub**, the screen says `The RTL-SDR stick has stuck: take it out and put it in again`. Do that once: take the stick out of the hub, wait two seconds, put it in again. The hub had kept it under power, and the scope's start does [what makes it stick](#how-it-works).

The stick may be plugged in before or after the screen is opened. When it is pulled out the screen says so and goes on by itself when it is back.

## The antenna

* The small antenna that comes with most sticks is enough for FM radio near a window. Pull it out to 75 cm for FM radio, to about 50 cm for 145 MHz, 17 cm for 433 MHz and 8 cm for 868 MHz.
* Keep it away from the scope: [the scope's own display makes noise](DISPLAY_OFF.md) around 100 and 133 MHz. An extension cable for the stick, or two metres of antenna cable, are better than the stick right at the port.
* **Never connect an antenna outside during a thunderstorm**, and never a transmitter to the stick. It takes far less than the scope's input does: a hand-held radio beside the antenna can destroy it.

## The first station

1. Press **Utility**, then **Apps**, then the page button under the menu until the top shows page 2, then the button next to **RTL-SDR** (F3). `Starting…` stands on the screen for a moment.
2. The title says **RTL-SDR**. The pill at the top right says **GAIN** while the stick is started, then **SCAN**, and at the bottom stands `Looking for stations… 40 %`. The FM band takes about two seconds.
3. It opens the band it had last time, the first time **FM Radio**, and goes to the strongest station. The pill says **LISTENING**.
4. After about a second the station's name stands at the top right, and after some more its radio text under the frequency.
5. To hear it: **page 2, F2 (Gen Sound)** with headphones or an amplifier at GEN OUT ([how to connect them](guides/sdr.md#without-a-pc-headphones-at-gen-out)), or **Play** on the [web page](SDR.md#hearing-it-the-web-page), if the scope has a network some other way than over the front port. A note says so as long as nobody listens.
6. Turn the **trigger level** knob for the next station, **V0** for one step.
7. **F5** on page 3 (**Close**), or the **Menu** key with no list open, closes it. The scope was stopped meanwhile and goes on as before.

If the screen says `No RTL-SDR stick at the USB port: plug it in, it is found by itself`, look at [the messages](#messages).

## The bands

| Band | Range | Starts with |
|---|---|---|
| Free | 24 to 1766 MHz | NFM, 12.5 kHz |
| CB Radio | 26.965 to 27.405 MHz | NFM; some use AM: set Mode |
| Amateur | 28 to 1300 MHz, six parts (10, 6, 2 m, 70, 23 cm …) | the usual mode of each part |
| PMR 446 | 446.0 to 446.2 MHz | NFM, 12.5 kHz steps |
| 433 MHz | 433.05 to 434.79 MHz | NFM: sensors, remote controls, small radios |
| 868 MHz | 863 to 870 MHz | NFM: sensors, alarm systems |
| Air Band UHF | 225 to 400 MHz | AM, 25 kHz steps |
| FM Radio | 87.5 to 108 MHz | WFM with RDS |
| Air Band | 118 to 137 MHz | AM, 8.33 kHz steps |
| Weather Sat | 137 to 138 MHz | NFM, 40 kHz |
| Marine | 156 to 162.025 MHz | NFM, 25 kHz steps |

The ranges are those of Europe. With **Free** you can go anywhere from 24 to 1766 MHz. Digital speech (DMR, TETRA), data and pictures are seen in the spectrum but not decoded.

## The menu

| Page | F1 | F2 | F3 | F4 | F5 |
|---|---|---|---|---|---|
| 1 | Band | Part (Amateur) | Mode | Bandwidth | Step |
| 2 | Listen | Gen Sound | Auto | Squelch | Save Sound |
| 3 | **Gain** | Span | De-emphasis (FM radio) | | Close |

Pages 1 and 2 are [the receiver's](SDR.md#the-menu). There is no Pieces, Input and Range: the stick has no use for them.

* **Gain** is the stick's amplifier. **Auto** starts at 40 dB, goes down as soon as the stick's converter is overdriven, and up when nearly nothing arrives. Choose a fixed value, `0.0 dB` to `49.6 dB`, when a strong station nearby makes others appear all over the band: less gain helps there.
* **Span** goes up to 20 MHz. A spectrum wider than 750 kHz is put together from steps of 750 kHz, about 60 ms each: 20 MHz take 1.7 s. While you listen only the 750 kHz around the station are live; the rest is as it was when you tuned. With **Listen** off all of it is renewed again and again.
* **Save Sound** writes to a USB stick, and that needs the port too: not possible while the RTL-SDR stick is in.
* The levels are dB under the largest signal the stick can take, less the gain. They are good for comparing, not for measuring: a stick is not calibrated.

### If all stations are a bit beside their frequency

The crystal of a cheap stick can be off by up to 100 ppm: 10 kHz at 100 MHz, 43 kHz at 433 MHz. Sticks with "TCXO" on the case are within 1 or 2.

1. Tune to a strong FM station. Under **Correction, ppm** the web page says what is right: `This station is 2600 Hz too high: -26 would be right.` Type that number in. It is kept.
2. Without the page: `dsomod rtl status` on the scope's console shows `offset`, how many Hz the station is too high. Divide it by the frequency in MHz (2600 Hz at 100 MHz: 26), take the other sign, and add what is set already: `dsomod rtl set ppm -26`.

## Messages

| Message | What it means |
|---|---|
| `No RTL-SDR stick at the USB port: plug it in, it is found by itself` | Nothing the scope knows is there. Is it the **front** port? Take the stick out, wait two seconds, put it in again |
| `The RTL-SDR stick has stuck: take it out and put it in again` | Its converter stands still, so there would be nothing but the same noise. Take it out for two seconds ([why](#how-it-works)) |
| `This stick has a tuner that dsomod does not know (…)` | [See above](#which-sticks-work) |
| `The RTL-SDR stick does not answer`, `The stick's tuner does not start`, `The RTL-SDR stick gives no samples` | Take it out and put it in again. If it stays so: not enough power, or a bad cable |
| `Another program uses the RTL-SDR stick` | `dsomod rtl test`, or a program of your own. End it; the receiver tries again every second |
| `The RTL-SDR stick cannot be opened (…)` | The words in brackets are the system's reason |
| `The stick's tuner does not reach this frequency` | At the ends of the range that depends on the stick, and on how warm it is |
| `The RTL-SDR stick was pulled out` | Or it lost its power for a moment. It goes on by itself when it is back |
| `No station found in this band` | Nothing was 10 dB over the noise (FM radio: 7 dB). On the air band and with radio amateurs that is normal: they are there only while they speak |
| `gapless, 2 gaps` beside the sound | Two times the scope did not take the samples in time. A click each. After four gaps within a quarter of a minute the receiver goes the short way on FM radio: without RDS, and with a little less treble |

## How it works

* **The stick** mixes the wanted frequency down, samples it with 8 bits and sends pairs over USB. dsomod takes **960,000 pairs a second**, 1.9 MB/s. The stick could go down to 240,000, but its filter is poor there: a strong neighbour 200 kHz away leaves an FM station 7 dB instead of 21.
* **The driver** ([`rtl.c`](../workspace/custom_fw/src/dsomod/rtl.c)) talks to it over Linux' usbfs: no kernel module and no library. Up to 0.8 s wait in the kernel, so the scope may do something else for a moment.
* **A stick that has stuck** sends the same bytes after every start, whatever it is tuned to. A USB reset makes that happen: on a PC, and at each start of the scope when a powered hub has kept the stick awake. Switching the hub's socket off by command did not help: the one that was tried says that it can, and leaves the power on. dsomod starts the stick twice when it opens it: real samples have noise, so two starts are never alike. If they are, the screen says so. Only taking it out helped, or the PC's own driver for television sticks, which the scope does not have.
* **Commands and samples at the same time do not go together** on the scope's USB port: up to one command in three failed there ([the reason, most likely](#a-hub-at-the-scopes-port)). So the driver stops the samples for each change of the frequency or the gain, about 60 ms.
* **The first filter** ([`rdec.h`](../workspace/custom_fw/src/dsomod/rdec.h)) works in two steps and makes 240,000 pairs of it for FM radio, 80,000 or 40,000 for the narrow modes. It takes 14 % of the scope's processor. For FM radio nothing else is filtered before the demodulator; from there on it is the [receiver's own](SDR.md#from-samples-to-sound).
* **The scope's own program** waits longer between its rounds while this screen covers it, which leaves a tenth of the processor to the radio.
* **The scan** ([`rtlrx.c`](../workspace/custom_fw/src/dsomod/rtlrx.c)) looks at the band in steps of 750 kHz for 20 ms each. The FM band is 28 steps.
* **Gaps** are found by the clock: the stick sends evenly, so when fewer pairs came than time went by, some are lost.
* **At GEN OUT** nothing tells the generator's clock, since the scope itself records nothing. It is followed by the processor's clock, and to keep the two from drifting apart the generator starts again every one to four minutes, in a quiet moment of the sound. That is a break of some milliseconds.
* **The scope** is stopped while the screen is open, and starts again when it closes, if it ran before.

### A hub at the scope's port

The scope's USB chip can receive on three endpoints besides the one for commands. The kernel believes in five and gives a hub one of them for good, only to hear when something is plugged in; a 7-port hub is often two hubs in one case and takes two. A WiFi adapter then gets numbers that do not exist, and never hears an answer (`Target is unresponsive` in the kernel's log).

The module [`dsomod_usbhub`](../workspace/custom_fw/kernel/hub/dsomod_usbhub.c) (built with [`build_hub.sh`](../workspace/custom_fw/kernel/build_hub.sh)) does six things:

* It takes the endpoints that do not exist out of the kernel's choice.
* It gives the hubs' endpoints back and asks their sockets itself, twice a second.
* It shares the chip's buffer memory out again. The kernel lays out 5 KB. The chip seems to have 2 KB, so that some buffers lie on top of each other: that fits the failed commands above, and WiFi messages that came garbled while the stick sent. With the new layout none came garbled in the minutes that were watched.
* It lets all interrupt endpoints share one of the chip's three. The receiver of a wireless keyboard has two or three of them, a mouse one, a WiFi adapter one, and the kernel wants an endpoint of the chip for each, for good. With a keyboard in the hub the WiFi adapter's data then had to share with the stick, which never pauses. Now they take turns on endpoint 3, 8 ms for the WiFi adapter and 2 ms for a keyboard or mouse, and 1 and 2 are free for data. A turn ends late in the bus's frame of 1 ms, when no answer is on its way, so that no key is lost. `sharing` says how many there are, `passed` how often the turn went on. `turns=0` leaves this out.
* It keeps the endpoint alive that sends. In the new layout all devices are sent their data over endpoint 1, and there the kernel gives a device 16 ms to take a packet, so that the others get their turn. When the time is over and there is no other device, the kernel (`musb_host_tx()`, 5.2) means to go on with the same one, but writes a 1 to the bit that says "time over", which only a 0 clears: nothing is sent any more, for good. A WiFi adapter with full buffers takes longer than that now and then. The module puts this one write right on its way to the chip. `waited` says how often it was needed, `again=0` leaves it out. In 0.16.0 this was missing.
* It runs a check of the port that the kernel makes at every USB interrupt, thousands a second, only twice a second. That was 11 % of the processor.

The network script loads it at each start, before the adapters' drivers, because the buffers can only be moved while nothing uses them. A line `USB_HUB=0` in `/etc/dsomod/network.conf` leaves it out. The camera screen takes it out while it is open, since the camera needs [another layout](CAMERA.md#room-for-the-packets), and puts it back afterwards. `cat /sys/module/dsomod_usbhub/parameters/hubs` says how many hubs it looks after.

### `dsomod rtl test`

On the scope's console (close the screen first): what the receiver's arithmetic takes of the processor, then for 960,000 and 2,048,000 pairs a second how much of them came, with how much of the processor (the scope's own program draws meanwhile, and that is counted too), how many commands failed with and without samples on the way, the time a scan takes, and twenty changes of the frequency. `dsomod rtl test 10` measures 10 seconds each. Send the output with a report: it holds nothing personal but the stick's USB name.

The console is gone as soon as the WiFi adapter is out. So start it with `wait`: it waits up to a quarter of an hour for a stick, measures for half a minute, and then the screen opens by itself.

```sh
nohup sh -c 'dsomod rtl test wait > /tmp/rtl-test.txt 2>&1; dsomod native rtl' > /dev/null 2>&1 &
```

Now change the adapter for the stick. Afterwards, with the adapter back in: `cat /tmp/rtl-test.txt`. It is gone when the scope is switched off.

### Files and commands

* `/etc/dsomod/rtl.conf`: the settings, separate from those of the SDR screen.
* `dsomod rtl on | off | status`, `dsomod rtl do best|next|prev|scan`, `dsomod rtl set NAME VALUE` as [`dsomod sdr set`](SDR.md#files-and-commands), without `input`, `range` and `pieces`, and with `gain auto|0|28…` and `ppm -200…200`.
* The web page's tab **SDR** has a button **Open RTL-SDR**; `POST /api/sdr` with `name=open&value=rtl` does the same ([WEB_API.md](WEB_API.md#sdr-apisdr)).
* The two receivers are one program: opening one closes the other.

## How it was tested

* **On a real DSO2D15** (2026-12-23, `0bda:2838` with an R820T, beside an AR9271 WiFi adapter in a powered hub): 99 % of 960,000 pairs a second came, and 4.2 MB/s went through at 2,048,000. FM radio at GEN OUT: 81 seconds of sound in 81 seconds and no gap, with 12 % of the processor left. After a change of the station the next sound was there after 1.0 to 1.4 s. Before the filter and the module above were written, the processor managed little more than half of the samples.
* **On a PC with a real stick** (`0bda:2838`, R820T; [`tests/sdr/rtl_live.c`](../workspace/custom_fw/tests/sdr/rtl_live.c), the scope's own driver, filters and demodulator): the FM band was scanned in 1.7 s. All 76 stations of the list that were 8 dB over the noise came through when each was tuned to, with 14 to 29 dB, nearly all of them stereo stations whose pilot tone was found. One minute of one station: no gap, 22 of 22 RDS blocks right. A pause of 2.5 s of the reader was counted as one gap.
* **In the emulator with the same stick passed through:** the screen, the scan, names and texts, all modes and bands, gain, spans, Listen off, the correction in ppm, the stick pulled out and put back, opening and closing three times, and the generator told to play the sound. The emulated USB port is slower than a real one and loses samples now and then; it says nothing about a real scope's processor.
* **WiFi adapter, stick and a wireless keyboard's receiver in one hub, on the same scope** (2026-12-24): with the kernel's own way of giving out endpoints the network broke off as soon as the radio played, and came back only after the scope was switched off and on. With the shared endpoint it stayed: five and a half minutes of radio, and none of 840 pings in three runs was lost. 3 MB came over WiFi without an error at 200 KB/s while the radio played. The receiver was asked 150 times over USB how many devices it knows, and all 150 answers came through the shared endpoint. Nobody pressed a key meanwhile: that every key arrives was seen in the emulator only.
* **The hub in the emulator:** a USB stick, a network adapter, a keyboard and a mouse in one hub. 80 key presses and 200 movements were sent while 6 MB went over the network and the USB stick was read: all 160 reports of the keyboard came, in the right order, and all movements of the mouse, also while the module was taken out and loaded again six times. The old way two of the four got no endpoint. The emulated hub is slower than a real one and has no radio stick in it.
* **Without a stick** (`make test-sdr`): the filters, the drawn screens, and the generator's sound without a stream: 15 minutes with clocks 80 and 100 ppm apart, at most 19 ms left out or repeated when it starts again.
* **Not tried yet:** other sticks, speech on the air band and from amateurs.

## Licence

`tuner_r82xx.c` and its headers in [`src/rtlsdr`](../workspace/custom_fw/src/rtlsdr/README.md) are unmodified files of [rtl-sdr](https://github.com/osmocom/rtl-sdr) (Copyright (C) Mauro Carvalho Chehab, Steve Markgraf and others, GPL-2.0-or-later), and `rtl.c` follows its `librtlsdr.c`. RTL-SDR is what people call these sticks; dsomod has nothing to do with Realtek, Rafael Micro, osmocom or RTL-SDR Blog.
