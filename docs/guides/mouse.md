# The mouse, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Since 0.14.0. On a real DSO2D15 a wireless mouse was used on the spectrum analyzer: its pointer works there. Everything else on this page was tried in the emulator with virtual mice.

![A mouse pointer on the spectrum analyzer of a real DSO2D15, the mouse's receiver in the front port](../../gallery/dso2d15-spectrum-zoom-mouse.jpeg)

## 1. Plug it in

1. Any ordinary USB mouse should do, with a cable or with a USB receiver. Plug it into the **front** USB port. Nothing needs to be installed or switched on.
2. If the port is taken (USB stick, logic analyzer, WiFi or network adapter), use a **USB hub**, if you can one with its own power supply, and plug both into it.
3. Move the mouse. A white arrow appears. It goes away 8 seconds after the last movement, so that it does not cover the signal; moving the mouse brings it back.

## 2. On the normal screen

| Point at | Left click | Wheel |
|---|---|---|
| one of the five keys of the side menu | presses it | – |
| a value in a list that is open | chooses it and closes the list | moves the mark up and down |
| the page number under the keys, such as `1/2` | next page | – |
| the green **TD**, **AUTO** or red **STOP** box at the top | RUN/STOP | – |
| **H** at the top, the time base | opens its menu | changes the time base |
| **D** at the top, the delay | sets it to 0 | moves the signal left and right |
| **T** at the top, the trigger level | opens the trigger menu | moves the trigger level |
| the yellow **CH1** or green **CH2** box at the bottom | opens the channel's menu. Once more while it is open: switches the channel off | changes V/div |
| the **G** box at the bottom (D models) | opens the generator's menu | – |

The **right button** is the **MENU** key: it closes the side menu, or goes one step back.

*Example:* the trigger type. Click **T** at the top, then **Type** in the side menu, then **Pulse** in the list.

## 3. On the logic analyzer

| Do this | To |
|---|---|
| click a line of the settings on the left | select it. On **Capture**, **Save to USB** and **Exit** the click carries it out |
| click the `<` or `>` beside a value, or turn the wheel over the line | change the value |
| turn the wheel over the traces | zoom in and out; what is under the pointer stays there |
| hold the left button on the traces and move | drag them along |
| double click the traces | the whole capture; again: back to where you were |
| click the bar under the traces, or drag along it | go to that place of the capture |
| click the small arrow at the left end of the bar | hide the settings, so that the traces have the whole width; again: show them |
| click **Back**, **Forward**, **Previous**, **Next** or **Trigger** | the same as the keys F1 to F5. Back and Forward go on while you hold the button |
| click the **x** at the top right, or the right button | back to the oscilloscope |

*Example:* look at one I2C message. Click **Capture**, wait for `Captured`, turn the wheel up over a busy place until the bytes can be read, then click **Next** to go from message to message.

## 4. On the meters, the graphs and the spectrum

| Screen | What you can click |
|---|---|
| LCR meter | the keys at the right; also the boxes at the top (Frequency, Level, Resistor, Circuit, Speed) and the large reading (Measure): each opens its list |
| Voltmeter | the keys; a click on a channel's reading opens its list DC, AC, DC+AC, Off |
| Calibrate | a line of the page opens that step; **Start**, **Save** and **Cancel** at the right |
| Impedance | the graph: the cursor goes there, drag it along the curve. Wheel: zoom around the pointer. Double click: the whole range again. A resonance in the list: the cursor goes to it |
| Part Tester | in the transistor test a click anywhere on the page goes to the next step |
| Spectrum | a click puts the marker on the peak nearest to it. Wheel: zoom around the pointer. Drag: move. Double click: the whole range. A wheel that tilts moves the centre |
| dsomod menu, Terminal | click a line; the **x** at the top right goes back. In the Terminal the wheel scrolls |

## If it does not work

| What you see | What to do |
|---|---|
| No pointer when you move the mouse | Unplug it and plug it in again. If there is a hub: try the mouse alone in the front port |
| It works alone, but not with the other things on the hub | The scope's USB controller has only a few channels for all devices together. From 0.16.0 keyboards and mice share one of them, if the network is set up. With an older version, or without the network, unplug one: a network adapter takes the most of them, and a keyboard with a touchpad counts as two devices |
| No pointer, also alone | Is `USB_KEYS=0` or `MOUSE_POINTER=0` in `/etc/dsomod/dsomod.conf`? Otherwise please report it, with the mouse's name |
| A click on a value in a list does nothing | The scope closes its own lists 3 seconds after the last key or turn of the wheel. Open the list again. A grey value cannot be chosen |
| You do not want a pointer | `MOUSE_POINTER=0` in `/etc/dsomod/dsomod.conf`, then restart: the wheel is the V0 knob and the left button its push, as before 0.14.0 |

Everything else, with the keyboard's keys: [docs/USB_INPUT.md](../USB_INPUT.md).
