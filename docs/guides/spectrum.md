# Spectrum zoom and harmonics, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

![The spectrum of a 20 MHz signal from 0 to 150 MHz on a real DSO2D15, harmonics numbered H1 to H7](../../gallery/dso2d15-spectrum-harmonics.jpeg)

1. Connect the signal to CH1 and press **Utility**, **Apps**, **Spectrum**. Set **Screen** to `Spectrum` if it is off.
2. Press **Auto** in its menu: the signal goes to the middle of the picture. Press it again to see the signal together with its harmonics, from 0 Hz on.
3. Turn the **time base knob** to zoom in. The picture is first made from a short record and then gets finer, because a long record takes longer. The line at the top shows the span, the RBW
   (the smallest distance that can be told apart) and how long reading took.
4. The view stays on your signal. To look at another place, turn the **horizontal position knob**: from then on the analyzer keeps the place you have chosen. **Auto** gives it back to the signal.
5. **Harmonics** (page 2) sets what is written over the peaks: `Off`, `Numbers` (H1, H2, H3 …) or `Full` (with frequency and level). A number in brackets, `(H13)`, is a harmonic above half
   the sample rate. It is not really at that frequency. `(H2/3)` means that two of them lie on each other there.
6. **The scale** (dBmV, dBV … per division) fits itself after **Auto** and when the analyzer opens: the peak near the top, the noise low on the screen. To set it yourself, turn the **V/div knob** for the dB per division and the
   **vertical position knob** to move the picture up and down. **Auto** fits it again.
7. **Zoom** (page 3) set to `Screen` gives the old behaviour back: quick, but no finer when you zoom in. `Detail` is the normal setting.

How fast the picture comes depends on the span. On a real DSO2D15 with a 100 MHz signal: 3 to 4 times a second down to a span of 1 MHz, once a second at 100 kHz, every 2 s at 10 kHz and less. `dsomod spectrum set PROFILE fast` in the Terminal or over SSH
makes it read half as much and show half the detail; `PROFILE balanced` is the normal setting.

If zooming shows nothing new: the signal has nothing more to show at that place, **RBW** (page 1) is not on `Auto`, or **Zoom** is on `Screen`.
