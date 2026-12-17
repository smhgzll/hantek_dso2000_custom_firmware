# The scope's clock

The scope has no clock that runs without power. dsomod sets the time like this:

1. **At start**, from an RTC module, if you have added one ([below](#an-rtc-module)).
   Without one, the 30-date-daemon mod puts back the last time it knew, so the clock goes
   on from when the scope was switched off.
2. **With a network**, from a time server: about 6 s after the connection (WiFi client or
   wired), then every 6 hours. This is on by default and needs no settings.
3. In between, the scope's processor counts on by itself.

The compact status bar shows the time at its right end, and `--:--` while the clock was
never set. Files saved to the USB stick get this time.

With 0.12.0 the time in the status bar could stand still for minutes while the scope ran; the clock
itself was right. Fixed in 0.12.1.

On a real scope the time server and the status bar's time work. The rest was tested in the emulator only;
[Tests](#tests) says what exactly.

## Time zone

A time server sends UTC, and the scope's clock holds local time. So the scope must know
your time zone. Set it in one of these places; the last one you use counts:

| Where | What it takes |
|---|---|
| Web page → Info → Clock → **Use this computer's time zone** | the browser's zone, with its summer time rule |
| Utility → System → **Zone East** or **Zone West** | a fixed offset from a list: turn V0, push it to take one |
| `TIMEZONE=` in `dsomod_wifi.txt` | an offset (`+03:00`) or a POSIX rule (`CET-1CEST,M3.5.0,M10.5.0/3`) |
| `dsomod clock tz ZONE` on the console | the same |

* While no zone is set, the web page gives the scope your computer's zone the first time
  its Info tab is opened.
* Without any zone the clock shows UTC. The first time that happens, a message on the
  scope says so.
* A new zone moves the clock by the difference. A time that came from the `date` file on
  the USB stick or from the date daemon, with no zone set, is taken for local time and
  stays as it is.
* Zone East and Zone West are two items because phoenix's menus hold 16 choices at most.
  `-` means that the zone is in the other list, or one that only the other ways can set
  (a summer time rule, or a rarer offset such as +5:45, +6:30, +10:30, +11:00, +13:00, +14:00, −9:30).
* With a fixed offset, summer time is not followed. With a rule the hour changes at the
  next question to the time server (within 6 hours) or the next start with an RTC module,
  not at the very minute.

Names such as `Europe/Berlin` do not work: there is no zone database on the scope.

## Time server

The first of these that answers:

1. `NTP_SERVER=` in `dsomod_wifi.txt`. Then no other server is asked.
2. The network's own, if your router names one (DHCP option 42).
3. `time.cloudflare.com`, Cloudflare's free public time service.

It is not `pool.ntp.org`, as it was before: the NTP pool asks that products do not use its
plain name as their default ([ntppool.org, vendors](https://www.ntppool.org/en/vendors.html)).
You can still name it yourself with `NTP_SERVER=`.

To turn it off: web page → Info → Clock, or `NTP=0` in `dsomod_wifi.txt`, or
`dsomod-net ntp 0`. Utility → System → **Time Sync** and the web page's button still ask once when
you press them. After a failed try the scope asks again in 30 s, three times, then every
5 minutes. The checks on an answer are in
[NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#time-from-ntp-phase-3-050).

A scope set up with an older dsomod has `NTP=0` in its stored settings, because that was
the default. Turn it on once on the web page, or import `dsomod_wifi.txt` again.

In access point mode, or over the back USB port alone, there is no way to a time server.
Use the web page's **Set it from this computer**.

## An RTC module

A DS3231 or DS1307 module keeps the time on its own battery. dsomod looks for one at each
start; there is nothing to install or to set.

* **At start** the scope's clock is set from the module.
* **The module is set** whenever the clock is: by the time server, the web page, or the
  `date` file on the USB stick. A new module holds no time until then, and dsomod sees
  that from the chip's own "stopped" mark and the year.
* The module holds UTC, so a change of time zone or summer time does not touch it.

The web page → Info → Clock and `dsomod clock` show whether a module was found.
`RTC=0` in `/etc/dsomod/clock.conf` turns the search off.

### Connecting one

**This needs soldering inside the scope, and nobody has tried it with dsomod yet.** Others
have connected the same modules to the same bus for an earlier community mod
([COMMUNITY_MODS.md](COMMUNITY_MODS.md)).

| Module | Scope |
|---|---|
| SDA, SCL | the I2C bus of the calibration EEPROM (24C02) and the front panel's controller. On a 24C02, pin 5 is SDA and pin 6 is SCL |
| GND | ground (24C02: pin 4) |
| VCC | the EEPROM's supply (24C02: pin 8). Measure it first |

* Take a **DS3231**. It works from 2.3 V to 5.5 V. A DS1307 needs 4.5 V to 5.5 V, and its
  board usually pulls the bus up to that voltage, which the scope's pins may not stand.
* The EEPROM on this bus holds your scope's calibration. Back it up first (the backup
  package, [RECOVERY.md](RECOVERY.md)), and solder with the scope unplugged.
* Common DS3231 boards also carry a small EEPROM at address 0x57. It does not disturb the
  scope's chips at 0x37 and 0x50.
* Many of these boards try to charge their battery. That is meant for a rechargeable
  LIR2032; with a normal CR2032, take out the charging resistor or diode.

### What dsomod does on the bus

It only ever uses address 0x68, and every transfer names that address, so nothing can go
to the calibration EEPROM by mistake. It writes only after registers 0 to 6 have read like
a clock's: valid BCD digits, dates and weekdays. It writes the time registers and, on a
DS3231, clears the "oscillator stopped" mark. Each write is read back.

The two chips are told apart by reading past the DS3231's last register (0x12), where that
chip starts again at 0. A DS3232 is taken for a DS1307: its time is right, but its
"stopped" mark is not seen.

A scope without a module gets one read at 0x68 per start, which nothing answers.

## Commands

```
dsomod clock                 time, zone, where the time came from, the module
dsomod clock tz [ZONE]       show or set the time zone
dsomod clock set MS [ZONE]   set the clock: UTC in ms since 1970
dsomod clock save            write the clock to the module
dsomod-net ntp 0|1           time from the network, off or on
```

Web: [`/api/clock`](WEB_API.md#clock-apiclock).

| File | Holds |
|---|---|
| `/etc/dsomod/clock.conf` | `TIMEZONE`, `ZONE_MENU` (the same for the menu), `RTC` (`auto` or `0`), `HINTED` |
| `/tmp/dsomod-clock` | `SOURCE` (`ntp`, `rtc`, `browser`, `file`), `RTC`, `RTC_STATE`, since the last start |

Code: `src/dsomod/clock.c`, `rtc.c`, `ntp.c`; start: `S97dsomod.sh`, before the date daemon
(`S99`). In dsomod's safe mode the module is not read.

## Tests

| What | How | Result |
|---|---|---|
| No settings at all, wired network, after a restart | emulator, 2026-12-12 | the clock was set from `time.cloudflare.com` about 40 s after power-on, right to the second |
| RTC registers (every day to 2099, 12-hour form, nonsense refused), DS3231 and DS1307 told apart, set and read back, nothing written to another address | `make test-clock`: `rtc.c` against made-up chips on the PC | passed |
| Zone changes, summer time, a new module, start from a module, `RTC=0` | `make test-clock`, with a made-up clock | passed |
| The browser's zone as a POSIX rule, nine zones | `make test-web`; four of them also compared with the PC's zone database every half hour for five years | passed |
| Zone East and Zone West with the panel's keys; the web page's Clock card and all its buttons; `/api/clock`, also with nonsense | emulator, 2026-12-12 | worked; nonsense refused |
| Time from the network off and on; a server named by the router: one that answers, one that does not, nonsense | emulator; the router's answer was written by hand, QEMU's DHCP server names none | the router's server used, otherwise `time.cloudflare.com` |
| An RTC module (DS1307): start without the network, set by the time server, the web page and the `date` file, zone changes | emulator with `RTC=1` | the scope started with the module's time, not the saved one; the module kept UTC |
| A real module on a real scope | | **not tested** |
