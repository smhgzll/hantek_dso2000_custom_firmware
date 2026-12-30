# The traces in a layer of the display engine

State: 2026-12-30, after 0.21.0. Runs in the emulator. **Not tried on a real scope yet**: neither the speed nor the colours on the LCD are proven there.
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

## When the old way is used

Frame by frame, and without a message: Zoom, XY, an afterglow in rainbow colours (Spectrum HD), a screen over the whole wave area
(Spectrum, radio, screen savers), Hantek's own look (theme `stock`), and whatever draws over all of the traces at once. For good, with a reason in `dsomod report` (`layers`): another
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

## Checked in the emulator

The emulator's display model (`emu/suniv/qemu/hw/display/allwinner-suniv-lcd.c`) got the second pipe, the palette and the transparency for this, from the kernel's driver and
the registers' description, not from a real F1C200s.

The same stopped record with the layer and without it: plain, a menu open and closed, 32 measurements, Dots, Zoom. Display off and on, the Spectrum screen and
back: not one pixel changed. The web page's picture and a saved PNG show the traces. Killed with `kill -9`, phoenix leaves no layer behind.
