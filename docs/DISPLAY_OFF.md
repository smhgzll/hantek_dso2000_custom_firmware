# Switching the scope's display off

The scope's display can be switched off while everything goes on, on every screen: the oscilloscope, the spectrum, the radio, the meters, the dsomod menu. The web page shows the picture as before.
What it is for: the display disturbs what an antenna at the input hears ([how much](#what-the-display-disturbs)). With it off and the web page open the difference can be seen directly. It also keeps a dark room dark.

Nothing is stored. After switching the scope off and on, the display is on.

## Off and on

| Where | Off | On again |
|---|---|---|
| **Web page** | the button **Display: on** at the top, beside the connection's state, in every tab | the same button, which says **Display: off** in red |
| **At the scope, any screen** | hold the **Display** key for two seconds (its menu opens as usual), then let go | any key, any knob, a key of a USB keyboard or a mouse button |
| **At the scope, menu** | **Utility → System → Display Off** | the same |
| **DAB** | page 1, **F4** (**Display Off**) | the same |
| **Console, SSH** | `dsomod display off` | `dsomod display on` |

* The key that switches the display on does nothing else. Press it again for what it usually does.
* The keys of the **web page's** front panel do *not* switch it on, so that all screens can be looked at from there with the display off. They work as always.
* Moving a mouse does not switch it on, a click does.
* A key pressed at the scope shows on the web page's button after about two seconds; a change from the console while the page says `on`, after up to ten.
* While DAB plays a station, a black picture with only the station's name comes by itself ([DAB.md](DAB.md#while-a-station-plays-only-its-name)); that is something else, and this switch works there too.

If the display stays dark and no key helps: **Display** on the web page, `dsomod display on` over SSH, or switch the scope off and on.

## What the display disturbs

**In short:** the scope's own display is a small transmitter. An antenna at the input hears it from about 40 MHz up, worst between 115 and 135 MHz. An ordinary measurement is not affected. The picture's data make most of it, the light a smaller part, and it reaches the input through the air, not through the scope's inside.

Everything below was measured on one real DSO2D15 on 2026-12-23, in one place, with one wire. The display was switched on and off in turns with everything else unchanged. Other scopes, places and antennas will give other numbers.

### Where you notice it

| What you do | Usual picture | Display off | Does it matter? |
|---|---|---|---|
| **DAB**, a station of 96 kbit/s | 4.2 dB, about half of the packets right, the station lost again and again | 8.1 dB, all packets right | **yes**: no sound against clean sound |
| **DAB**, with [only the station's name](DAB.md#while-a-station-plays-only-its-name) on the screen | 7.7 dB, 99 % right | 8.1 dB, all right | hardly |
| **FM radio**, 58 stations | | 1.2 dB better on average, the weak ones 1.4, the best 2.6 | a little, with weak stations |
| **FM radio**, one strong station | 9 to 10 dB | the same | no |
| **Spectrum**, with an antenna | lines and humps that no transmitter makes ([list](#what-it-looks-like)) | gone, or much lower | yes: they can be taken for signals |
| **Oscilloscope**, nothing connected to CH2, 20 mV/div with a 10X factor | 1.13 codes of noise | 1.12 codes | no |

One step of the converter is a code; a division has 25 of them.

### What it looks like

**Lines.** The pixels go to the display at a clock of 33.3 MHz, and a clock has harmonics. In the record with the antenna the 2nd to the 6th were found:

| Harmonic | Really at | In a record at 250 MSa/s it shows at | Higher with the display on by |
|---|---|---|---|
| 1st | 33.3 MHz | 33.3 MHz | 2 dB, nearly nothing |
| 2nd | 66.7 MHz | 66.7 MHz | 7 dB |
| 3rd | 100.0 MHz | 100.0 MHz | 6 dB, over a radio station at the same place |
| 4th | 133.3 MHz | 116.7 MHz | **32 dB** |
| 5th | 166.7 MHz | 83.3 MHz | 16 dB |
| 6th | 200.0 MHz | 50.0 MHz | 19 dB |

A record at 250 MSa/s cannot tell a frequency above 125 MHz from one below: 133.3 MHz shows at 250 − 133.3 = 116.7. This is folding, and it is why the display can fall onto a signal that is far away from it.

**Humps.** Around the lines lies the picture itself: 16 data wires that change with every pixel that differs from the one before it. That is broad, and changes with what is drawn. It pulses with 31.25 kHz, once for each line of the display (33.3 MHz ÷ 31.25 kHz is about 1,067 clocks for a line of 800 pixels and its pause).

| In the record | That can also be | More noise with the display on |
|---|---|---|
| below 1 MHz | | not to be said: it jumps by 10 dB from record to record, with the display on and off |
| 1 to 40 MHz | 210 to 249 MHz | 0 to 3 dB |
| 40 to 50 MHz | 200 to 210 MHz | 2 to 3 dB |
| 50 to 80 MHz | 170 to 200 MHz | 5 to 9 dB |
| 80 to 85 MHz | 165 to 170 MHz | 5 dB, the line at 83.3 |
| 85 to 110 MHz | 140 to 165 MHz | less than 1 dB: the FM stations are far stronger |
| 110 to 115 MHz | 135 to 140 MHz | 2 dB |
| 115 to 120 MHz | 130 to 135 MHz | **16 dB** |
| 120 to 125 MHz | 125 to 130 MHz | **12 dB** |

**How strong.** All of the display's noise together was about 1.2 mV rms at the CH1 socket, the line at 133.3 MHz alone 0.6 mV. The FM stations on the same wire were some 9 mV.

### Data or light

The two were taken apart with a DAB station, because its decoder says how good the signal is every two seconds ([the whole table](DAB.md#while-a-station-plays-only-its-name)):

* **The picture's data cost about 3 dB.** A black picture costs nothing, because no data wire changes its state, although the display's clock goes on. White letters on black cost 0.6 dB, the same letters in one dark green that uses a single wire nothing.
* **The light costs about 1 dB** at its usual 80 %, and 0.4 at a quarter.
* **The clock alone** costs about 0.1 dB in that DAB block. Its lines are narrow; they matter only to what lies on them.

### Which way it takes

CH2 with nothing connected, at five times the sensitivity, had the same noise with the display on and off, within 0.3 dB in every band from 1 to 125 MHz. Only two lines could be found there: 100.0 MHz 7 dB and 133.3 MHz 4 dB over the rest. Compared at the sockets the line at 133.3 MHz is about 44 dB weaker than with the antenna at CH1: some 4 µV against 0.6 mV.

So nearly all of it goes from the display and its cable through the air into the wire at the input. That is good news: it can be kept away from outside.

### What helps without opening the scope

1. **Switch the display off** and use the web page. Nothing can do more than that.
2. **Keep the antenna away from the scope.** A wire that starts at the CH1 socket begins some centimetres from the display. An antenna some metres away at a coaxial cable should pick up much less; the cable's shield goes to the socket's outer contact. (Not measured yet.)
3. **With DAB** let the name stand on the screen, as it does by itself.
4. **With a probe** use the short ground spring in place of the long clip lead: the loop that hears the display gets smaller. (General practice, not measured here.)

### A filter inside the scope

Nothing of this has been tried; it is what the measurements suggest.

* **What can be gained:** at best the difference between the display on and off in the tables above. In this place that was 4 dB with DAB and about 1 with FM radio. Try with the switch first whether that is worth it to you.
* **The data cable first.** It is by far the larger part. A ferrite clamp or a shield around the flat cable of the display, joined to ground at the board, needs no soldering in the signals. Small resistors in series with the clock and the data wires make the edges slower and take the high harmonics away; too large ones make the picture wrong at 33.3 MHz.
* **The supply of the light second,** for the remaining 1 dB: a ferrite bead and a capacitor in its two wires.
* **Then compare again** in the same way: same place, same antenna, display on against display off. When both give the same number, the filter has done all it can.
* Opening the scope may end its warranty, and mains voltage is inside. Pull the plug first.

### See it for yourself

You need a wire of about 75 cm (FM) or 32 cm (DAB) with its bare end in the middle contact of **CH1**, and the scope's web page on a computer: `http://` and the scope's address, name `admin`, your password ([how to find the address](../README.md#network-and-web-page)). The button **Display: on** is at the top of every tab.

**In the spectrum**

1. On the page open the tab **Spectrum** and choose **CH1** in the first list at the top left.
2. At the right, under **Settings**, **Frequency**, write `133.3M` into **Centre** and `10M` into **Span**, each followed by Enter.
3. Wait some seconds. There is a line in the middle of the picture.
4. Press **Display: on**. The button turns red and says **Display: off**, the scope's display is dark, and within five seconds the line is gone.
5. Press it again: the line is back.
6. Choose **Off** in the list at the top left when you have finished.

On the real scope, three times in turns with the wire at CH1, the line stood at 133.27 MHz, 26 to 27 dB over the middle of the picture. With the display off nothing was left there; the highest point of the whole picture was 18 to 20 dB lower and somewhere else each time.

**With FM radio**

1. Tab **SDR**, **Open the SDR on the scope**. Wait until the stations are marked in the picture.
2. Choose a weak station and read the figure `… dB over the noise`.
3. Press **Display: on**, wait ten seconds, read it again. Do this three or four times in turns: the figure moves by itself too, and only the average says something.

**With DAB**

1. Tab **DAB**, **Open DAB on the scope**, wait until the stations stand in the tables, press **▶** before one.
2. When the sound plays read the dB in its line. The scope shows only the station's name now.
3. **Scope shows: name** in the same line: a press makes it `everything`, the usual picture. The dB fall within some seconds, and the sound may break up.
4. Press it again for the name, then **Display: on** for the last bit.

**In an ordinary measurement**

1. Tab **Scope**. Leave the inputs open, or connect your circuit.
2. At the right choose **Measure**: **Vpp** and the others stand under **Live measurements**.
3. Press **Display: on** and compare the trace and **Vpp** with the display on and off, several times in turns. If they differ, your leads hear the display: shorten the ground lead first.

### How it was measured

* **Noise and lines:** records of 397,312 samples at 250 MSa/s, 100 mV/div with a 10X factor, ten with the display on and ten with it off in turns, 1.2 s after each change. Each was cut into 97 pieces of 4,096 samples with a Hann window; the numbers are medians over the records. The frequency response of the input was not taken out, so levels above 100 MHz are a little too low.
* **CH2:** the same with 20 mV/div, four records each way, CH1 switched off.
* **FM:** the whole band scanned three times each way; only stations that all six scans had were counted.
* **DAB:** the decoder's own dB and its count of packets with a right checksum, some 10 s in each state, in turns.

What is not known: how much other DSO2000 scopes differ, what an antenna at a coaxial cable gains, and what a filter does.

The scope draws a little faster with the display off (46 in place of 44 frames a second at the same setting), because the display no longer reads the memory.

## How it works

[dark.h](../workspace/custom_fw/src/dsomod/dark.h) has all of it. Off is `4` in `/sys/class/graphics/fb0/blank`, which stops the LCD controller and the light, and the file `/tmp/dsomod-dark`, which lies in RAM.
phoenix's keys pass dsomod's hook in `read()`: it sees the file, switches the display on and keeps that press, its repeats and its release to itself. The screens for which phoenix is stopped have the same in `input.c`, the USB keyboard and mouse in `usbkeys.c`.
The web server puts a mark (`EV_SYN`, `SYN_CONFIG`) in front of each key it sends into the front panel's input device. That is how the hook tells its keys from those of a finger.

Tests: `make test-keys` (the rules, on a PC) and `emu/suniv/tests/display_off.py` (phoenix and the dsomod menu, in the emulator).
On the real scope the web button, the web page's keys, a held Display key and the wake by a key were checked with keys sent into the front panel's input device, not yet with a finger.
