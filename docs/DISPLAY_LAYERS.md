# The traces in a layer of the display engine

State: 2026-12-31, after 0.21.0. Tried on a real scope (DSO2D15): 56 to 58 pictures a second instead of 33, 40 to 42 instead of 17 with the FFT
([numbers](BENCHMARKS.md#pictures-a-second-final-state-after-0210-a-real-scope-2026-12-31)), no crash, and the right colours on the LCD.
Code: `src/dsomod/phwl.c` (the layers), `src/dsomod/pwave.c` (the traces as bytes of a palette).

That the F1C200s can do this for phoenix's traces was shown first by DavidAlfa's published change lists for this scope. The code here is dsomod's own.

## Why

A picture of the wave area used to take three steps with the processor: the background goes back to where the last traces were, the new traces are mixed with it
pixel by pixel, and what changed is copied to the LCD. On a real scope drawing took 15.9 ms and the window's paint and copy 16.4 ms a picture
([PERFORMANCE.md](PERFORMANCE.md)). The display engine reads the LCD's memory 60 times a second anyway and can lay up to four pictures on top of each other while it does.

## How

| Layer | What | Format |
|---|---|---|
| bottom | the LCD as before: phoenix's screen, grid, texts, menus | RGB565 |
| above | the traces, 770 x 400 at the wave area's place | 8 bits a pixel, an entry of the palette |
| two on top | the LCD's memory once more, only where a menu or window lies over the wave area | RGB565 |

* **An entry of the palette is a colour and how transparent it is.** Each channel has up to 84 entries: two thirds for its colour getting less transparent (the edge of the line,
  the glow), one third for the way to the bright core. The engine does the mixing.
* **Up to four pictures take turns.** One is shown by writing its address, at the next refresh of the LCD. Nothing is copied, and never half a trace is seen.
* **Only what was drawn is cleared,** in tiles of 16 x 8 pixels. The memory is not cached, so the traces are made in small cached pieces and written four words at a time.
* **Boxes over the traces** (measurements, dsomod's overlay, the analyzer's lanes) get a hole in the picture.
* **Where two traces cross,** the upper one keeps its own colour. In the frame the two were mixed. Everywhere else the difference to the old way is 2 of 31 steps of a colour at most,
  5 at the edge of the bright core, 1 for Persistence (`make test-gfx`).

The memory and the layers come from the kernel's own driver (`/dev/dri/card0`), so the kernel takes them away when phoenix ends or crashes. The driver of kernel 5.2 has no palette
format: dsomod writes the engine's registers for it, after it has compared them with what the driver should have set. Display off and on takes the layers off the driver's list;
`phwl.c` notices and puts them back on.

## Light pictures

With the traces apart, a new record changes nothing in the picture below but the texts. So while the scope runs in Auto, only the traces are drawn for each record, and
the rest (grid, texts, marks, the copy to the LCD) every 0.1 s, or every 0.04 s in the first second after a key, a knob or a setting. In Normal and Single, stopped, in Roll and Scan, and
wherever the old way is used, every picture is a whole one. `touch /tmp/dsomod-light-off` makes all of them whole; `light=` in `/tmp/dsomod-copy.stats` counts them.

The FFT's view has light pictures too. phoenix draws it in two turns, first the channels and then the FFT, and before them the graticule in dB with its 17 labels. Both turns go into the same
picture of the layer, and in a light picture the graticule and the labels are left out (`fft_view` in `dsomod report`). A change from the FFT's view to another one or back always
begins with a whole picture.

The whole pictures in between do not draw the graticule either. It was 25 ms of work ten times a second, and always the same picture. So the frame is kept as it is before the first trace
(616 KB, taken when the FFT is first shown), and it is the background of this view from then on. It is drawn anew when the centre, the span, the scale, the unit, the reference level or the view's
size are other ones, every 0.2 s while keys and knobs are used, and every 10 s in any case. With `/tmp/dsomod-light-off` it is drawn for every picture.

## What a trace costs

Counted with an emulated ARM9 processor and a model of its cache, one channel, a soft trace over the whole width, 8 periods, 4000 points. The model said 8.9 ms where a
profile of the real scope said 8.6 ms:

| Step | First version | Now |
|---|---|---|
| clearing what was there | 0.7 ms | 0.3 ms |
| from the points to the line | 1.2 ms | 0.7 ms |
| the line's width | 1.2 ms | 0.75 ms |
| the palette's bytes, glow and all | 5.8 ms | 2.35 ms |
| together | 8.9 ms | 4.1 ms |

With three points and more on each pixel the line is worked out in two sub-columns a pixel instead of four (`Effects` = `Balanced`): 7 of 255 steps apart on average, 64 at most.
`Effects` = `Quality` keeps four. With fewer points nothing changed, to the byte.

## When the old way is used

Frame by frame, and without a message: Zoom, XY, an afterglow in rainbow colours (Spectrum HD), a screen over the whole wave area
(Spectrum, radio, screen savers), Hantek's own look (theme `stock`), and whatever draws over all of the traces at once. The FFT's view was drawn the old way until 2026-12-31. For good, with a reason in `dsomod report` (`layers`): another
program has the display driver, registers that are not as expected, or no memory for three pictures (308 KB each).

## To compare or switch it off

| | |
|---|---|
| `touch /tmp/dsomod-layer-off` | the old way, within 5 s; `rm` brings the layers back |
| `/tmp/dsomod-layer.stats` | every 5 s: pictures drawn, how many of them in the layer, waits for the LCD, time for clearing |
| `dsomod report` | the line `layers` |

## Who else has to know

The LCD's memory no longer holds the traces. libanolis's function that copies the screen (Save, SCPI) gets a copy with the layer in it; the web page reads
`/tmp/dsomod-layer` and mixes the layer in itself. The mouse pointer lies under the traces.

A picture is drawn into again three pictures later, after 50 ms at 58 a second. The web page needs longer than that to pack the screen, so it copies the traces'
picture first. `/tmp/dsomod-layer` counts the pictures (`begun`, `mine`, `pics`); a copy that took too long is made again. Without that, 2 of 6 pictures of
a real scope had a piece of the trace missing (only in the browser, not on the LCD); with it 0 of 12.

## Checked in the emulator

The emulator's display model (`emu/suniv/qemu/hw/display/allwinner-suniv-lcd.c`) got the second pipe, the palette and the transparency for this, from the kernel's driver and
the registers' description, not from a real F1C200s.

The same stopped record with the layer and without it: plain, a menu open and closed, 32 measurements, Dots, Zoom, the FFT with both channels (different only where traces cross).
Retro CRT with the FFT and after Zoom: every picture in the layer.
The FFT with the kept graticule and with a new one, after changes of its unit, its centre, the time base, and off and on: the same pictures to the pixel. Display off and on, the Spectrum screen and
back: not one pixel changed. The web page's picture and a saved PNG show the traces. Killed with `kill -9`, phoenix leaves no layer behind.
