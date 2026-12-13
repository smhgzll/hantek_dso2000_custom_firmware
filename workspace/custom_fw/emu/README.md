# dsomod emulator (QEMU)

**Start with the other emulator**, [`suniv/`](suniv/README.md): it models the scope's own
processor, front panel, screen and measurement FPGA, boots the scope's kernel unchanged, and is
where every package and screen is tested. The one on this page is older. It is still useful
for tests with a virtual WiFi network.

Upstream QEMU has **no** Allwinner F1C100s/suniv machine. It does have **`versatilepb`**,
which has the same CPU core (ARM926EJ-S). The scope's own ARMv5 EABI userspace (glibc 2.23,
busybox, phoenix, dsomod) runs on it unchanged:

| Scope | Emulator |
|---|---|
| F1C100s, ARM926EJ-S | versatilepb, `-cpu arm926` |
| Linux 5.2 licheepi | Linux 6.6 LTS (`versatile_defconfig` + `kernel.config`) |
| SPI-NAND UBIFS rootfs/cache/data | `build/rootfs.ext4` (from a real DSO2C10 flash dump) |
| sun4i-drm 800x480 fb0 | PL110 CLCD → fb0 (visible over VNC) |
| FPGA keypad (event0) | PS/2 keyboard (VNC) → event* |
| USB stick `/mnt/udisk` | second SCSI disk `build/usb.img` (FAT32, holding `../out/*.upk`), mounted by mdev |
| FPGA / ADC / SPI / EEPROM | **none** – the phoenix GUI starts but cannot measure; the overclock registers are simulated |
| 800x480 screen | PL110 800x600 (phoenix uses the top 800x480) |

This emulator needs a DSO2C10 flash dump (`workspace/extracted/dumps/`), which is not in
the repository. For most work use the suniv emulator instead (see the note below and
[docs/emulator.md](../../../docs/emulator.md)).

## Usage

```bash
make            # kernel (the first run downloads ~140 MB and takes a few minutes) + disk images
make run        # root shell on ttyAMA1 in this terminal, screen on VNC 127.0.0.1:5900, quit: Ctrl-A X
                # kernel console + phoenix output (FPGA GPIO errors) → build/console.log
make usb        # refresh the virtual USB stick after ../out/*.upk changed
make fresh      # rebuild the rootfs from the dump (installed mods are lost)
```

To try a firmware install in the emulator (the same steps as phoenix's Update menu):

```sh
emu-update /mnt/udisk/dso3kb_dsomod_backup.upk     # backup → /mnt/udisk/dsomod_backup/
emu-update /mnt/udisk/dso3kb_dsomod_0.10.0.upk     # install, then reboot
dsomod menu --no-stop                              # menu (on VNC; arrow keys, Enter, Esc)
dsomod oc status
```

Scripted use (CI / automated tests):

```bash
./run.sh --headless                 # in the background (podman container "dsomod-emu")
podman exec dsomod-emu python3 emuctl.py login
podman exec dsomod-emu python3 emuctl.py sh 'dsomod info'
podman exec dsomod-emu python3 emuctl.py key down ret
podman exec dsomod-emu python3 emuctl.py screenshot build/shot.png
make stop
```

Note: the real SoC (F1C200s: INTC, CCU, SPI NAND, LCD, watchdog) is available as
a separate QEMU machine: **`suniv/README.md`** (`make suniv-qemu`, `make suniv-run`). It
boots the scope's own kernel and NAND dump unchanged, so anything that writes the kernel
partition (the network kernel, `dsomod kernel`) is tried there first. The front panel
(keys, knobs) is modeled there too, so the dsomod menu and HOTKEY can be tested with the
real panel driver. USB OTG is modeled as well: with `USB=1`, `build/usb.img` is attached as
a USB stick, the stock kernel's MUSB driver mounts it on `/mnt/udisk`, and UPKs are
installed from phoenix's own Utility → Update menu (the install, backup, uninstall and
kernel packages were tested on the real NAND image). Do not use the same `build/usb.img` in
both emulators at the same time. This versatilepb emulator is still used for virtual WiFi
(mac80211_hwsim). The suniv emulator can use a real USB WiFi dongle of the PC instead
(`HOSTUSB=`), or a wired network (`USBNET=1`).

## Verified scenarios (2026-12-06)

* Stock system (DSO2C10 dump) boots → the phoenix GUI starts
* `dso3kb_dsomod_backup.upk` → full backup on the USB stick (except the EEPROM: no I2C in
  this emulator)
* `dso3kb_dsomod_0.1.0.upk` → official 20250418 + 4 mods installed, reboot, services running
* `dsomod_menu` trigger file on the stick → menu; Overclock apply/save; Tools → logs;
  Exit → phoenix comes back
* OC failsafe: reboot with OC on before it became stable → OC was turned off automatically
  at the next boot
* `dso3kb_dsomod_uninstall.upk` → all mods removed
* HOTKEY + nograb.so (2026-12-06): after phoenix had received keys, holding Esc for 3.5 s
  (code 1 = Esc on a PC keyboard) opened the menu; PC footer, Overclock screen,
  Exit → reboot; `dsomod keytest` sees the keys while phoenix runs
* **70-network (virtual WiFi with mac80211_hwsim, SMC91C111 = virtual USB Ethernet):**
  * `dsomod_wifi.txt` on the stick (CRLF, comments) → settings stored, the PSK matches the
    one computed on the host, the password removed from the stick → `.applied`; a broken
    file → `.failed`, the existing settings are kept
  * "plugging in a dongle" (`modprobe mac80211_hwsim radios=2`) → wlan0 connected to a
    fake AP with WPA2, DHCP
  * dongle out/in → cleanup + reconnect; Network OFF/ON from the menu
  * AP mode: WPA2 AP on the scope at 192.168.4.1, the client got 192.168.4.100, status
    `CLIENTS=1`
  * wired DHCP + dropbear: `ssh -p 2222 root@127.0.0.1` from the host logged in with an
    ecdsa key, password login was refused (ed25519 keys are not supported by dropbear
    2017.75)
  * idle CPU: dsomod-net about 0.9 % (the first version used 26 %), the date/bmp2png
    daemons a few ticks
  * uninstall → mdev.conf exactly as before, modules and firmware removed

Shortcuts for network tests: with `NET=1` (the default) the emulator adds an SMC91C111 and
QEMU user networking; the guest's port 22 is on the host at 127.0.0.1:2222.
`USB_EXTRA=<dir> ./mkimages.sh usb` puts test files (for example `dsomod_wifi.txt`,
`authorized_keys`) on the virtual USB stick.
