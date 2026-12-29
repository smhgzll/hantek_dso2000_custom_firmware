# A long capture on the logic analyzer, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Since 0.14.0, with every analyzer that dsomod knows (the cheap FX2 ones, the Kingst LA1010, the Sipeed SLogic8 U2). Tried in the emulator with virtual analyzers, and by one user on a real DSO2D15 with 0.20.0:

| Analyzer | Buffer 1M | Buffer `max` (33M samples) |
|---|---|---|
| Sipeed SLogic Combo 8 (SLogic8 U2) | up to 2 MHz | 1 MHz always, 2 MHz about every second time |
| Cypress FX2 | up to 2 MHz | 250 kHz |

After 0.20.0 (not released yet) dsomod reads long captures in another way, which should help. That has run in the emulator only.

## 1. Choose how much to record

1. Open **Decode → Logic Analyzer** (second page of the Decode menu), with the analyzer plugged in.
2. Turn **V0** to **Rate** and the **horizontal position** knob to the sample rate: about ten times the fastest clock on your wires, for example `4 MHz` for I2C at 400 kHz. A lower rate makes
   the recording longer, a higher one shows finer detail.
3. Turn **V0** to **Buffer** and the **horizontal position** knob to a size. The time it covers stands behind it:

   | Buffer at 4 MHz | Time |
   |---|---|
   | `100k` | 25 ms |
   | `1M` | 250 ms |
   | `10M` | 2.5 s |
   | `max` | as much as fits into the scope's free memory, for example `max 30M, 7.5 s` |

   Sizes that do not fit at the moment are left out.
   After 0.20.0, **Speed Test** then finds the highest rate that works with this buffer: turn **V0** to it and push. It takes up to 20 seconds for each rate it tries, and the
   capture on the screen is lost.
4. With a trigger, **Pre-trigger** says how much of the buffer comes before it. `10%` of a buffer of 10 s is one second.

## 2. Capture

Press **RUN/STOP**. At the lower left you see what is going on:

| Message | Meaning |
|---|---|
| `Making room for the samples...` | After 0.20.0, a second or less: the memory is taken before the analyzer starts, not while it sends |
| `Samples before the trigger: 45 %, 11 s left` | The part before the trigger fills up first. A trigger that comes now does not count yet |
| `Waiting for the trigger, 3.2 s so far` | Everything is ready, the edge you chose has not come. **MENU** cancels |
| `Capturing: 56 %, 28 s left` | It is recording. **RUN/STOP** ends it here and keeps what there is; **MENU** throws it away |
| `Capturing again (2 of 3): …` | Samples were lost, and **If too slow** is set to `try 3 times` |
| `Decoding: 30 %` | The bytes are read out of a long capture. **MENU** stops it, and the part that is done stays |
| `Captured` | Ready |
| `Captured, whole at try 2` | The first try lost samples, this one did not |
| `The analyzer stopped after 1.2 s: the scope read too slowly` | What came before that is on the screen. For longer captures choose a lower Rate |
| `The analyzer stopped after 1.2 s.` or `Samples are missing after the first 1.2 s.`, and why (after 0.20.0) | What came before that is on the screen. `The scope was busy too long`: take a smaller Buffer or a lower Rate. `USB is too slow for this Rate`: run **Speed Test** |

It keeps happening? [What you can set](../LOGIC_ANALYZER.md#when-samples-go-missing).

A new capture takes the memory of the old one if there is not enough for both.

## 3. Go through it

At first the whole capture is in view. Turn the **time base** knob (T/DIV) to the right to zoom in. Then the five keys beside the screen are lit:

| Key | Does |
|---|---|
| **F1** Back, **F2** Forward | half a screen to the left or right. Hold the key and it goes on, after a while faster |
| **F3** Previous, **F4** Next | the last change before what is in view, the first one after it. Quiet stretches are jumped over. With a decoder only its own wires count, so F4 goes from one I2C message to the next |
| **F5** Trigger | the trigger in the middle of the screen. Without a trigger it is called Start and goes to the beginning |
| **F6** (beside the F keys) | hides the settings on the left, so that the traces have the whole width; again: shows them |
| push **T/DIV** | the whole capture; again: back to where you were |
| turn **LEVEL** | a tenth of a screen. With the settings hidden, **V0** and the **horizontal position** knob do the same |

The **bar under the traces** is the whole capture from the beginning to the end: a thick piece is where something changes, a thin line is quiet, the orange mark is the trigger, and the
frame is what you see above it.

Zoomed out, there is no room for the bytes. A green band shows where there are any, with `zoom in to read`.

## 4. The same place again

Press **RUN/STOP** again: the zoom stays, and so does the distance from the trigger. So you can change something in your circuit and look at the same message again. To see
everything, push **T/DIV**.

## 5. Keep it

Put the stick in, turn **V0** to **Save to USB** and push it. A long capture is a large file (one byte for each sample: 10M samples are 10 MB) and takes a while; the percentage is shown, and **MENU**
stops it. [PulseView](https://sigrok.org/wiki/PulseView) opens the file on a PC.
