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
   later: NTP time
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
#SCPI_PORT=5025      # SCPI over the network (raw TCP, NO PASSWORD – as on LAN instruments); 0 = off; needs WEB=1
#MODE=ap             # the scope broadcasts its own WiFi (hostapd), no router needed
```

Note: there is only one front port. Let the scope read the file from the USB stick first, then plug in the dongle (the author's suggested flow). With a hub, both can be plugged in at the same time.

## Usage

1. `make upk` (`70-network` is in config.mk) – the mod installs the network kernel's modules (`kernel/stage_modules.sh`:
   cfg80211, mac80211, the ath9k_htc stack, the rt2800usb stack, usbnet/asix/ax88179/r8152/cdc_ether),
   the open-source AR9271 firmware (`ath9k_htc/htc_9271-1.4.0.fw`) and the Ralink firmware for the
   RT5370 (`rt2870.bin`, 8 KB, binary only). Both firmware files come from linux-firmware; their licenses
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

## Web UI (`dsomod web`, `src/dsomod/web.c`)

The daemon starts it when the scope gets an address (`WEB=0` turns it off) and stops it when the connection goes away.
In a browser: `http://<scope IP>/`, user `admin`. While the password is still the default `admin`, the page
shows only a "Set a new password" form (`POST /api/password`, `pw=NEW`), and every other request gets 403
(`../../docs/SECURITY.md`). The Info tab can change it later. One process, a poll loop, no extra dependencies.
SCPI requests wait for phoenix, so a child process takes over the connection and answers them, and the screen keeps streaming.

* **Top bar:** model, RUN/STOP (click to toggle), trigger status, connection.
* **Scope tab:** live screen (`/dev/fb0`, updated when it changes), F1–F5 / Page / Menu beside it, and below it
  Run/Stop, Single, AutoSet, Force, Default, Screenshot, Full screen, dsomod menu. The panel on the right:
  * **Panel:** front panel keys in groups and 8 knobs (⟲ ● ⟳; the mouse wheel works over them; keyboard: the same
    mapping as the emulator's VNC). "dsomod menu" holds Menu down for 3.5 s (HOTKEY).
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
  mask>` (see below). Examples: `curl -u admin:PASSWORD -H X-DSO:1 -d 'k=tbase%2B&n=2' http://scope/api/key`,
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

## Phases

0. ✔ **Emulator (no risk) – done 2026-12-06** (see `emu/README.md`): add cfg80211/mac80211/`mac80211_hwsim` to the emu kernel; set up a fake AP with `hostapd`, and test the `70-network` mod (file reading, wpa_supplicant, udhcpc, dropbear, menu) end to end.
1. ✔ **Kernel package – ready, verified in the emulator 2026-12-06** (see "Kernel package" below). Old plan: `dso3kb_dsomod_kernel_net.upk` → back up the current kernel partition (`mtd3`) to USB and to `/data`, write the new uImage with `flash_erase`+`nandwrite`, read it back with `nanddump` and verify the md5; uninstall writes the original back. Recovery: FEL + platform-tools `fastboot flash kernel images/uImage`.
2. **Test on the scope:** TL-WN722N v1, power, MUSB host stability, speed, RAM (how much of the 55MB is left).
3. **Extras:** AP mode, RNDIS/ECM network over the back USB port (network to a PC over a cable), USB-Ethernet adapters, time from NTP (there is no RTC). (Screenshots from the web, and SCPI over HTTP and TCP 5025: done.)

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
5. Refuses if the current kernel is not a valid uImage; if it is already the same kernel, reports "already installed".
6. Backup: `USB/dsomod_backup/kernel/<serial>_<date>_kernel.uImage` (every time) and
   `/data/dsomod/kernel_orig.uImage` (only once; not written if the running kernel is dsomod's, whose name has `+net`). The backups are read back and verified.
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

Only the kernel partition changes, so a full restore is not needed, and the serial number/model data is not affected:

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
