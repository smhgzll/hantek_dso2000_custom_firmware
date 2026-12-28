# Sipeed SLogic8 U2, step by step

[Guides](../README.md) · [everything about the logic analyzer](../LOGIC_ANALYZER.md)

This connects a Sipeed SLogic8 U2, also sold as "SLogic Combo 8", to the scope and takes a first capture.

> **Nobody has tried this with a real SLogic8 U2 yet.** The driver was written from Sipeed's own description of the
> protocol and tested in the emulator with a made-up analyzer. If you have one, please
> [tell how it went](#please-tell-how-it-went), also when nothing works.

## What you need

- dsomod with the SLogic driver (it is in versions after 0.19.0; the version is at the top right of the dsomod menu and of the Logic Analyzer screen);
- the SLogic8 U2 and its USB cable. It needs no file and no program, and nothing is written to it;
- if WiFi or other USB devices have to stay plugged in: a USB 2.0 hub with its own power supply.

> **3.6 V at most.** Sipeed gives 0 to 3.6 V for the inputs. A 5 V signal, such as an Arduino Uno's, can destroy the
> analyzer. Put a level shifter or a voltage divider in between. A line counts as high above 2 V and as low below 0.8 V.

## Step 1: turn the analyzer's light blue

The SLogic8 U2 is four tools in one, and its light shows which one it is now:

| Light | It is |
|---|---|
| **blue** | **the logic analyzer** |
| green | a DAPLink debugger |
| yellow | a CKLink debugger |
| red | four serial ports |

1. Plug the analyzer into the scope's front USB port, or into the hub.
2. Press its button until the light is **blue**. Leave a moment between two presses: when it is pressed too fast, the
   light no longer changes. Then take the analyzer out and put it in again.

## Step 2: connect the wires

1. Look at the pin names under the **blue** heading on the analyzer. They are for the logic analyzer.
2. Connect **GND** to the ground of your circuit first, with a short wire.
3. Connect the lines you want to see to its eight inputs. They are D0 to D7 on the scope.

The analyzer's ground is also the scope's ground. Do not connect it to a circuit that is wired to the mains.

## Step 3: the first capture

1. On the scope press **Utility → Apps → Logic Analyzer**. At the top it says
   `Sipeed SLogic8 U2 (experimental)`, the port and `high speed`.
2. Turn the **V0** knob to a line on the left and the **horizontal position** knob to change it. For a first try:

   | Line | Set it to |
   |---|---|
   | Rate | `1 MHz` |
   | Buffer | `100k`, which is 100 ms at 1 MHz |
   | Trigger | `none` |
   | Decode | `off`, or the protocol on your wires. Below it you then choose the channels and, for UART, the baud rate |

3. Press **RUN/STOP**. The screen says `Captured` and draws D0 to D7.
4. The **time base** knob zooms, the **trigger level** knob moves the view, and **F1** to **F5** go through the capture
   ([a long capture, step by step](logic-analyzer-long-capture.md)).
5. **Save to USB** writes `dsomod_la_001.sr` for [PulseView](https://sigrok.org/wiki/PulseView). It needs a USB stick.
6. **MENU** closes the screen.

No circuit at hand? The scope's probe compensation output gives a square wave, but measure it with a probe first: it must
stay below 3.6 V.

## Which rates

| Rate on the scope | What happens |
|---|---|
| 20 kHz to 500 kHz | the analyzer has no rate below 1 MHz. It runs at 1 MHz, and the scope keeps every second to every 50th sample |
| 1, 2, 4, 8, 16 MHz | the analyzer's own rates |
| 3, 6, 12, 24 MHz | the analyzer does not have them. The scope takes 2, 5, 10 or 20 MHz and says so |

Start with 1 MHz and go up. How fast a real scope can read the analyzer is not known. The 40 to 160 MHz in Sipeed's
description need a PC.

## What it says, and what to do

| Message | What to do |
|---|---|
| `If this is an SLogic8 U2, press its button until its light is blue` | the scope sees a Sipeed device, but not as a logic analyzer: step 1 |
| `The SLogic waits for an update: take it out and put it in again` | do that. If it says it again, the analyzer needs Sipeed's update program on a PC |
| `This SLogic model is not supported, only the SLogic8 U2 (Combo 8)` | it is an SLogic16 U3 or 32 U3. They speak another language |
| `Supported: FX2 analyzers …` or `No logic analyzer` | the scope sees no analyzer at all. Try another cable, then the front port without a hub |
| `No samples from the analyzer within 3 s: take it out, put it in again and see that its light is blue` | do that, then press **RUN/STOP** again |
| `Samples are missing after the first …: the scope read too slowly. Choose a lower rate` | what is drawn is right, but it ends there. Set a lower **Rate** |
| `About … ms of samples are missing: the scope read too slowly. Choose a lower sample rate` | the same, but so early that nothing could be kept: the picture before it stays. Set a lower **Rate** |
| `Captured at 2 MHz: 3 MHz is not possible on this analyzer` | nothing: it used the next lower rate |
| `EXT sync needs an FX2 analyzer (its PA1), not this one` | only the FX2 boards have the pin for it. Switch EXT sync off |

The analyzer itself does not say when it loses samples. The scope compares how many samples came with how much time went
by. A short hole (less than about 30 ms at 1 MHz, 25 ms at 2 MHz and 3 ms at 16 MHz) can go unnoticed. If a signal looks wrong,
compare it with a capture at a lower rate. For this check even a very short capture takes a quarter of a second.

**It says samples are missing even at 1 MHz?** Then the check may be wrong about a real analyzer. To switch it off, write
`SLOGIC_GAPS=1` as a line of its own into `/etc/dsomod/la.conf` (over SSH or in the Terminal), and please report it.

## Please tell how it went

Open an [issue](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues) with:

1. which light the analyzer had, and what stood at the top of the Logic Analyzer screen;
2. the highest **Rate** at which a capture came out right;
3. the exact text of any message;
4. if you can, what `dsomod la` and `dsomod la capture -r 1M -n 1M` print in the
   [Terminal](../TERMINAL.md), with a known signal on D0.
