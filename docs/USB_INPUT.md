# USB keyboard and mouse

A USB keyboard or mouse on the front USB port works the scope's front panel: in phoenix,
in the dsomod menu and on the web page's screen. Use a USB hub if the USB stick or a
network adapter is plugged in too.

phoenix reads only the front panel's input device. `dsomod usbkeys` (60-dsomod, started
at boot) takes every other keyboard and mouse for itself (`EVIOCGRAB`) and writes the
matching panel key into the panel's device, the same way the web page does.

Tested in the suniv emulator with QEMU's `usb-kbd` and `usb-mouse`. Not tested on a real
scope yet.

## Keys

| Keyboard | Front panel |
|---|---|
| Esc, Backspace | Menu (back); **hold 3 s: dsomod menu**, like the Menu key |
| F1 … F5 | the five side keys |
| F6 | next menu page |
| Up / Down, Enter | V0 knob left / right, V0 knob push |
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

| Mouse | Front panel |
|---|---|
| wheel | V0 knob |
| horizontal wheel (tilt) | horizontal position |
| left button | V0 knob push |
| right button | Menu (back) |

The pointer itself does nothing: phoenix has no pointer.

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
alone.

## Limits

* **USB controller endpoints.** The scope's USB controller (MUSB) has five endpoints for
  all devices together. A keyboard and a mouse each need an interrupt endpoint. In the
  emulator, a hub with a USB stick, a USB network adapter, a keyboard and a mouse was one
  device too many: the kernel said `int hwep alloc failed for 1x4` and the last device
  got no endpoint. The same kernel driver runs on the real scope. A keyboard with a
  built-in touchpad counts as both.
* **First page press.** After a menu has been built again, phoenix ignores the first
  "next page" press (F6 or the panel's own key). Press it once more.
* Up to 8 keyboards and mice at once.
* A key that is held is sent once (except for knobs, see above), so there is no
  auto-repeat for buttons.
