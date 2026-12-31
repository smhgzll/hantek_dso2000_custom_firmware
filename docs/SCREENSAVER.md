# Screen saver: clocks, the weather, a winter's night

[← Back to the README](../README.md) · [All documents](README.md)

When the scope has nothing to do it can show a large clock in place of an empty grid. It is off
until you switch it on. On a real DSO2D15 all five pictures and the start by itself were seen on
one evening (2026-12-24). A WiFi adapter stopped to send several times that
evening; that is repaired ([WiFi and the saver](#wifi-and-the-saver)). It came with 0.17.0.

| Saver | What it shows |
|---|---|
| **Flip Clock** | metal flaps that fall over, for the hour, the minute, the date, the temperature and the seconds |
| **Metal Dial** | a wrist watch's dial in brushed blue metal with three hands, the date and the weather beside it |
| **Weather** | the sky as it is outside: sun, moon and stars, clouds, fog, rain, snow, lightning; the temperature and five days |
| **Winter** | falling snow, a snowman, a decorated tree with lights that change, a house; the days until the new year, the last day counted in seconds, and fireworks in the first ten minutes of the year |
| **Scope Clock** | a clock drawn with a green beam that fades, and a Lissajous figure that turns |
| **Mix** | another one every ten minutes; Winter only from December to February, Weather only when there is one |

| | |
|---|---|
| ![Flip Clock: metal flaps show 13:26, below them the date, 13 degrees and the seconds](../gallery/scope-saver-flip.png) | ![Metal Dial: a dial in brushed blue metal with three hands, the date and the weather beside it](../gallery/scope-saver-dial.png) |
| Flip Clock | Metal Dial |
| ![Weather: a large clock in front of a cloudy sky, below it the forecast for five days](../gallery/scope-saver-weather.png) | ![Winter: a snowy night with a snowman, a decorated tree and a house, the clock and the days until the new year](../gallery/scope-saver-winter.png) |
| Weather | Winter |
| ![Scope Clock: a clock and a Lissajous figure drawn in green like on an old scope](../gallery/scope-saver-scope.png) | |
| Scope Clock | |

The pictures are from the [emulator](FEATURES.md#qemu-emulator), with London as the city.

## Switch it on

1. Press **Utility**, then the button beside **System**.
2. Turn to page 2 with the button at the bottom, and press the button beside **Screen Saver**.
3. Press the button beside **Start After**. A list opens. Turn **V0** to the time you want, for example `5 min`, and
   **push V0** to take it. (More presses of the same button go down the list too; without the push nothing changes.)
   `Off` means that it never comes by itself.
4. Choose one in the list of **Saver** in the same way.
5. **Start When**: when it may come.

   | Choice | It comes when |
   |---|---|
   | `No Signal` | every channel that is on moves by less than half a division, over ten records in about 2.5 seconds, or the scope is stopped |
   | `Channels Off` | CH1 and CH2 are both off |
   | `Always` | whatever is on the screen |

6. **Show Now** shows it at once, to try it. The picture takes some seconds to draw the first time.

**To close it:** press any key, turn any knob but V0, or move the mouse. That key does nothing else, and all
settings of the scope are as they were.

**To change it while it is on:** turn **V0**. The one you stop at is kept as the setting.

The other two items: **Weather** (`Off`, `Celsius`, `Fahrenheit`) and, on page 2, **Hours** (`24 h`, `12 h`).
All of it is on the web page too: tab **Info**, card **Screen saver**.

### It never comes

* while a trigger is waited for (sweep Normal or Single, running)
* while a program is connected to the SCPI port 5025, or the web page or a program there reads measurements or records
* while the logger writes, or MQTT sends the readings
* with `No Signal`, while the scope's measurements are switched off (`:MEASure:ENABle OFF`): it judges by them
* over another screen of dsomod (spectrum, radio, meter, logic analyzer, camera and so on)
* while the [display is switched off](DISPLAY_OFF.md)

It then looks again every 30 seconds. While it is on, phoenix (Hantek's program) takes no records;
when a program connects or starts to measure over the network, the saver closes by itself.

## The weather

The scope needs the [network](kernel.md) with a way to the internet, and a city:

1. Open the web page and go to the tab **Info**.
2. In the card **Screen saver** write the city into **City for the weather**, for example `London`, and press **Save**.
3. After some seconds the line below shows the weather, for example `London: 13 °C, Overcast`. The first
   match is taken. When that is a place of the same name elsewhere, take a larger town near you.

On the console: `dsomod saver city London`, and `dsomod saver city -` for none.

**What leaves the scope:** nothing until you set a city. Then the scope asks [Open-Meteo.com](https://open-meteo.com/) over
HTTPS for the city's place, once, and after that for the weather there, every 30 minutes and only while a saver is on.
The place is rounded to a tenth of a degree (about 10 km). No key, no account, no name of the scope. Their server sees your
internet address, as every web server does. An empty field, or **Weather** → `Off`, ends it.

The weather data are from Open-Meteo.com under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); the free service is for
non-commercial use. The savers show the name beside the data.

The clock comes from the network too ([CLOCK.md](CLOCK.md)); without one it has to be set at each start, or by a clock module.

## Messages

| Message | What to do |
|---|---|
| `Screen saver: a moment…` | nothing, the picture is being drawn |
| `Screen saver: close … first` | another screen of dsomod is open; close it |
| `Screen saver: phoenix's hooks are not running` | dsomod's part in phoenix is off: [Hook Report](PHOENIX_HOOKS.md) |
| `Screen saver: not enough memory` | close other things on the scope, or restart it |
| `The clock is not set: Utility, System, Time Sync` | no time from the network yet; press **Time Sync** |
| `No city is set: web page, Info tab, Screen saver` | set a city as above, or take another saver |
| `Weather is off: Utility, System, Screen Saver` | **Weather** → `Celsius` or `Fahrenheit` |
| `Weather: no internet connection (…)` | the scope has no network, or no name server: **Utility → System → Net Info** |
| `Weather: the weather service does not answer`, `… says 429` or another number | their server; it is asked again after five minutes |
| `Weather: set the clock first (Utility, System, Time Sync)` | the certificate cannot be checked without the right date |
| `Weather: the weather service's certificate is not known` | the connection is not to their server, or they have a new kind of certificate; nothing is shown then |
| `Weather: no city with the name … was found` | another spelling, or a larger town |

## WiFi and the saver

On the real scope the WiFi adapter (AR9271, TP-Link TL-WN722N v1) stopped to send while a saver was on, in
the hub and also plugged in directly. The scope went on, but it was not reachable any more, and closing the
saver did not help. It happened when whole pictures of the saver, 1.2 MB each, were sent to a browser or a
program one after the other: the web page's **Scope** tab does that. Other data at 1.3 to 1.6 MB a second did not stop
the adapter, neither with a saver nor without.

The cause is not the saver but a mistake in the kernel's USB driver. A device that takes longer than 16 ms
for a packet was never sent anything again. With 0.16.0, whose hub module lays the USB chip's
buffers out in another way, this could happen to a WiFi adapter ([how](RTLSDR.md#a-hub-at-the-scopes-port)).

Since 0.17.0 three things are there against it:

* The hub module puts that mistake right. On the real scope whole pictures were sent as fast as they went, 0.8 MB a second,
  while savers were on: in two runs of 80 and 90 seconds the network was never gone, and the adapter had taken too long
  26 times. With the correction switched off the adapter stopped 5 seconds later in one run; in another, of 35 seconds, it did not.
  In the emulator a USB stick that takes nothing for 40 ms again and again shows the same.
* While a saver is on, the web page gets one picture in three seconds. This was tried for 25 seconds only.
* `dsomod-net` asks the router now and then. When it does not answer four times in a row, the adapter
  is started again by itself. On the real scope that brought the network back each time, within about a
  minute; when much was still being sent, the adapter stopped again and took longer.

If the network is gone and does not come back within two minutes, take the adapter out, wait 5 seconds and put it in again.
Closing the web page while a saver runs avoids the case.

## Files and commands

`dsomod saver show`, `off`, `status` (JSON), `weather` (asks now), `city NAME`, and
`set after MINUTES`, `set saver flip|dial|weather|winter|scope|mix`, `set when signal|channels|always`,
`set weather off|c|f`, `set hours 24|12`. Settings: `/etc/dsomod/saver.conf`. The web page uses
[`/api/saver`](WEB_API.md#endpoints).

| File | |
|---|---|
| `src/dsomod/saver.c` | when it comes, and the process that runs it |
| `src/dsomod/saver_draw.c`, `vg.c` | the pictures: drawn by the program, there are no image files; `vg.c` fills outlines with smooth edges in integer arithmetic, the processor has no floating point unit |
| `src/dsomod/weather.c`, `wx_ca.h` | the weather; the two root certificates its connection is checked with, made by `scripts/mkca.py` |
| `src/dsomod/vfonts.h` | the letters' outlines ([FONTS.md](FONTS.md)) |

Only what moves is drawn again, and the drawing never takes more than a third of the processor: a picture
that costs more comes less often. On the real scope the first picture takes 2.5 to 5 seconds; after that
there were 3 to 14 a second, fewer while the web page shows the screen. When the process dies, phoenix draws its own screen again.

`make test-saver` draws all of them on a PC, at 21 moments, and checks that everything that was drawn also reaches the
display; it feeds the weather reader 200,000 damaged answers. `emu/suniv/tests/saver.py` checks in the emulator
when it comes, how it closes, and the menu.
