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

Measured on a real DSO2D15 on 2026-12-23, with the display on and off in turns, everything else the same. That is one scope, one wire, one place.

**With a plain wire as an antenna at CH1**, 250 MSa/s, twenty records:

| In the record | Display on, against off |
|---|---|
| 50 to 87 MHz | 3 dB more noise |
| 108 to 125 MHz | 9 dB more |
| lines at 100.0, 133.3, 166.7 and 200.0 MHz | 6, 32, 17 and 22 dB higher |
| below 20 MHz | about 1 dB more |

(At 250 MSa/s everything above 125 MHz shows folded: 133.3 MHz at 116.7, 166.7 at 83.3, 200 at 50.)

The lines are the 3rd to 6th multiples of 33.3 MHz, the clock at which the pixels go to the display; around each one lies the picture's data as a hump some MHz wide.

* **FM radio:** 58 stations that all scans found had 1.2 dB more on average with the display off, the weak ones 1.4, the best 2.6. A strong station sounds the same.
* **DAB:** 4 dB between the usual picture and none, which is the difference between a station that plays and one that does not. How that divides is [in DAB.md](DAB.md#while-a-station-plays-only-its-name): the picture's data about 3 dB, the light about 1 dB.
* **CH2, no antenna,** 20 mV/div with a 10X factor: 1.13 codes of noise with the display on, 1.12 with it off, and in no band more than 0.3 dB. So the noise does not come in through the scope's inside; the wire at the input picks it up from outside.

For ordinary measurements the display makes no difference, then. It does with antennas, long open wires, and clip leads near the front.

**What could be done in hardware** (nothing of this has been tried): the two sources are the flat cable with the pixel data, by far the stronger one, and the supply of the light. As the noise goes through the air, distance and a shield help as well as a filter: an antenna some metres away at a coaxial cable, ferrite around the display's cable. With this switch the gain can be known before the scope is opened: display off is the best that a filter could reach.

The picture is drawn a little faster with the display off (46 in place of 44 frames a second at the same setting), because the display no longer reads the memory.

## How it works

[dark.h](../workspace/custom_fw/src/dsomod/dark.h) has all of it. Off is `4` in `/sys/class/graphics/fb0/blank`, which stops the LCD controller and the light, and the file `/tmp/dsomod-dark`, which lies in RAM.
phoenix's keys pass dsomod's hook in `read()`: it sees the file, switches the display on and keeps that press, its repeats and its release to itself. The screens for which phoenix is stopped have the same in `input.c`, the USB keyboard and mouse in `usbkeys.c`.
The web server puts a mark (`EV_SYN`, `SYN_CONFIG`) in front of each key it sends into the front panel's input device. That is how the hook tells its keys from those of a finger.

Tests: `make test-keys` (the rules, on a PC) and `emu/suniv/tests/display_off.py` (phoenix and the dsomod menu, in the emulator).
On the real scope the web button, the web page's keys, a held Display key and the wake by a key were checked with keys sent into the front panel's input device, not yet with a finger.
