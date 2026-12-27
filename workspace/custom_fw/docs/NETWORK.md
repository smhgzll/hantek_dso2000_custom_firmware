# WiFi / network support: design notes (2026-12-06)

Goal: plug a **TP-Link TL-WN722N v1 (Atheros AR9271, `ath9k_htc`)** into the front USB port, and the scope joins the network.
Second supported dongle: **Ralink RT5370 (`148f:5370`, `rt2800usb`, firmware `rt2870.bin`)**.
The WiFi settings are read from a text file on a USB stick and stored on the scope.

## Findings

| Topic | Status | Evidence |
|---|---|---|
| TCP/IP in the stock kernel | **NO** – `# CONFIG_INET is not set`, `# CONFIG_NETDEVICES is not set`, `# CONFIG_WIRELESS is not set` | Hantek GPL source `.config`; no "protocol family 2" in the stock dmesg |
| Can it be added as a module? | **No** – `CONFIG_INET` is a bool and must be built in → **the kernel must change** | |
| Kernel source | ✔ Hantek GPL package `SourceCode.rar` → `linux_220412.tar.gz` (5.2.0-licheepi-nano + `.config`) | `workspace/extracted/sources/` |
| Build with a modern toolchain | ✔ built with gcc 12 (stock 2.97MB, with networking 3.29MB; kernel partition 6MB) | `kernel/build.sh stock\|net` |
| Hantek's closed modules (FPGA SPI, keypad, usbtmc) | ✔ **ABI compatible**: when their sources are built against the stock config and the network config, the object code is bit-for-bit identical, and `struct module` is the same | `kernel/abi_check.sh` |
| vermagic | ✔ `5.2.0-licheepi-nano mod_unload ARMv5` – the same; MODVERSIONS is off | |
| Wireless modules | ✔ built: cfg80211, mac80211, ath9k_htc (+rtl8xxxu, rt2800usb, mt7601u, hwsim), USB-Ethernet (asix, ax88179, r8152, cdc_ether) | `kernel/build/out-net` |
| Userspace | ✔ already on the scope: `wpa_supplicant` 2.6 (nl80211, libnl, libcrypto), `wpa_passphrase`, `hostapd`, `iw`, `udhcpc`, `dropbear`, `lighttpd`, `/www` (LXI), a `wlan[0-9]` rule in mdev | DSO2C10 dump rootfs |
| Tools to write the kernel | ✔ on the scope: `flash_erase`, `nandwrite`, `nanddump`, `flashcp` | |
| USB controller | MUSB (a single OTG port; front/back port selected by a GPIO mux), 5 TX + 5 RX EP (not counting ep0; 4+4 is the H3 configuration, which suniv does not use), 512B FIFO, PIO. QEMU model: `emu/suniv` (`allwinner-suniv-musb`). `ath9k_htc` needs 2 OUT + 2 IN pipes → **it fits**. Speed: expect a few Mbit/s (PIO, 408MHz) | `drivers/usb/musb/sunxi.c` |
| Front port current | **unknown** – the schematic shows no limit; the AR9271 draws ~250-300mA on TX. Test in the field | |
| phoenix network feature | phoenix does **not listen** on any TCP port (netstat in the emulator). SCPI-over-LAN will need a bridge later | |
| AndrewBCN/Hantek_DSO2x1x_Linux | A separate Buildroot Linux that boots from RAM via FEL. It does not touch the NAND, does not mention phoenix, and has no network/WiFi | GitHub README |
| Stock mdev bug | The `wlan[0-9] … @(/etc/mdev/mount.sh $INTERFACE)` rule in `mdev.conf` calls the script without a mount point → an **endless loop** that runs `mount`+`dbus_snd` once a second for each wlan interface. 70-network adds a harmless `wlan[0-9]*` rule at the top (removing it restores the file exactly) | `ps` in the emulator: 4× `mdev net` |
| dropbear 2017.75 | ecdsa / rsa keys work, **ed25519 is not supported** (it arrived in 2020.79) | tested in the emulator |

## Architecture (implemented: mod `70-network`, phase 0, verified in the emulator)

```
USB stick: dsomod_wifi.txt ──┐
                             ▼  (dsomod watch, when the USB stick is plugged in)
            /etc/dsomod/wifi.conf  +  /etc/dsomod/wpa_supplicant.conf (with the PSK hash)
            the password in the file on the USB stick is deleted → dsomod_wifi.txt.applied
                             │
WiFi dongle plugged in ──────▼  mdev: wlan0 added
   modprobe ath9k_htc (firmware: /lib/firmware/htc_9271-1.4.0.fw)
         rt2800usb (RT5370, firmware: /lib/firmware/rt2870.bin)
   wpa_supplicant -B -D nl80211 -i wlan0 -c /etc/dsomod/wpa_supplicant.conf
   udhcpc -i wlan0 (or a static IP)
   → dropbear (SSH: admin + password, root by key only) + dsomod web (screen/panel/colors from a browser)
   + SCPI: TCP 5025 (the raw socket protocol of LAN instruments) and over web/SSH
   + time from NTP, mDNS (<hostname>.local), network over the back USB port (phase 3)
Menu → "Network": status, SSID, IP, signal; Connect/Disconnect; AP mode
```

Example `dsomod_wifi.txt`:

```
SSID=MyNetwork
PASSWORD=secret-password
COUNTRY=TR
IP=dhcp              # or 192.168.1.50/24
#GATEWAY=192.168.1.1
#DNS=1.1.1.1
SSH=1                # ssh admin@<IP>, same password as the web page; authorized_keys, if present, is copied to root
#SSH_PASSWORD=0      # turns off password login (key only)
WEB=1                # web page (http://<scope>/), on by default
#WEB_PASSWORD=...    # web + SSH password, 6-63 printable ASCII, not "admin"; without it the web page asks for one
#WEB_PORT=80
#WEB_TERMINAL=0      # the web page's Terminal tab (a root shell): 0 never, 1 always; without it as SSH with a password
#HTTPS=1             # the web page over TLS as well: https://<scope>/ (off by default; needs WEB=1)
#HTTPS_PORT=443      # not WEB_PORT or SCPI_PORT
#HTTPS_REDIRECT=1    # http:// requests from other hosts are sent to https://
#SCPI_PORT=5025      # SCPI over the network (raw TCP, as on LAN instruments; optional password: Utility > System > SCPI Lock); 0 = off; needs WEB=1
#MODE=ap             # the scope broadcasts its own WiFi (hostapd), no router needed
#NTP=0               # no time from the network (default 1: after the connection, then every 6 h)
#NTP_SERVER=192.0.2.1  # your own time server, and no other
#TIMEZONE=+03:00     # or a POSIX TZ string: CET-1CEST,M3.5.0,M10.5.0/3
#MDNS=1              # <hostname>.local and DNS-SD services (on by default)
#USB_NET=ecm         # network over the back USB port: ecm (Linux, macOS) or rndis (Windows); turns the USB console off
#USB_NET_IP=192.168.7.1
#FIREWALL=1          # packet filter in front of the services; needs the firewall kernel (docs/SECURITY.md#the-firewall)
```

Note: there is only one front port. Let the scope read the file from the USB stick first, then plug in the dongle (the author's suggested flow). With a hub, both can be plugged in at the same time.

## Usage

1. `make upk` (`70-network` is in config.mk) – the mod installs the network kernel's modules (`kernel/stage_modules.sh`:
   cfg80211, mac80211, the ath9k_htc stack, the rt2800usb stack, rtl8xxxu, mt7601u,
   usbnet/asix/ax88179/r8152/cdc_ether),
   the open-source AR9271 firmware (`ath9k_htc/htc_9271-1.4.0.fw`), the Ralink firmware for the
   RT5370 (`rt2870.bin`, 8 KB, binary only) and, since 0.5.0, the Realtek (`rtlwifi/*.bin`) and
   MediaTek (`mt7601u.bin`) firmware. All firmware files come from linux-firmware; their licenses
   are in `/usr/share/dsomod-net/`. The RT5370's USB ID comes from `CONFIG_RT2800USB_RT53XX=y`
   (`kernel/net.config`; the option only adds IDs to `rt2800usb.c`).
2. Put `dsomod_wifi.txt` (example: `/usr/share/dsomod-net/dsomod_wifi.txt.example`) and,
   if you want, `authorized_keys` (ecdsa/rsa) on a USB stick, and plug it into the front port → the settings are imported, and the file is renamed to `.applied`.
3. Remove the stick and plug in the dongle → the scope connects. Status: menu → Network, or `dsomod-net status` from the USB console.

Components:

| File | Role |
|---|---|
| `/usr/sbin/dsomod-net` | `import`, `daemon`, `stop`, `reconnect`, `enable/disable`, `status` |
| `/etc/init.d/S98network.sh` | starts the daemon at boot |
| `/etc/dsomod/network.conf` | settings (no password, only the WPA PSK hash; it is *not sourced* as shell) |
| `/etc/dsomod/ssh/` | persistent dropbear host key (`/etc/dropbear` is linked to tmpfs) |
| `/etc/dsomod/web_password` | password of the web page and of the SSH user `admin` (600; `admin` if the file is missing, which only reaches the "set a new password" form) |
| `/etc/passwd`, `/etc/shadow` → `admin` | `dsomod ssh-user`: uid 0, GECOS `dsomod admin`, `$5$` (SHA-256 crypt) hash; the uninstaller removes it |
| `/usr/bin/dsomod web` | web server (in the binary of mod 60-dsomod; the daemon starts it) |
| `/tmp/dsomod-net/` | `status` (KEY=VALUE, read by the menu), `log`, pids, `tick` fifo |
| `/usr/share/dsomod-net/udhcpc.script` | replaces the stock script (no dbus/avahi side effects) |

Behavior: every 2 s (`read -t` on the fifo, so it starts no processes while idle) the daemon checks
for the settings file on the USB stick and for wlan*/eth*/usb* interfaces. When a dongle is plugged in,
it starts wpa_supplicant (or hostapd+udhcpd in AP mode) + udhcpc; when the dongle is removed, it cleans up.
When it gets the first IP, it starts dropbear. Before that, it syncs the `admin` account with the web
password using `dsomod ssh-user`. If `SSH_PASSWORD=0`, dropbear runs with `-s` (key only), and then
`authorized_keys` is required. At the same time it starts `dsomod web`. On the stock kernel (no TCP/IP)
it only imports the settings, and the status becomes `no-kernel`.

## The network sign on the scope's screen (0.9.0)

While the scope is on a network, a small sign sits in the bottom bar right of the USB
stick's sign (left of the side menu, so it is seen with the menu open too):

| Sign | When |
|---|---|
| Wi-Fi, 1–3 arcs | connected to a Wi-Fi network (`STATE=connected`); arcs from the signal: −60 dBm or better 3, −70 dBm or better 2, weaker 1 |
| Wi-Fi, all arcs | the scope's own access point (`STATE=ap`) |
| Wi-Fi, dim | connecting (`STATE=connecting`) |
| three joined boxes | a wired or USB network adapter (`STATE=wired`) |
| green dot | a default route exists (a way out of the local network); without it the sign is dimmed |

With a USB stick in, phoenix's USB sign is drawn smaller to make room. The sign comes
from `/tmp/dsomod-net/status` and `/proc/net/route`, read about once a second by nograb.so
(`pnet.c`, drawn by `pui.c`); nothing is sent on the network to find out. It works with
and without a display theme. Tested in the emulator only: the wired sign with QEMU's USB
network adapter, the Wi-Fi sign from a hand-written status file.

## Web UI (`dsomod web`, `src/dsomod/web.c`)

The daemon starts it when the scope gets an address (`WEB=0` turns it off) and stops it when the connection goes away.

**Stop and start it on the scope** (0.11.0): Utility → System → **Web Server** Off/On, or the dsomod
menu → Network → **Web server**, or `dsomod-net web 0` / `web 1`. Off ends the server's process, with the
page, HTTPS, SCPI over the network and open web terminals. WiFi, SSH and MQTT stay. It stays off
after a restart, until you turn it on or plug in a new `dsomod_wifi.txt` without `WEB=0`.
With no browser connected the server only waits: it wakes up once a second and does nothing.
What takes processor time is an open page with the live screen
([BENCHMARKS.md](../../../docs/BENCHMARKS.md)).

In a browser: `http://<scope IP>/`, user `admin`. While the password is still the default `admin`, the page
shows only a "Set a new password" form (`POST /api/password`, `pw=NEW`), and every other request gets 403
(`../../docs/SECURITY.md`). The Info tab can change it later. One process, a poll loop, no extra dependencies.
SCPI requests wait for phoenix, so a child process takes over the connection and answers them, and the screen keeps streaming.

* **Top bar:** model, RUN/STOP (click to toggle), trigger status, connection.
* **Scope tab:** live screen (`/dev/fb0`, updated when it changes), F1–F5 / Page / Menu beside it, and below it
  Run/Stop, Single, AutoSet, Force, Default, Screenshot, Full screen, dsomod menu. The panel on the right:
  * **Panel:** front panel keys in groups and 8 knobs: ‹ and › beside a knob turn it (hold for more steps), a click
    in its middle pushes it. Clicks only since 0.12.0: moving or turning the mouse over a knob does nothing.
    Keyboard: the same mapping as the emulator's VNC. "dsomod menu" holds Menu down for 3.5 s (HOTKEY).
  * **Settings:** CH1/CH2 (on, V/div – scaled by the probe, offset, coupling, probe, 20 MHz, invert), time
    base (s/div, position, Y-T/X-Y/Roll), trigger (sweep, source, edge, level, holdoff), acquire
    (mode, averages, memory). The page sets them directly over SCPI and reads them every 5 s; numbers accept the
    `k m u` suffixes (`1.5k`, `200m`). On an error, the page shows the `:SYSTem:ERRor?` message.
  * **Measure:** a CH1/CH2 table of the selected measurements, updated once a second (see "Measurements" below).
  * **Generator** (D models): DDS output, waveform, frequency, amplitude, offset, duty, modulation.
* **Full screen:** "Full screen", a double click on the screen, or `Shift+F`: only the screen, on a black background,
  aspect ratio kept (for a monitor/TV). When the mouse stops, the top bar (Run/Stop, Single, AutoSet, Values,
  Screenshot, Exit) hides. "Values" shows the selected measurements in large text at the bottom of the screen.
  **Kiosk/monitor address:** `http://<IP>/?view` opens directly in this view (`?view&values` adds the
  measurement strip). One click switches to real full screen (browsers open full screen only after a click).
* **SCPI tab:** a command console: history (↑↓, stored in the browser), `Tab` completion (the 519 commands of this
  firmware; the short form works too: `chan1:sc` → `:CHANnel1:SCALe`), elapsed time, an automatic
  `:SYSTem:ERRor?` after a command without a question mark, binary answers (`:WAVeform:DATA:ALL?`) as a download
  link, pasted multi-line text sent line by line, log saving, ready-made command groups.
  Factory commands (`PRIVate:*` – serial number/model/EEPROM, `DDS:CAL:*`) are rejected from the web.
* **Colors tab:** the same settings as Tools → Display colors, plus any color you want (color picker), and a preview.
  "Save + restart scope" restarts phoenix (~10 s; the waveform settings are kept).
* **Analyzer tab** (0.8.0): the record from `/api/wave`, drawn, measured and transformed in the browser:
  zoom, cursors, FFT, waterfall, virtual channels, CSV, report (`../../../docs/WEB_ANALYZER.md`).
* **Arb tab** (0.8.0, D models): a waveform editor for ARB1–ARB4 through `/api/arb` (`../../../docs/AWG.md`).
* **Logic tab** (0.8.0): the USB logic analyzer through `/api/la`: capture, triggers, UART/I2C/SPI decoding,
  `.sr`/`.vcd`/`.bin` (`../../../docs/LOGIC_ANALYZER.md`).
* **Info tab:** model, network status, SSH, keyboard shortcuts.

How it works:

* Keys are written to the evdev node of the front panel (`afg3050_kbd`) (`EV_KEY` 1/0 + `SYN`). phoenix, the dsomod
  menu and the HOTKEY watcher read the events from there, so phoenix needs no change. A knob tick is also written as 1+0
  (the input core drops a lone 0 for a key that is not pressed); phoenix ignores the 1, and the dsomod
  menu counts only the 0 for knob codes. Queued keys are sent 250 ms apart (phoenix drops a second tick within
  ~100 ms, and it drops input that arrives while the time base is changing).
* Screen: RGB565 run-length + gzip (fixed Huffman, our own encoder) → 8–17 KB per frame
  (raw 768 KB, RLE alone 80–550 KB). If the screen has not changed, the answer is `204`. The browser polls every 120 ms.
  The panel has red and blue wired the wrong way round: `0x00ffff` in memory shows as yellow (CH1) on the panel.
  The web screen swaps red and blue, so it shows what the panel shows (`PANEL_RB_SWAP=1`,
  `/etc/dsomod/dsomod.conf`, the default; 0 = plain channel order).
* API (all of it needs the password; POSTs also need the `X-DSO: 1` header, which a page from another site
  cannot send): `GET /api/screen?h=<last hash>`, `GET /api/status`, `GET|POST /api/colors`,
  `POST /api/key` (`k=<name>&n=<count>&hold=<ms>`, names as in the table in `emu/suniv/README.md`),
  `POST /api/restart`, `POST /api/password` (`pw=<new>`), `POST /api/scpi` (`c=<command>` → raw answer), `POST /api/scpi/batch` (body:
  one command per line, at most 48 → `{"a":[answer|null,...]}`), `GET /api/meas?m=<CH1 mask>,<CH2
  mask>` (see below), `GET /api/wave` and `GET|POST /api/arb` (0.8.0). All of them, with the binary
  formats, are in `../../../docs/WEB_API.md`. Examples: `curl -u admin:PASSWORD -H X-DSO:1 -d 'k=tbase%2B&n=2' http://scope/api/key`,
  `curl -u admin:PASSWORD -H X-DSO:1 --data-urlencode 'c=*IDN?' http://scope/api/scpi`.
* Security: HTTP Basic over unencrypted HTTP (meant for a local network). After 5 different wrong passwords, that
  address must wait 30 s. Repeats of the same wrong password do not count: after a password change, an old tab
  that is still open keeps sending it; when the page gets a 401, it reloads itself, and the browser asks for the
  new password. The default `admin` only reaches the password form; whoever opens the page first can set it. The password is
  stored in plain text in `/etc/dsomod/web_password` (600) because the menu shows it; `WEB_PASSWORD=` in
  `dsomod_wifi.txt` is deleted from the USB stick after import.
* SSH uses the same user and password: `ssh admin@<IP>`; while the password is the default, `admin`'s hash is `*`
  and only keys log in. `admin` is a second name for root (uid 0). The stock `root`
  has an empty password (the serial console logs in without a password), and dropbear does not accept an empty
  password, so root was left untouched: over SSH, root can log in only with a key. The toolchain has no static
  `libcrypt`, so the hash is generated in `passwd.c` (verified to give exactly the same output as `openssl passwd -5`).
* Verified in the emulator (USBNET=1, `http://127.0.0.1:8080/`, headless Chrome): screen, keys/knobs,
  dsomod menu via HOTKEY, saving colors + restarting phoenix, the 401/403/204 paths, the SCPI console,
  Settings/Generator, measurements, full screen and `?view`.

### HTTPS (0.9.0)

The web server can serve the same page and API over TLS ([WEB_API.md](../../../docs/WEB_API.md#https));
`dsomod-net` starts it with `-t HTTPS_PORT`, and `-r` as well, when `dsomod_wifi.txt` says so:

| Key | Values | Default |
|---|---|---|
| `HTTPS` | `1` = on | `0` |
| `HTTPS_PORT` | 1 to 65535; not `WEB_PORT`, not `SCPI_PORT` (set `SCPI_PORT=0` to use 5025) | 443 |
| `HTTPS_REDIRECT` | `1`: `http://` requests from other hosts get a redirect to `https://` (needs `HTTPS=1`) | `0` |

The import refuses other values and keeps the old settings.

**Your own certificate:** put `https.crt` and `https.key` (PEM or DER; RSA or EC) next to
`dsomod_wifi.txt`. The import copies them to `/etc/dsomod/https/own.crt` and `own.key`
(mode 600) and checks them with `dsomod web --cert`. If the key does not belong to the
certificate, or either file cannot be read, the import fails and the files that were
there before stay. The key is not logged. The import does not delete files on the stick,
so take the key off it yourself. Without these files the scope makes its own certificate.

When HTTPS is on:

* the status file has `HTTPS=on`, `HTTPS_PORT`, `HTTPS_REDIRECT` and, a few seconds after
  the web server starts, `HTTPS_SHA256` (the certificate's fingerprint, from
  `dsomod web --cert`); the whole fingerprint also goes to the log once (Show log);
* Utility → System → Net Info gives the `https://` address;
* the dsomod menu's Network screen has an HTTPS row and the first 11 bytes of the
  fingerprint, to compare with what the browser shows;
* mDNS announces `_https._tcp` ([below](#mdns-phase-3-050)).

Tested in the emulator (instance 7, network over QEMU's USB adapter, HTTPS on port 5025
because only 22, 80 and 5025 are forwarded):

* `HTTPS=1 HTTPS_PORT=5025 HTTPS_REDIRECT=1 SCPI_PORT=0`: the web server ran with
  `-p 80 -s 0 -t 5025 -r`. From the host, `https://` answered 401 (login), `http://` got
  301 to `https://`, and the certificate's SHA-256 (from `openssl s_client`) matched the
  status file. avahi published the HTTPS service and dropped the SCPI one.
* Seven bad settings were refused, and `network.conf` stayed the same: `HTTPS=2`;
  `HTTPS_PORT=80`, `70000` or `8x`; `HTTPS_PORT=5025` with SCPI on; `HTTPS=1` with
  `WEB_PORT=443`; `HTTPS_REDIRECT=1` without `HTTPS`.
* Own certificate (EC P-256, PEM with CR LF line ends): installed, with the CRs taken
  out; the server then sent it. A key of another certificate was refused, and so was a
  certificate without a key. Each time the files that were there stayed.
* Net Info and the Network screen showed the `https://` address and the fingerprint.

Not tested: a browser on a real network, port 443, a real scope.

### SCPI over the network (`src/dsomod/pscpi.c`, `scpi.c`)

Phoenix runs SCPI only over USB. When a PC is plugged in, phoenix switches the single USB controller to device
mode (so it cannot be used at the same time as a WiFi dongle), and a thread that reads `/dev/usb_tmc` passes the
commands to phoenix's own parser (j123b567 scpi-parser). `nograb.so` (phoenix 20250418 only; it checks every
address it uses before using it) calls the same parser from its own thread: an abstract unix socket
`@dsomod-scpi`, with the answer output going to that client. As over USB, every command runs under phoenix's
event lock. The USB front panel lock ("remote") is not set, so the panel keeps working.

* On the scope: `dsomod scpi '*IDN?' ':CHANnel1:SCALe?'`, or line by line from stdin.
* Web: the SCPI tab, `/api/scpi`, `/api/scpi/batch`.
* **TCP 5025** (`dsomod web -s`, `dsomod_wifi.txt` → `SCPI_PORT=`, `0` turns it off): the raw socket protocol
  of LAN oscilloscopes. VISA address `TCPIP::<IP>::5025::SOCKET` (pyvisa: `read_termination='\n'`,
  `write_termination='\n'`), or plain TCP: a command ends with `\n`, and every non-empty answer comes back
  ending with `\n` (queries joined with `;` give a single line). At most 8 connections at a time, each in its own
  child process (they close when the web server stops). If phoenix is not running (the dsomod menu is open), the connection closes.
  **No password** (like every LAN instrument): anyone on the network can control the oscilloscope. Factory commands
  (`PRIVate:*`, `DDS:CAL:*`) are replaced with an undefined header: no answer comes back, and
  `:SYSTem:ERRor?` → `-113,"Undefined header..."`. Lines longer than 4096 characters are dropped.
  Example (Python, no libraries):
  ```python
  import socket
  s = socket.create_connection(("192.168.1.50", 5025)); f = s.makefile("rb")
  s.sendall(b"*IDN?\n"); print(f.readline())
  s.sendall(b":CHANnel1:SCALe 0.5\n:CHANnel1:SCALe?\n"); print(f.readline())
  ```
  `:WAVeform:DATA:ALL?` returns Hantek's packet: `#9` + 9 digits. Unlike an IEEE block, this number is not the
  length of the remaining data but **the length of the whole packet, header included** (manual 7.1). The first call
  returns the 128-byte header packet; later calls return data.
* Undocumented but working: `RUNning ON|OFF|?`, `SINGle`, `AUToset`, `TFORce`, `*RST`.
* Measurement names are phoenix's: `FREQuency PERIod VAVG VMAX VMIN VPP VTOP VMID VBASE VAMP RMS
  OVERshoot PREShoot PERIodRMS PERIodMEAN RTIMe FTIMe PPULses NPULses PDUTy NDUTy ...` (names from the manual
  such as `VRMS` silently fall back to frequency).

**Measurements.** Phoenix's `:MEASure:CHANnel<n>:ITEM? X` query takes ~1 s per value and holds the event lock
for that time (the screen and the keys freeze): it opens the measurement queue, sleeps 600 ms, then polls every
50 ms until a new frame arrives. It also adds the queried item to the 4 measurement slots on the screen.
The Measure panel of the web UI uses `#MEAS` (specific to the shim) instead. It takes the frame from the same
queue without the lock (the queue has its own mutex), returns all 5 channels × 32 values of the frame at once
(~0.1–0.2 s), and keeps the queue open as long as the page keeps asking (if nobody asks for 4 s, the queue is
closed and emptied). Phoenix computes only the items that are enabled in a bit mask per channel; `/api/meas?m=`
enables the bits of the items the page shows, the same way phoenix does it (under the event lock), and does not
touch the measurement slots on the screen. Enabled bits stay on until phoenix restarts (a little more computation).

## Drivers by the adapter's ID, and phones (0.19.0)

How to use it: [the guide](../../../docs/guides/network-adapters.md). Here is how it works.

**No new kernel.** All drivers are modules for the network kernel that is on the scopes already; it is not built again.
`kernel/build_netdrv.sh` builds newer drivers against it, and drivers of its own source that its configuration leaves out
([origins and patches](../kernel/netdrv/README.md)).

**Two packages.** With everything in one package the installation would have needed about 26 MB of free flash, more than
scopes have ([why four times the size](../../../docs/mods-and-packages.md)). The main package keeps the drivers it had and
gets the ones for Android phones; the rest is `dso3kb_dsomod_adapters.upk`.

* The adapters package puts its modules next to the others and its lists into `/usr/share/dsomod-net/adapters/`.
  `dsomod-net` merges them into `modules.dep` and `modules.alias` when it starts (`adapters_merge`), so an update of the
  main package, which writes its own lists, does not switch them off.
* Two drivers are in both packages: `r8152` and `rtl8xxxu`. The newer ones of the adapters package win; the old ones'
  lines are taken out of the merged lists.
* The main package carries the list of IDs of the other package. That is how it can say
  `USB adapter 0bda:8174 needs one more package: dso3kb_dsomod_adapters.upk`.

**Only the driver that is needed.** Until 0.18.0 `dsomod-net` loaded a fixed list. Now it looks for interfaces without a
driver under `/sys/bus/usb/devices`, looks their `modalias` up in `modules.alias` as udev would, and loads what it finds
(`usb_drivers`, `driver_for`). A driver that names the very device goes before one that only knows its kind, and only
network drivers are loaded. In the emulator free RAM after the start went from 21.1 to 25.4 MB. `DRIVERS=` in
`dsomod_wifi.txt` brings the fixed list back.

**Two WiFi stacks.** The driver for WiFi 6 sticks (`mt7921u`) comes from the kernel project's backports and brings its own
`cfg80211` and `mac80211` along ([why](../kernel/netdrv/README.md#wifi-6-wifi6)). Only one pair can be loaded. Before
`dsomod-net` loads a WiFi driver it looks which pair that needs; if the other one is loaded and no adapter uses it, it is
unloaded first (`wifi_stack`). If one does use it, the scope says that the two do not work together.

**Adapters that start as a CD.** `dsomod usb-eject` ejects the CD (`src/dsomod/usbcd.c`), only for the USB makers of
network adapters. A real CD drive is left alone.

**Android** shows itself as RNDIS (`rndis_host`), newer phones as CDC NCM (`cdc_ncm`). The kernel's own `cdc_ether` module
refused RNDIS (`bad CDC descriptors`), because its RNDIS half had been left out of the build; the package brings one with it.

**iPhone:** `dsomod-usbmuxd` asks for the trust and switches the phone's USB configuration, `ipheth` is the network driver
([the program](../src/iphone/README.md)). It runs only while an Apple device is plugged in. `dsomod-net` reads its messages
and shows them on the scope's screen.

**What was tried** (emulator, the network kernel, no real adapter or phone):

| | |
|---|---|
| All the new modules load and unload in the scope's kernel | yes |
| The right driver for a made-up device (`tests/net/drivers.sh`, about 95 checks; a stand-in for sysfs and modprobe) | yes |
| RNDIS, as an Android phone does it (QEMU's usb-net in its second configuration) | driver loaded by itself, address by DHCP, ping, the clock from the internet |
| iPhone | the program starts, makes its keys in about 25 s and says so on the screen; stops when the device goes. Nothing ever answered as an iPhone |
| Eject the CD | never seen a CD |
| The WiFi 6 stack | two made-up adapters (`w6_hwsim.ko`), one as access point with the scope's `hostapd`, one with its `wpa_supplicant`: joined with WPA2, pulled out while connected, plugged in and joined again. The first try crashed the kernel when an adapter went away: [corrected](../kernel/netdrv/README.md#wifi-6-wifi6) |
| The change between the two WiFi stacks (the installed `dsomod-net`, the real modules, made-up sticks) | yes, in both directions; with both kinds plugged in it says so |
| Any of the new WiFi or Ethernet chips | not tried |

## More WiFi dongles (phase 3, 0.5.0)

*Since 0.19.0 the driver is chosen by the adapter's ID ([above](#drivers-by-the-adapters-id-and-phones-0190)), and the
adapters package has a newer `rtl8xxxu` with the untested IDs and the RTL8188EUS. This chapter is about the main package's.*

The network kernel always had `rtl8xxxu` and `mt7601u` built as modules (`kernel/net.config`).
Since 0.5.0 the 70-network package ships them with their firmware, and `dsomod-net` loads
them with the others (`DRIVERS` in `dsomod_wifi.txt` replaces the list). The kernel image
did not change: `kernel/build/out-net/arch/arm/boot/uImage` has the same SHA-256 as before.

| Driver | Chips (examples) | Firmware (linux-firmware 20241210) | Tested |
|---|---|---|---|
| `rtl8xxxu` | RTL8188CUS, RTL8192CU, RTL8192EU, RTL8723AU, RTL8723BU | `rtlwifi/rtl8192cufw_{A,B,TMSC}.bin`, `rtl8192eu_nic.bin`, `rtl8723aufw_{A,B,B_NoBT}.bin`, `rtl8723bu_nic.bin` | loads in the emulator; no dongle tested |
| `mt7601u` | MediaTek MT7601U | `mt7601u.bin` | loads in the emulator; no dongle tested |
| `r8188eu` (firewall kernel only) | RTL8188EU(S): TL-WN722N v2/v3, TL-WN725N v2/v3 | `rtlwifi/rtl8188eufw.bin` | not loaded yet; no dongle tested |

* The firmware files were checked byte for byte against the host's own linux-firmware.
  `rtl8xxxu` also names `rtlwifi/rtl8723bu_bt.bin`; linux-firmware has never had that file.
* Loaded, the two modules take about 150 KB of RAM (`lsmod`: 94 KB + 61 KB). A driver only
  binds to its own USB IDs, so they do nothing without such a dongle.
* In kernel 5.2, `rtl8xxxu` lists many RTL8188CUS/8192CU IDs only with
  `CONFIG_RTL8XXXU_UNTESTED`, which is off. A dongle whose ID is missing is not seen.
* RTL8188EUS (TL-WN725N v2/v3 and many "nano" dongles): kernel 5.2 has it only in the
  staging driver `r8188eu`, which needs wireless extensions (`CONFIG_WEXT_*`) built into
  the kernel. The network kernel stays without it; the firewall kernel
  (`dso3kb_dsomod_kernel_fw.upk`, [kernel.md](../../../docs/kernel.md#the-firewall-kernel))
  has it. It is loaded only when `DRIVERS=` names it, e.g.
  `DRIVERS=r8188eu,ath9k_htc,rt2800usb,rtl8xxxu,mt7601u,asix,ax88179_178a,r8152,cdc_ether`.
  Its firmware `rtlwifi/rtl8188eufw.bin` (15262 bytes, SHA-256 `2ff74315...6360000c4`) is
  byte for byte the file in Fedora's realtek-firmware 20261019 (linux-firmware); its
  licence, `LICENCE.rtlwifi_firmware.txt`, comes with it in `/usr/share/dsomod-fw/`.

## Time from NTP (phase 3, 0.5.0)

The whole picture, with the time zone, the choice of server and RTC modules, is in
[CLOCK.md](../../../docs/CLOCK.md). `dsomod-net` asks an NTP server 6 s after the connection
comes up (WiFi client or wired), then every 6 hours; after a failure again in 30 s, three
times, then every 5 minutes. `NTP=0` turns that off (on by default since 0.10.0).
Utility → System → **Time Sync** asks at once and shows the result as a message (WiFi client or
wired only: in access point mode the scope has no way to the internet).

* `dsomod ntp [--set] [--server HOST[:PORT]] [--tz TZ]` (`src/dsomod/ntp.c`): one SNTP
  request (RFC 4330). The scope's glibc is static and has no name service, so `ntp.c`
  sends its own DNS query to the servers in `/etc/resolv.conf`.
* An answer is used only if it is a server answer (mode 4, version 3 or 4) to this request
  (the origin time is the request's random transmit time), with stratum 1 to 15, a
  synchronised clock (leap indicator not 3), a round trip under 2 s and a date after 2024.
  A kiss-of-death answer (stratum 0) is reported with its code.
* The scope's clock holds local time (phoenix shows the clock as it is). `TIMEZONE` is an
  offset (`+03:00`, `-05:00`, `+0530`) or a POSIX TZ string with summer time
  (`CET-1CEST,M3.5.0,M10.5.0/3`). Zone names (`Europe/Berlin`) are refused: there is no
  zone database on the scope. Without `TIMEZONE` the clock is set to UTC.
* After setting the clock, `/etc/last_date` is touched, so the date daemon keeps the new
  time over a restart.
* Status: `NTP=ok ...` or `NTP=failed: ...` in `dsomod-net status`; the log has a line for
  each attempt.

Tested in the emulator: a local test server (good answer; wrong origin time, kiss code and
unsynchronised clock all refused; no answer), `pool.ntp.org` through QEMU's DNS,
an unknown host name, the offsets above, `CET-1CEST,…` in winter (UTC+1) and
`EST5EDT,…` (UTC−5), the daemon after the connection came up, Utility → System → Time Sync with
`NTP=1` and with `NTP=0` (which then refused; since 0.10.0 it asks). Since then the zone's
summer time rules are tested on the PC, and the default server in the emulator
([CLOCK.md](../../../docs/CLOCK.md#tests)).

## mDNS (phase 3, 0.5.0)

With the network up (WiFi client, access point, wired or the back USB port), `dsomod-net`
starts the scope's own `avahi-daemon` with a configuration of its own
(`/tmp/dsomod-net/avahi.conf`: host name from `HOSTNAME` or `/etc/hostname`, IPv4 only,
no D-Bus, no wide-area, no HINFO). The scope answers to `<hostname>.local` and announces:

| Service file (`/etc/avahi/services/`) | Type | When |
|---|---|---|
| `dsomod-http.service` | `_http._tcp`, `WEB_PORT` | `WEB=1` |
| `dsomod-ssh.service` | `_ssh._tcp`, 22 | `SSH=1` |
| `dsomod-scpi.service` | `_scpi-raw._tcp`, `SCPI_PORT` | `WEB=1` and `SCPI_PORT` not 0 |
| `dsomod-https.service` | `_https._tcp`, `HTTPS_PORT` | `WEB=1` and `HTTPS=1` (0.9.0) |

The stock `ssh.service` and `sftp-ssh.service` (the scope has no SFTP server) are moved
to `/etc/dsomod/parked-avahi/` while 70-network is installed; the uninstaller puts them
back. `MDNS=0` turns mDNS off.

Tested in the emulator: avahi started on `usb0` and loaded the three files; from the host,
unicast mDNS queries through a QEMU UDP forward got `phoenix.local` → the guest's address,
the PTR/SRV/TXT records of `_http._tcp` (port 80) and `_scpi-raw._tcp` (port 5025), and
the service list. `MDNS=0` stopped avahi; `WEB=0` removed the http and SCPI files. Not
tested: a real network with Bonjour or `avahi-browse`.

## Network over the back USB port (phase 3, 0.5.0, not tested with a PC)

`USB_NET=ecm` (Linux, macOS) or `USB_NET=rndis` (Windows, Linux) gives the PC a network
adapter on the back USB port, next to the scope's USBTMC interface. The scope is
`USB_NET_IP` (default `192.168.7.1/24`); the PC gets `.100`–`.110` from a DHCP server
(no router, no DNS: the PC keeps its own internet). Then `http://192.168.7.1/`,
`ssh admin@192.168.7.1`, SCPI on port 5025, and mDNS.

How: the network kernel has the ECM and RNDIS gadget functions built in.
`/etc/init.d/S30usbnet.sh` adds `ecm.usb0` or `rndis.usb0` to Hantek's gadget `g1` at boot,
before phoenix adds its `gtmc` (USBTMC) function and starts the gadget
(`/dso/etc/insmod_usb_driver`): a gadget cannot change after that. It sets the device class
to "interface association" (0xEF/2/1), stable MAC addresses (`/etc/dsomod/usbnet_mac`) and,
for RNDIS, Microsoft OS descriptors so that Windows picks its RNDIS driver by itself.
`dsomod-net` then gives the gadget's interface its address and starts `udhcpd`; it does not
treat that interface as a wired adapter. A change of `USB_NET` takes effect at the next
start. A `dsomod_wifi.txt` without a `USB_NET` line keeps the setting it has.

**The console or the network, not both.** The USB controller has 5 IN endpoints for all
functions together. `gtmc` takes 2, ECM/RNDIS 2, the console (`acm`) 2. With all three the
gadget did not start in the emulator (`usb_ep_autoconfig for ep_int_in failed`,
`failed to start g1: -19`): no USBTMC, no console, and the front port found no devices
either. So turning one on turns the other off:

* dsomod menu → Tools → **Back USB port**: *USBTMC + serial console*, *USBTMC + network
  (ECM)*, *USBTMC + network (RNDIS)* or *USBTMC only*, then restart. The network choices
  say "no net kernel" or "no 70-network" when they cannot work.
* From a console or SSH: `dsomod usbport console|ecm|rndis|usbtmc` (`dsomod usbport`
  alone shows the setting, and what runs until the restart).
* `USB_NET=ecm` or `rndis` in `dsomod_wifi.txt` turns the console off by itself, on the
  network kernel. The result line in `dsomod_wifi.txt.applied` says so.

Turning the console off removes the execute bit of `/etc/acm_module/acm_gadget.sh` and
`/etc/init.d/S30_usb_serial.sh`, and its login from `/etc/inittab`. It stays off when the
dsomod package is installed again. If both are on anyway (files changed by hand),
`S30usbnet.sh` adds nothing: the console wins, and the status says why (`USBNET_OFF=`,
dsomod menu → Network). It adds nothing either while any other function is in the
gadget.

Tested in the emulator (its USB controller works only as a host, so no PC was connected):
with the console off, the gadget started with `ecm.usb0` and `gtmc.0`, `usb0` got
`192.168.7.1/24` and `udhcpd`, and a QEMU USB network adapter on the front port became
`usb1` and got its address by DHCP as before. With the console on, `USB_NET=ecm` was
refused and the gadget started as stock (`acm.0`, `gtmc.0`). Switching (dsomod menu and
`dsomod usbport`): console → ECM gave `ecm.usb0` + `gtmc.0` and no login on `ttyGS0` after
the restart, ECM → console gave `acm.0` + `gtmc.0` back; `USB_NET=rndis` in a
`dsomod_wifi.txt` turned the console off; reinstalling the 0.5.0 package with ECM set kept
the console off and ECM on. Not tested: a PC on the back port (Linux, macOS, Windows),
USBTMC from a PC while the network function is in.

## Phases

0. ✔ **Emulator (no risk) – done 2026-12-06** (see `emu/README.md`): add cfg80211/mac80211/`mac80211_hwsim` to the emu kernel; set up a fake AP with `hostapd`, and test the `70-network` mod (file reading, wpa_supplicant, udhcpc, dropbear, menu) end to end.
1. ✔ **Kernel package – ready, verified in the emulator 2026-12-06** (see "Kernel package" below). Old plan: `dso3kb_dsomod_kernel_net.upk` → back up the current kernel partition (`mtd3`) to USB and to `/data`, write the new uImage with `flash_erase`+`nandwrite`, read it back with `nanddump` and verify the md5; uninstall writes the original back. Recovery: FEL + platform-tools `fastboot flash kernel images/uImage`.
2. **Test on the scope:** TL-WN722N v1, power, MUSB host stability, speed, RAM (how much of the 55MB is left).
3. **Extras:** AP mode, USB-Ethernet adapters, screenshots from the web, SCPI over HTTP and TCP 5025: done. Phase 3 (0.5.0): time from NTP, mDNS, more WiFi drivers, RNDIS/ECM network over the back USB port: done in the emulator (above).

## Kernel package (phase 1)

`make kernel-upk` → `out/dso3kb_dsomod_kernel_net.upk` (writes the network kernel) and
`out/dso3kb_dsomod_kernel_stock.upk` (writes the original kernel back). `make all` does **not** build them.

### Findings (why it is done this way)

| Topic | Finding |
|---|---|
| U-Boot | `bootcmd=spi_nand probe 0 40000000; spi_nand read 80500000 f00000 300000; …; bootm 80500000 - 80c00000` → U-Boot reads **only the first 3 MiB** of the kernel partition and does not skip bad blocks. The env is not stored separately on the flash (it exists only inside U-Boot) |
| Stock kernel | 3,071,480 bytes (gzip), 5.2.0-licheepi-nano #127 2021-04-30 – identical to platform-tools `images/uImage` |
| Newer scopes (a real DSO2D15 backup, 2026-12-06) | Kernel **#156 2024-01-02**, U-Boot 2018.01 **2023-06-12** (same bootcmd: reads 3 MiB). #156 = #127 + a single SPI NAND entry: **GigaDevice GD5F1GQ5UExxG (ID 0x51)**, a copy of the GD5F1GQ4UExxG entry. Hantek added it in 2023 (it is also in a #146 2023-06 dump, and "GD5F1GQ" was added to U-Boot 2023 too): new production uses this chip. Everything else is the same as #127 (compared by strings). The backup does not show which chip the scope has (OOB 128: either 0xd1 or 0x51) |
| GPL source (2022) and Q5 | 0x51 is **not** in the GPL source → the old network kernel and #127 do not recognize the NAND on such a scope, and the rootfs does not mount: in the emulator, `unknown raw ID 00c85100` + `VFS: Unable to mount root` panic. Recovery is hard too (see below). **Fix:** `kernel/patches/0001-spinand-gigadevice-GD5F1GQ5UExxG.patch` adds Hantek's entry exactly (+ writes `GigaDevice device ID 0x..` to dmesg). `build.sh` applies the patches; `mkpkg.sh` checks the network kernel for all 15 SPI NAND chips that #156 knows, and builds no package if one is missing |
| Boot logo (snowy screen) | Hantek's change to `drm_fb_helper.c` copies a logo embedded in the kernel to the framebuffer when sun4i-drm starts (it stays on the screen until phoenix draws). But `drivers/gpu/drm/logo.h` in the GPL source is an empty 320x240 array (153,600 bytes). The copy is 768,000 bytes (800x480 RGB565), so the rest of it is the kernel data that follows the array → a snowy screen at boot with the network kernel (in the emulator too). **Fix:** `kernel/boot_logo.py` takes the logo from stock #156 (0x6174cc in the decompressed Image, md5 `12e606b6…`, byte for byte the same as the stock boot screen) and writes `logo.h`; if that is not available, it uses the source's 800x480 `logo_hantek.h`. `patches/0002-drm-fb-helper-boot-logo-bounds.patch` limits the copy to the size of the array and makes the rest black. uImage +2.9 KB |
| Last resort of the stock package | `kernel_stock.upk` first uses the kernel that the scope saved itself; if there is none, it uses the kernel embedded in the package. The embedded kernel is now **#156** (`extracted/dumps/hantek-kernel-156/`); #127 would not boot on a newer scope |
| First network kernel | 3,451,008 bytes (gzip) → **would not boot** (U-Boot reads it cut off, CRC error) |
| Solution | `CONFIG_KERNEL_XZ=y` → **2,475,688 bytes** (670 KB headroom). If the build is larger than 3 MiB, `kernel/build.sh` fails with an error |
| GPL source ↔ scope | The strings of the scope's kernel and of the GPL build were compared. The only difference is `DMA_SUN4I` + the suniv codec (they have no nodes in the DTB, so they never probe) → turned off with `kernel/device.config` |
| Hantek modules | `spi-fpga-tn652`, `fpga_i2c_kb`, `usbtmc` build identically against the new config (`abi_check.sh`); vermagic is the same. `tp-adc.ko` is never loaded (it is commented out in load_fpga_kb.sh) |
| XZ decompressor | the network zImage decompressed itself on QEMU ARM926: the kernel in RAM matches the build's `Image` on 98.2% of pages (the rest = data the running kernel changed; the same ratio as the gzipped stock kernel) |

### What the package does (`dsomod kernel flash`, C, `src/dsomod/kflash.c`)

1. Stops the scope application; **refuses if there is no USB stick** (the backup is written there).
2. Finds the partition named `kernel` in `/proc/mtd`; it must be 6 MiB, NAND and writable.
3. Checks the new image: uImage magic, header+data CRC, ARM/Linux/kernel/uncompressed, load=entry=0x80008000, name `Linux-5.2.0-licheepi-nano…`, **≤ 3 MiB**.
4. **Refuses** if there is a bad block in the 3 MiB that U-Boot reads.
5. Refuses if the current kernel is not a valid uImage (unless the kept kernel of step 6a is valid, as after booting it from the UART); if it is already the same kernel, reports "already installed".
6. Backup: `USB/dsomod_backup/kernel/<serial>_<date>_kernel.uImage` (every time) and
   `/data/dsomod/kernel_orig.uImage` (only once; not written if the running kernel is dsomod's, whose name has `+net`). The backups are read back and verified.
6a. Keeps a kernel that booted in the upper 3 MiB of the partition (U-Boot does not read it): the scope's own kernel stays once it is there, otherwise the kernel being replaced is copied and read back. It can be booted from the UART ([RECOVERY.md](../../../docs/RECOVERY.md#booting-the-kept-kernel)). If the copy fails, the install goes on.
7. Erases the 3 MiB, writes, **reads back and compares byte by byte**, then checks the CRC once more.
8. On an error → tries once more → if it still fails, writes the old kernel back (code 2). If that also fails (code 3),
   it **does not reboot** and starts the scope application again (so that the update can be retried).
9. In the critical section, SIGINT/TERM/HUP/PIPE are ignored. Log: `dsomod_kernel.log` on the USB stick.

### Verified in the emulator (nandsim, same partition names/geometry as the scope: 2 KB page, 128 KB block)

* stock kernel (scope dump) → network kernel package: written; the flash content has the same md5 as the uImage on the host,
  the rest of the 3 MiB is 0xFF, and both backups have the same md5 as the stock kernel
* the same package again → "already installed"; the `/data` backup is kept
* stock package → wrote the kernel back from the scope's own backup, md5 = stock
* bad block (0xA0000 inside the partition) → refused, flash unchanged
* erase error (weak block) → 2 tries + a restore attempt → code 3, no reboot, phoenix came back

### Verified in the suniv emulator (the scope's own kernel, DTB and NAND dump; `emu/suniv/README.md`)

The packages were installed through phoenix's Update steps (`emu-update`). A tmpfs was used instead of a USB stick.

* Factory dump → `dso3kb_dsomod_kernel_net.upk`:
  * The backups were written to USB and to `/etc/dsomod/kernel_orig.uImage`, and verified. `/data` is not
    mounted in the dump, so the backup goes to `/etc`.
  * 24 blocks were erased, written, read back and verified.
  * On reboot, the emulated U-Boot loaded the network kernel from NAND, and the kernel booted.
  * The stock `.ko` files loaded; phoenix and the front panel work.
* `dso3kb_dsomod_kernel_stock.upk` wrote the kernel back from the scope's own backup. The kernel partition is byte for
  byte the same as in the factory dump.
* **NAND chip matrix (2026-12-06):** a NAND image from the full backup of a real DSO2D15
  (`cat mtd0..mtd5` = 128 MiB). Each kernel was written to the kernel partition in turn. The chip ID of the model
  was selected with `-global spi-nand.jedec-id=… -global spi-nand.oob-size=…`.
  Pass criterion: UBIFS mounts + `login:`.

  | Chip | Kernel | Result |
  |---|---|---|
  | GD5F1GQ5UExxG (0xc851) | the scope's own #156 | boots |
  | GD5F1GQ5UExxG | #127 (platform-tools) | **panic** (unknown raw ID) |
  | GD5F1GQ5UExxG | network kernel, unpatched (old `kernel_net.upk`) | **panic** |
  | GD5F1GQ5UExxG | network kernel, patched | boots, `GigaDevice device ID 0x51` |
  | GD5F1GQ4UExxG (0xc8d1) | network kernel, patched / #156 | boots |
  | W25N01GV (model default) | network kernel, patched | boots |
* `dso3kb_dsomod_uninstall.upk` with the network kernel installed: the mods are removed, but the network kernel and
  `/etc/dsomod/kernel*` (the original kernel backup) **stay**. After that, the stock package writes the kernel
  back and removes `/etc/dsomod` completely (if no mod is installed).

**End to end, over the real USB stack (2026-12-06):** `USB=1 USBNET=1 suniv/run.sh`. A hub is attached to the root
port, with a USB stick (1.1) and QEMU `usb-net` (1.2, CDC ECM) behind it.

* Factory dump → from phoenix's **Utility → Update** menu, first `dso3kb_dsomod_0.1.0.upk`,
  then `dso3kb_dsomod_kernel_net.upk` were installed. The kernel backup was written to the stick and verified,
  and the network kernel booted from NAND.
* `cdc_ether` → `usb0`. dsomod-net imported `dsomod_wifi.txt` (`IP=dhcp`, `SSH=1`) and
  `authorized_keys` from the stick; DHCP gave `10.0.2.15`, and dropbear started (`STATE=wired`, `SSH=on`).
* From the host, `ssh -p 2223 root@127.0.0.1` logged in with a key; password login was refused
  ("Permission denied (publickey)"). A 2 MB file went there and back with the same md5 (4 MB in 5.6 s).
* This test found a bug in the MUSB model: periodic (interrupt) endpoints were processed without waiting for
  their interval. The notification endpoint of `usb-net` never returns NAK, so it caused hundreds of thousands of
  interrupts per second, and the guest nearly stopped. Fixed: the interrupt rate is now ~32/s, and USB enumeration at boot takes ~2 s.
* Known behavior: in the `ssh scope 'command'` form (no login shell), the compile-time `PATH=/usr/bin:/bin` of
  dropbear 2017.75 applies, so `ip`, `ifconfig` and `reboot` are not found. In an interactive
  session, `/etc/profile` adds `/sbin:/usr/sbin` to PATH. When you pass a command, use the full path or
  `ssh scope '. /etc/profile; ip addr'`.

**With a real WiFi dongle (2026-12-06):** `HOSTUSB=0cf3:9271 suniv/run.sh` (TL-WN722N v1, passed from the PC's
USB to the scope's MUSB port with QEMU `usb-host`). The NAND has the network kernel and 0.1.0 installed.

* musb-hdrc detected the dongle at high speed; `modprobe ath9k_htc` → `htc_9271-1.4.0.fw` (51008 B)
  was loaded with control transfers, "HTC initialized with 33 credits", FW 1.4, `phy0: Atheros
  AR9271 Rev:1`, `wlan0`.
* `iw dev wlan0 scan`: 8 access points on 2.4 GHz (-55…-69 dBm). MUSB interrupts while idle: ~1.6/s.
* This test found a packaging bug: `cfg80211` depends on `rfkill`, which is a module in this kernel, and
  `ath9k_htc` and `rt2800usb` depend on `led-class`, but neither module was in the package ("Unknown symbol rfkill_register").
  `stage_modules.sh` computed the dependencies by running depmod only on the modules it shipped. depmod never
  wrote a missing module into the list, so the check missed it. Now the list is closed over the
  `modules.dep` of the full build, and `depmod -e -F System.map` stops the build on an unresolved
  symbol. With the 0.1.0 package from before the fix (18:13), WiFi could not load.
* `regulatory.db`: 70-network now installs wireless-regdb 2026.09.03 (Fedora package, ISC, `rpm -V`
  clean) as `regulatory.db` + `.p7s`. This version is signed with the key of Chen-Yu Tsai (`wens`);
  Hantek's 5.2 trusted only `sforshee` ("regulatory.db is malformed or
  signature is missing/invalid"). The upstream `net/wireless/certs/wens.hex` (kernel.org; its fingerprint matches
  the signer in the p7s) is under `kernel/certs/`, and `build.sh` copies it into the source tree.
  cfg80211 is a module, so only `cfg80211.ko` changed. The core kernel code is the same (only the version
  stamp became #5), so the kernel UPK was not rebuilt. In the emulator with the #4 kernel: "Loaded X.509 cert
  'wens: …'", `iw reg set TR` → `country TR: DFS-ETSI (2400 - 2483 @ 40), 20 dBm`; `iw list` with the AR9271:
  channels 12-13 enabled at 20 dBm, channel 14 disabled.
  dsomod-net passes the `COUNTRY=` setting to wpa_supplicant/hostapd.
* RT5370 (`HOSTUSB=148f:5370`): detected ("RT chipset 5390, rev 0502", "RF chipset 5370"),
  `rt2800usb` bound, `wlan0`. `ip link set wlan0 up` loaded `rt2870.bin` (version 0.36),
  and `iw scan` found 6 BSS. Signal -85…-97 dBm: the same dongle shows only 9-29% on the PC too (AR9271: 55-85%),
  so the weak signal comes from the dongle's own small antenna, not from the emulator. MUSB interrupts while idle
  (interface up, not connected): ~42/s, from the register reads of rt2x00's once-a-second link tuning.
* On the PC side: on the PC's front port, the RT5370 dropped off by itself with -71 (EPROTO); on the back port it worked.
* **Pitfall (AR9271):** if QEMU resets the dongle after the guest has loaded the firmware (QEMU exit
  or guest reboot), the firmware keeps running. The PC sees "device firmware changed", and its own ath9k_htc
  loads the firmware again on top of the running firmware. At 18:56 this dropped the dongle with -71
  (the front port was blamed at first). At 19:14 it hung the PC driver in D state after "HTC initialized", and the
  next QEMU start also hung, waiting for that driver while detaching it. Fix: unplug the dongle and plug it back in
  (when the power is cut, the firmware returns to ROM). Precaution (verified): before you exit QEMU or
  reboot the guest, run `rmmod ath9k_htc` in the guest. The driver returns the firmware to ROM, and the
  next reset goes through cleanly. On a real scope this is not a problem if VBUS is cut on reboot;
  it has not been verified that the front port's VBUS is cut on reboot.

What **cannot** be tested in the emulator: booting on real hardware (clock/DRAM timing, real SPI-NAND), and
whether the front port supplies enough current for the dongle.

### Recovery (if the new kernel does not boot)

Only the kernel partition changes, so a full restore is not needed, and the serial number/model data is not affected.

If you can open the case and have a 3.3 V serial adapter, first boot the kernel that `dsomod kernel flash` kept in the
partition's upper 3 MiB from U-Boot's prompt, and install a kernel package from it
([RECOVERY.md](../../../docs/RECOVERY.md#booting-the-kept-kernel); not tried on a real scope). Otherwise FEL:

1. Front USB port empty, back USB port → PC. Power on while holding the key given in Hantek's document, and release it after 2 s (the screen stays dark = FEL mode).
   Drivers: `resources/community/Hantek DSO2x1x/Firmware/FEL_Fastboot Driver/` (Windows); on Linux, `sunxi-tools` + `fastboot`.
2. In `resources/tools/FlashTools/platform-tools_2D1XX/`:
   ```
   sunxi-fel uboot images/uboot_fb.bin
   fastboot flash kernel images/uImage
   fastboot reboot
   ```
   (`images/uImage` is identical to the stock kernel of older scopes, #127.) Or write the `dsomod_backup/kernel/*.uImage`
   backup from the USB stick with `fastboot flash kernel <file>`.

   **Caution on newer scopes (kernel #146/#156, U-Boot 2023):**
   * The U-Boots in platform-tools (2018.01 from 2020/2021, and `uboot_fb.bin` 2020.07) do not recognize the
     GD5F1GQ5UExxG. If the scope has this chip, the FEL + fastboot path above most likely cannot
     access the NAND.
   * `images/uImage` (#127) does not boot with that chip either. The kernel you write must be the scope's own backup
     (`mtd3_kernel.bin` / `dsomod_backup/kernel/*.uImage`) or #156.
   * So on such a scope, write only a (patched) network kernel that passed the matrix above.
     First rehearse in the emulator with the scope's own backup (`emu/suniv/README.md`).
