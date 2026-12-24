# USB keyboard and mouse

A USB keyboard or mouse on the front USB port works the scope's front panel: in phoenix,
in the dsomod menu and on the web page's screen. Use a USB hub if the USB stick or a
network adapter is plugged in too.

phoenix reads only the front panel's input device. `dsomod usbkeys` (60-dsomod, started
at boot) takes every other keyboard and mouse for itself (`EVIOCGRAB`) and writes the
matching panel key into the panel's device, the same way the web page does.

Tested in the suniv emulator with QEMU's `usb-kbd`, `usb-mouse` and `usb-tablet`. On a real
scope (DSO2D15) a wireless mouse was used on the spectrum analyzer, and its pointer works there; the
rest has not been reported yet. The mouse in short steps: [guide](guides/mouse.md#the-mouse-step-by-step).

## Keys

| Keyboard | Front panel |
|---|---|
| Esc, Backspace | Menu (back); **hold 3 s: dsomod menu**, like the Menu key |
| F1 … F5 | the five side keys |
| F6 | next menu page |
| Up / Down, Enter | V0 knob, V0 knob push. Up goes up in every list: phoenix's lists go up when the knob turns clockwise, dsomod's screens go down, so the key turns it the way that fits (since 0.14.0) |
| Left / Right, Home / End | horizontal position |
| Page Up / Page Down | time base |
| Insert / Delete | trigger level up / down |
| 5 | trigger level push (to 50 %) |
| `[` `]` | CH1 position |
| `,` `.` | CH2 position |
| `-` `=` | CH1 volts/div |
| `;` `'` | CH2 volts/div |
| 1, 2, m | CH1, CH2, Math |
| t, q, d, h | Trigger, Acquire, Display, Horizontal |
| v, u, e, c | Save/Recall, Utility, Measure, Cursor |
| o, w | Decode, Wave Gen (DSO2D models) |
| a, s, r or Space, f | Auto, Single, Run/Stop, Force |
| `/` | Help |
| p, Print Screen | the USB/print key (screenshot to the stick) |

The letters are the same as the emulator's VNC keys. `x` (Default Setup in the emulator)
is left out on purpose: one wrong key would reset the scope's settings.

**Ctrl+Alt+T** opens the [Terminal](TERMINAL.md) on the scope's screen (0.11.0). While it is
open the keyboard types letters, with a layout of your choice (Ctrl+Alt+K), and presses no
panel keys. Any other key does nothing while Ctrl or Alt is held.

Keys held down repeat for the knobs only, and no faster than one step every 120 ms:
phoenix drops knob steps that come less than about 100 ms apart.

## Mouse

Since 0.14.0 a mouse has a pointer on the scope's screen. It appears when you move the
mouse and goes away 8 seconds after the last movement or click.

Three rules hold everywhere:

* the **left button** does what you point at,
* the **right button** is the Menu key: one step back, or the side menu on and off,
* the **wheel** turns the knob that belongs to the place. Without one it is the V0 knob.

### The scope's own screen

| Pointer on | Left click | Wheel |
|---|---|---|
| a key of the side menu | that key (F1 to F5) | V0 knob |
| the page number under them (`1/2`) | next page | V0 knob |
| a value in a list that is open | that value, and the list closes; a grey value does nothing | V0 knob: moves the mark, down is down |
| RUN / STOP at the top | Run/Stop | – |
| `H`, the time base | Horizontal menu | time base |
| `D`, the delay | horizontal position push (to 0) | horizontal position |
| `T`, the trigger level | Trigger menu | trigger level |
| the CH1 or CH2 box at the bottom | the channel's menu | its volts/div |
| the generator's box | Wave Gen menu (DSO2D models) | – |
| the wave area | V0 knob push | V0 knob |

A wheel that tilts turns the horizontal position everywhere.

### dsomod's screens

| Screen | What the mouse does |
|---|---|
| Logic analyzer | click, drag and zoom in the traces and the timeline ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#with-a-mouse)) |
| Spectrum | a click puts the marker on the peak that is close; the wheel zooms where the pointer is; dragging moves what is shown; a double click shows the whole range ([SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md#with-a-mouse)) |
| LCR meter, voltmeter, impedance graph, part tester | the side keys, their lists, the page number, the boxes with the settings and the lines of Calibrate can be clicked; on the impedance graph a click moves the cursor and the wheel zooms ([METER.md](METER.md#with-a-mouse)) |
| SDR | a click on a station or into the spectrum tunes there, the wheel over it changes the span; the side keys, the mode, the bandwidth and the step can be clicked ([SDR.md](SDR.md#keys-and-knobs)) |
| dsomod menu | click a line; `‹` and `›` beside a value change it; the **x** at the top right goes back |
| Terminal | the wheel scrolls back, the **x** closes it |
| Bode plot, harmonics, logger | the same as on the scope's own screen: their keys are the side menu's |

### Turning the pointer off

`MOUSE_POINTER=0` in `/etc/dsomod/dsomod.conf`, then restart. The mouse works as before 0.14.0: the
wheel is the V0 knob, the left button its push, the right button Menu.

### How it works

`dsomod usbkeys` reads the mouse and draws the pointer into the framebuffer (`ptrd.c`). It keeps the
pixels under it and puts them back when the pointer moves. phoenix and dsomod's screens paint into the
same framebuffer, so they share a small piece of memory with it (`ptr.h`, `/tmp/dsomod-usbkeys/ptr.shm`):
whoever paints takes a lock, and puts the pointer on top again before letting go. phoenix draws the
wave area about 20 times a second; there `nograb.so` puts the pointer into phoenix's picture before it
is copied to the LCD, so it does not flicker (`pptr.c`,
[PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-mouse-pointer-pptrc)).

A screen that wants the clicks connects to the socket `/tmp/dsomod-usbkeys/ptr` and names its part of
the LCD (`mouse.c`). Where no program is connected, the place decides which key of the front panel is
pressed. A click on a value of an open list is a step and a push of the V0 knob, and `nograb.so` sends the
step to the value that was clicked (`plist.c`). `make test-mouse` checks all of it on a PC: 4000 movements and paintings in random order must
leave no wrong pixel.

## Your own keys

`/etc/dsomod/usbkeys.conf`, one key per line:

```text
# CODE NAME
59 f1         # F1 (code 59) -> side key 1, already the default
45 auto       # x -> Auto
30 none       # a -> nothing
```

* `CODE` is the Linux key code. To find a key's code, set `USB_KEYS=0` in
  `/etc/dsomod/dsomod.conf`, restart, and run `dsomod keytest` on the USB console or over
  SSH.
* `NAME` is a panel key as the web page names it: `menu`, `f1` … `f5`, `page`, `ch1`,
  `ch2`, `math`, `trigger`, `acquire`, `display`, `horizontal`, `save`, `utility`,
  `measure`, `cursor`, `decode`, `wavegen`, `auto`, `single`, `run`, `force`, `help`,
  `usb`, `multi-`, `multi+`, `multi.push`, `level-`, `level+`, `level.push`, `hpos-`,
  `hpos+`, `tbase-`, `tbase+`, `ch1pos-`, `ch1pos+`, `ch2pos-`, `ch2pos+`, `ch1scale-`,
  `ch1scale+`, `ch2scale-`, `ch2scale+`; or `none`.
* The file is read at start: restart the scope after a change.

## Turning it off

`USB_KEYS=0` in `/etc/dsomod/dsomod.conf`, then restart. Keyboards and mice are then left
alone, and there is no pointer.

## Limits

* **USB controller endpoints.** The scope's USB controller (MUSB) can receive on three
  endpoints for all devices together, and the kernel gives each keyboard and each mouse one
  for good. Before 0.16.0 a hub with a USB stick, a USB network adapter, a keyboard and a
  mouse was one device too many: `int hwep alloc failed for 1x4` in the kernel's log, and the
  last one got none. Since 0.16.0 they [share one](RTLSDR.md#a-hub-at-the-scopes-port), if
  the network kernel runs and WiFi or a USB network is set up (the network script loads the
  module). In the emulator all four worked at once and no key was lost. On a real scope a
  wireless keyboard's receiver, a WiFi adapter and an RTL-SDR stick ran together.
* **First page press.** After a menu has been built again, phoenix ignores the first
  "next page" press (F6 or the panel's own key). Press it once more.
* Up to 8 keyboards and mice at once.
* A key that is held is sent once (except for knobs, see above), so there is no
  auto-repeat for buttons.
