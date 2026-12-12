# External module (ESP32 / RP2040)

An **external module** is a small microcontroller board, an ESP32 or an RP2040, that
gives the scope what it does not have itself: a few 3.3 V digital outputs and inputs,
a PWM output, a frequency counter on a pin, single pulses, and readings such as
temperatures or ADC voltages. It is plugged into the front USB port, or it is on Wi-Fi.

It is an [experimental feature](EXPERIMENTAL.md) (`EXT`) and **optional**: nothing else in
dsomod needs it, and nothing of it runs until it is turned on and used.

Status: **tested with a simulated module only**, in the suniv emulator: over TCP and over
the emulator's FTDI USB serial adapter ([Tests](#tests)). No real ESP32 or RP2040 board
has been tried yet. The reference firmware compiles against stand-in Arduino headers on
a PC, not yet with the real Arduino cores.

> **3.3 V only.** The module's pins are the microcontroller's own pins. Never connect them
> to the scope's probe tips, to the circuit under test above 3.3 V or below 0 V, or to
> anything that can push current into them. The scope's USB port powers the board: keep
> what the board drives small (a few LEDs, logic inputs).

## What you need

* A board with **native USB** (the USB port is the microcontroller's own), or one with an
  **FTDI** USB serial chip:

  | Board | USB as seen by the scope | Works over USB |
  |---|---|---|
  | Raspberry Pi Pico, Pico W, other RP2040 boards | CDC-ACM | yes |
  | ESP32-S3, ESP32-S2, ESP32-C3 boards on their native USB port | CDC-ACM | yes |
  | Boards with an FTDI FT232R / FT230X / FT2232 | FTDI | yes |
  | ESP32 DevKit (classic ESP32) with a CP2102 or CH340 chip | CP210x / CH34x | **no**: use Wi-Fi |

  Neither of the scope's kernels has USB serial drivers, so dsomod drives the port itself
  through usbfs, and it knows these two kinds only. A CP210x or CH340 board can still be
  a module over Wi-Fi (ESP32), or with the reference firmware's protocol on another link
  you add yourself.
* The **reference firmware** from this repository,
  [`workspace/ext/firmware/dsomod_ext`](../workspace/ext/firmware/dsomod_ext), put on the
  board once from a PC (below). Any other firmware that speaks the
  [protocol](#protocol) works too.

## Putting the firmware on the board

With the Arduino IDE: open `dsomod_ext/dsomod_ext.ino`, choose the board, upload. Board
packages:
* RP2040: "Raspberry Pi Pico/RP2040" by Earle F. Philhower (arduino-pico).
* ESP32: "esp32" by Espressif, version 2.x or 3.x.

With arduino-cli, for example:

```sh
cd workspace/ext/firmware
arduino-cli compile -b rp2040:rp2040:rpipico dsomod_ext
arduino-cli upload  -b rp2040:rp2040:rpipico -p /dev/ttyACM0 dsomod_ext
arduino-cli compile -b esp32:esp32:esp32s3 dsomod_ext
```

Before that, look at two things in the sketch:
* **`PINS`** in `dsomod_ext.ino`: which of the board's pins are the protocol's pins 0..7,
  per board kind. The defaults keep away from the pins the boards use themselves (flash,
  boot straps, USB), but check them against your board.
* **`config.h`** (ESP32): `WIFI_SSID` and `WIFI_PASSWORD` make the module join a network and
  also answer on TCP port 5555. Leave them empty for USB only. Do not commit a password:
  keep the edited copy on your PC.

Readings (`READ?`) of the reference firmware: `temp`, the chip's temperature in °C (only
roughly the air's; the classic ESP32's sensor may not give a useful value), and `adc0` to
`adc2`, three ADC pins in mV:

| Board | Pins 0..7 | ADC pins |
|---|---|---|
| RP2040 | GP2..GP9 | GP26, GP27, GP28 |
| ESP32-S3, ESP32-S2 | GPIO 4, 5, 6, 7, 15, 16, 17, 18 | GPIO 1, 2, 3 |
| ESP32-C3 | GPIO 4, 5, 6, 7, 10, 1, 0, 3 | GPIO 0, 1, 2 |
| ESP32 | GPIO 25, 26, 27, 32, 33, 13, 14, 4 | GPIO 34, 35, 36 |

(On the ESP32-C3, GPIO 1 and 0 are both ADC pins and pins 5 and 6: use them as one or the
other.)

## Turning it on

1. Turn the feature on: dsomod menu → Tools → Features → `Ext module`, or the web
   page's Info → Features, or `dsomod feature on EXT` and
   `dsomod phoenix-restart`.
2. Tell dsomod where the module is, in `/etc/dsomod/dsomod.conf`:
   * `EXT_LINK=usb` (the default, nothing to write): the first CDC-ACM or FTDI device on
     the front port.
   * `EXT_LINK=tcp:192.168.1.60:5555`: a module on the network. A host name works too
     (looked up through the DNS servers in `/etc/resolv.conf`).

The USB port is also where the USB stick, a keyboard, a Wi-Fi or Ethernet adapter and the
logic analyzer go; with a USB hub they can be there together.

## Using it

**On the scope: Utility → System → Ext Module**, Off or On. On shows the module's
readings at the top left of the wave area, read once a second:

```
Ext: rp2040 0.9.0
temp            27.4 C
adc0            1650 mV
adc1               3 mV
adc2               2 mV
```

When the module does not answer (unplugged, the network gone) the box says why in red,
and dsomod asks again every 2 seconds: a module plugged in again is found again. On
stays on until you turn it off, also from the web page or the console; the item
follows.

**On the web page: Info → External module** (shown while the flag is on): the link, the
module's `HELLO?`, its readings (from the scope's own reads while they are shown, else
read when the tab asks), a button to show or hide them on the scope, and a line to send
any [command](#protocol) with its answer below.

**From the console:**

```sh
dsomod ext status                 # the link, HELLO? and CAPS?
dsomod ext read                   # the readings, one per line
dsomod ext ask GPIO 0,1           # any command; prints the answer line
dsomod ext ask FREQ? 3
dsomod ext devices                # USB devices that can be a module
dsomod ext show 1                 # the readings in the wave area (as the menu item)
dsomod ext show 0
```

`dsomod ext ask` exits with 1 when the answer is `ERR ...` or there is none.

**From a PC** ([WEB_API.md](WEB_API.md#external-module-apiext)): `GET /api/ext` for the
readings, `POST /api/ext` with `c=COMMAND` for a command, `show=0|1` for the scope's
display. Both answer 403 while the flag is off.

Commands from the menu, the web page and the console take turns (a lock), one command
at a time, so the answers never mix.

## Protocol

Version 1. Plain text lines at 115200 baud 8N1 (CDC-ACM ignores the speed) or over TCP:
one command line, ending in `\n`; one answer line, ending in `\r\n` or `\n`. At most
200 characters, printable ASCII. Commands are upper case, numbers decimal. dsomod waits
2.5 seconds for an answer.

| Command | Answer | |
|---|---|---|
| `HELLO?` | `DSOMOD-EXT 1 <board> <version>` | what dsomod asks first; a module that answers anything else is not used |
| `CAPS?` | `READ,GPIO,PWM,FREQ,PULSE` | what this module does |
| `READ?` | `name=value unit;name=value unit;...` | up to 8 readings; names `[A-Za-z0-9_]`, at most 12 characters; the unit may be left out |
| `GPIO n,v` | `OK` | pin n to an output, low (0) or high (1) |
| `GPIO? n` | `0` or `1` | pin n as an input (no pull-up) |
| `PWM n,hz,duty` | `OK` | a square wave on pin n; `hz` 0 stops it; `duty` 0 to 100 %, decimals allowed |
| `FREQ? n` | the frequency in Hz | rising edges on pin n counted for one second (the answer takes a second) |
| `PULSE n,us` | `OK` | pin n high for 1 to 1,000,000 µs, then low |
| anything else | `ERR unknown command` | |
| wrong numbers | `ERR <what is wanted>` | e.g. `ERR GPIO pin,0|1 (pins 0..7)` |

The reference firmware's limits:
* PWM on the RP2040: 100 Hz to 1 MHz; every PWM pin runs at the frequency set last
  (arduino-pico has one setting for all); 1000 steps of duty up to 125 kHz, fewer above.
* PWM on an ESP32: up to 40 MHz; 10 bits of duty up to 78 kHz, fewer above (1 bit at
  40 MHz). One LEDC channel per pin: on the ESP32-C3 (6 channels) pins 6 and 7 answer
  `ERR` with core 2.x.
* `FREQ?` counts with an interrupt per edge, so above some 100 kHz it counts too few (not
  measured).

The protocol code is
[`ext_proto.cpp`](../workspace/ext/firmware/dsomod_ext/ext_proto.cpp), without Arduino
calls: the sketch hands it the board's functions (`ExtHal`). To give a module more
readings, change `hal_read` in the sketch (say, a sensor on I2C). Another
microcontroller works as long as it answers these lines.

## Tests

`make test-ext` in `workspace/custom_fw` (no board needed):
* the firmware's protocol code, compiled for the PC with a fake looped-back board,
  against the test vectors in
  [`protocol_v1.txt`](../workspace/ext/protocol_v1.txt): 28 passed;
* the sketch type-checked for the RP2040 and for the ESP32 with core 2.x and 3.x,
  against stand-in Arduino headers (`firmware/test/arduino_stub`; not the real cores);
* the simulator against the same vectors: 26 passed.

The simulator,
[`workspace/ext/sim/dsomod_ext_sim.py`](../workspace/ext/sim/dsomod_ext_sim.py), is a module
in Python: pins 0..7 looped back (`GPIO?` gives what `GPIO` set, `FREQ?` what `PWM` set),
a slowly changing temperature, battery voltage and ADC value, and how many commands it
answered. `--listen PORT` is a module on the network; `--connect HOST:PORT` connects to a
socket, such as the emulator's serial adapter.

In the emulator ([emulator.md](emulator.md)), with the simulator:

| Test | Result |
|---|---|
| TCP: `EXT_LINK=tcp:10.0.2.2:5555`, the simulator listening in the container | `status`, `read`, `GPIO`/`GPIO?`, `PWM` then `FREQ?` (1.06 s), `ERR` answers with exit code 1; a tab in the command refused |
| USB: `EXTSERIAL=5556` (QEMU's FTDI adapter, 0403:6001, on hub port 1.6), `EXT_LINK=usb` | `devices` lists it; the same commands through usbfs; `FREQ?` 1.12 s |
| Utility → System → Ext Module On | the readings at the top left, renewed every second, over TCP and over USB |
| the simulator stopped, then started again | the box says "cannot reach ... (Connection refused)"; readings again within 2 s of it coming back |
| the USB adapter pulled out and put back (QMP `device_del`, `device_add`) | "no module on USB"; found again after it was enumerated |
| web page: Info → External module | readings, `PWM 4,1000,25` → `OK`, `FREQ? 4` → `1000`, `GPIO 9,1` → the `ERR`; Show/Hide |
| `POST /api/ext show=1`, then `show=0`, with the menu that has the item open | the item went to On, then Off, within a second |
| four `POST c=PWM i,...` at once, then four `FREQ? i` at once, while the readings are shown | each got its own answer (1000, 2000, 3000, 4000) |
| the flag off | `/api/ext` answers 403 |

Not tested: real RP2040 and ESP32 boards (their USB descriptors, the ESP32's
USB-Serial-JTAG, the timing of real `FREQ?` and `PULSE`), the reference firmware built
with the real Arduino cores, a module on Wi-Fi.

## How it works

[`ext.c`](../workspace/custom_fw/src/dsomod/ext.c):
* Every command opens the link, sends one line, reads one answer line and closes the
  link again, under a lock (`/tmp/dsomod-ext.link`). A module that is unplugged and
  plugged in again is simply found at the next command.
* USB: the device is found in `/sys/bus/usb/devices`: an FTDI chip by its vendor and
  product ID (0403:6001, 6010, 6011, 6014, 6015), CDC-ACM by a communication interface of
  class 02, subclass 02 (not protocol ff, which is RNDIS, a network adapter) followed by
  its data interface (class 0a). An interface that a kernel driver holds is left alone,
  and nothing is sent to any other device.
* The interface is claimed through usbfs (`/dev/bus/usb/BBB/DDD`, made in `/tmp` if mdev
  did not make it). CDC-ACM: 115200 8N1, DTR on and RTS off (an ESP32's native USB resets
  the chip on some RTS and DTR changes). FTDI: reset, DTR on, no flow control, 115200 8N1;
  the two status bytes at the start of each packet are dropped.
* TCP: a non-blocking connect with 2 seconds to succeed. A host name is looked up with
  dsomod's own DNS client (a static binary cannot use the C library's resolver).
* Utility → System → Ext Module runs `dsomod ext run --bg`, a job that asks `HELLO?`, then
  `READ?` once a second; the readings go to the wave area (overlay panel `ext`) and to
  `/tmp/dsomod-ext.read` (the time and the line, for the web page), its state to
  `/tmp/dsomod-ext.state` (`SHOWN`, `PID`, `HELLO`, `ERROR`).
* When the readings are turned on or off from the web page or the console, the menu item
  follows through `/tmp/dsomod-menusync` ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md)).

Limits:
* One module at a time.
* The readings are polled once a second: they are not tied to the scope's records or
  trigger, and there is no streaming.
* A command waits for the one before it (a `FREQ?` holds the others for a second).
