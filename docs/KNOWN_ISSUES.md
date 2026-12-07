# Known issues

Problems we know about and have not fixed. Bugs that were fixed are in the
[CHANGELOG](../CHANGELOG.md).

## dsomod items in phoenix's menus

* **phoenix's screen stands still while an item's command runs**, for up to 3 s. The
  commands run on phoenix's UI thread. The current ones take well under a second in the
  emulator. `Net Info` waits up to 0.6 s for a fresh network status when the last one is
  older than 10 s.
* **The message is one line of about 60 characters.** phoenix's toast cannot show more;
  longer text is cut off.
* **The first press on a choice item only selects it**, as with phoenix's own items, so
  `Network` needs two presses the first time.
* **Only the Utility menu has been tested.** Items in other menus are possible, but each
  menu needs its own test.
* **Not tested on a real scope yet**, only in the emulator.
* In the emulator, keys pressed while a toast was still shown sometimes did not rebuild
  the menu: phoenix went back to page 1 of Utility. The regression test waits for the
  toast to go away. Whether a real scope does the same is not known.
* In the emulator, a press on `Network` sometimes did nothing. In two of three full runs
  of the current test, the first change needed one press more than expected. In the third
  run, and in three tries by hand, it took the expected two. The cause is not known yet.
  The test allows one extra press and prints how many it needed.

## Network

* Turning the network off (Utility → Network → Off, or the dsomod menu) also ends web and
  SSH sessions. Turn it back on at the scope.
* **The default password of the web page and of the SSH user `admin` is `admin`.** Anyone
  on the same network can get in until it is changed (`WEB_PASSWORD=` in
  `dsomod_wifi.txt`). The web page uses plain HTTP.
* Network SCPI (port 5025) has no password, as on most LAN instruments.
* Only the TP-Link TL-WN722N **v1** has been used on a real scope. RT5370 and USB Ethernet
  adapters have only been tested in the emulator. TL-WN722N v2/v3 (Realtek) do not work.

## Installation

* `/etc/dsomod/dsomod.conf` is only written on the first install. An installation that
  started before `HOTKEY=1` became the default keeps `HOTKEY=0`; change it by hand. New
  settings (`NATIVE_MENU`, `NATIVE_MENU_DEBUG`) default to on/off without a line in the
  file, so they need no change.
* Overclocking has not been confirmed on a real scope by this project. The community's
  safe limits are in the root README.

## For developers

* Replacing `/usr/lib/dsomod/nograb.so` while phoenix runs crashes phoenix, because the
  library is mapped. `mv` from `/tmp` (tmpfs) to the flash filesystem copies over the
  file. Copy it into the same folder under another name, rename it, then run `dsomod
  phoenix-restart`.
* The same applies to `/usr/bin/dsomod` while `dsomod web` runs: stop the network first
  (`dsomod-net stop`, which also ends SSH sessions).
* Emulator with a real AR9271 dongle passed through: run `rmmod ath9k_htc` in the guest
  before quitting QEMU or rebooting the guest. Otherwise the host's driver can hang on the
  dongle (see [emulator.md](emulator.md)).
