# Sipeed SLogic8 U2, step by step

[Guides](../README.md) · [everything about the logic analyzer](../LOGIC_ANALYZER.md)

This connects a Sipeed SLogic8 U2, also sold as "SLogic Combo 8", to the scope and takes a first capture.

> **One user has tried it with a real one** (an SLogic Combo 8 on a DSO2D15, with 0.20.0): it works
> [up to 2 MHz](#which-rates). The driver was written from Sipeed's own description of the protocol. If you have one too,
> please [tell how it went](#please-tell-how-it-went), also when nothing works.

## What you need

- dsomod **0.20.0 or later** (the version is at the top right of the dsomod menu and of the Logic Analyzer screen);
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

What one user measured with 0.20.0, the analyzer straight in the front port of a DSO2D15:

| Buffer | Rate |
|---|---|
| any but the largest | works up to **2 MHz** |
| the largest (`max`, 33M samples) | **1 MHz** always works, 2 MHz about every second time |

So begin with 1 MHz. The 40 to 160 MHz in Sipeed's description need a PC.

**Is the rate high enough for your signal?** Take at least 4 to 5 samples for each period of the fastest signal, better 10.
With fewer, pulses go missing on one channel and not on the next, although both carry the same signal. That is not a fault
of the analyzer.

**Since 0.21.0** the scope can find the rate itself:

1. Set **Buffer** to the size you want to use. A rate that holds for a second need not hold for half a minute.
2. Turn **V0** to **Speed Test** and push it. It captures at one rate after the other, for 20 seconds at most each, and says
   which: `Speed test: 2 MHz, 40 %, 9 s left`. **MENU** cancels it. The capture on the screen is lost, so save it first.
3. Then it says, for example, `Rate is now 2 MHz: nothing lost in 16.8 s, but at 4 MHz samples were`, and the **Rate** is set.
   `It was close: one lower is safer` means what it says.

## What it says, and what to do

| Message | What to do |
|---|---|
| `If this is an SLogic8 U2, press its button until its light is blue` | the scope sees a Sipeed device, but not as a logic analyzer: step 1 |
| `The SLogic waits for an update: take it out and put it in again` | do that. If it says it again, the analyzer needs Sipeed's update program on a PC |
| `This SLogic model is not supported, only the SLogic8 U2 (Combo 8)` | it is an SLogic16 U3 or 32 U3. They speak another language |
| `Supported: FX2 analyzers …` or `No logic analyzer` | the scope sees no analyzer at all. Try another cable, then the front port without a hub |
| `No samples from the analyzer within 3 s: take it out, put it in again and see that its light is blue` | do that, then press **RUN/STOP** again |
| `Samples are missing after the first …: the scope read too slowly. Choose a lower rate` (0.20.0) | what is drawn is right, but it ends there. Set a lower **Rate** |
| `About … ms of samples are missing: the scope read too slowly. Choose a lower sample rate` (0.20.0) | the same, but so early that nothing could be kept: the picture before it stays. Set a lower **Rate** |
| `Samples are missing after the first …`, then one of the next two (since 0.21.0) | what is drawn is right, but it ends there |
| `The scope was busy too long: a smaller Buffer or a lower Rate helps` | the scope did something else for longer than its reserve lasts: [what helps](../LOGIC_ANALYZER.md#when-samples-go-missing) |
| `USB is too slow for this Rate: Speed Test finds one that works` | run **Speed Test**, and plug the analyzer in without a hub |
| `Captured, whole at try 2` | nothing: samples were lost at first, and it captured again, as **If too slow** says |
| `Captured at 2 MHz: 3 MHz is not possible on this analyzer` | nothing: it used the next lower rate |
| `EXT sync needs an FX2 analyzer (its PA1), not this one` | only the FX2 boards have the pin for it. Switch EXT sync off |

The analyzer itself does not say when it loses samples. The scope compares how many samples came with how much time went
by. A short hole (less than about 45 ms at 1 MHz, 40 ms at 2 MHz and 8 ms at 16 MHz) can go unnoticed; with 0.20.0 also a longer one, up to 0.2 s in a capture of 16 seconds. If a signal looks wrong,
compare it with a capture at a lower rate. For this check even a very short capture takes a quarter of a second.

**With 0.20.0,** a capture taken within a second or so of another one may begin with samples from before it, up to 0.16 seconds. It
was seen in the emulator only. 0.21.0 leaves them out.

**Samples go missing now and then?** Since 0.21.0 you can set **If too slow** to `try 3 times`: the scope then captures again by
itself until nothing is missing. With a trigger it does not, because what the trigger caught does not come again.

**It says samples are missing even at 1 MHz?** Then the check may be wrong about a real analyzer. To switch it off, write
`SLOGIC_GAPS=1` as a line of its own into `/etc/dsomod/la.conf` (over SSH or in the Terminal; since 0.21.0
`dsomod la set SLOGIC_GAPS 1` does it), and please report it.

## Please tell how it went

Open an [issue](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues) with:

1. which light the analyzer had, and what stood at the top of the Logic Analyzer screen;
2. the highest **Rate** at which a capture came out right;
3. the exact text of any message;
4. if you can, what `dsomod la` and `dsomod la capture -r 1M -n 1M` print in the
   [Terminal](../TERMINAL.md), with a known signal on D0;
5. since 0.21.0 also what `dsomod la speed` prints there. It tells how long the scope was busy at each rate.
