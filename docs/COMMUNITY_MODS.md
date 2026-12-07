# Community mods and fixes

Owners of these scopes have written many mods, most of them shared in the EEVblog
["Hacking the DSO2X1X"](https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/)
thread and in DavidAlfa's collection. This page lists:

* the mods in the community pack we work from (unpacked under `workspace/extracted/mods/`
  by `tools/extract_all.sh`);
* what each one does, read from its own install script;
* how it relates to dsomod.

The forum threads (EEVblog, 4PDA) have not been fully worked through yet. Fixes found
there will be added here with a link to their source.

## Already part of dsomod

These ship in the main package as dsomod mods (`workspace/custom_fw/mods/`). Their
binaries and original scripts are DavidAlfa's.

| Community mod | dsomod mod | What it does | Default |
|---|---|---|---|
| USB_Console | `10-usb-console` | root shell on a USB serial port (USB-B port to a PC) | on |
| bmp2png_Daemon | `20-bmp2png` | converts screenshots on the USB stick from BMP to PNG | on |
| Date_Daemon | `30-date-daemon` | keeps the date across reboots (the scope has no RTC); set it from a `date` file on USB | on |
| Factory_Reset_Daemon | `35-factory-reset-daemon` | power-cycling 3 times at the second logo resets the UI settings | off |
| Small_English_Font | `40-small-english-font` | smaller English UI font (replaces `lan_english.so`) | off |
| Overclocking | dsomod menu → Overclock | the same PLL stepping procedure, ported to C, with a failsafe. The install removes the old `S99overclock.sh`; the two must not run together. | — |
| Backup_Builder (backup part) | backup package, dsomod menu → Tools | full system backup to USB | — |

## Not included, and why

| Mod | What its script does | Status in dsomod |
|---|---|---|
| Generator_Calibration (`calibrate_gen`) | Without a `cal_values` file on the stick: `cal -r` resets the generator calibration. With `REF`, `CAL_A`, `CAL_B` (measured peaks in mV): `cal -c` writes a new one. Then it reboots. | Not included. It changes calibration data. Following the project rules, it would only come as a separate package that makes a backup first and needs manual steps. Under study for phase 2. |
| Official `usb_fix` (Hantek) | deletes `/dso/app/home/*` (saved user data) and `/dso/app/Square_cusp.tmp`, creates `home/ref` again, runs `do_other_update` from the stick | Not included. It circulates as the fix for USB problems (`dso3kb_usb_fix.upk`). What `Square_cusp.tmp` holds, and which problem deleting it fixes, has not been studied yet. |
| Patcher | patches the phoenix binary on flash: the UART decoder's sync/monitor format strings, and the CH1/CH2/FFT colors (found with `bgrep`, written with `dd`; a backup is kept) | Not included. dsomod installs a clean phoenix 20250418 and changes colors in memory instead (PHOENIX_HOOKS.md). The UART decoder fix is a candidate for an in-memory hook. |
| FW_Changer | copies another FPGA bitstream (FW 2015, 3200, 3204, 3205) over the installed one | Not included. FPGA changes would only come as a separate, manual package. |
| 2D15_conversion | changes `Model=` to DSO2D15 and the PCB code in `system.inf` | Not included. It changes the scope's identity. |
| RTC_Mod | installs a daemon for a DS1307 or DS3231 RTC chip added on I2C | Not included. It needs a hardware change, and it conflicts with the date daemon. |
| Script_Launcher | runs `do_other_update` from the USB stick | Not included. The USB console and SSH cover this. |
| Themes 001–006 | replace menu pictures and colors | Not included. dsomod's colors cover the traces and grid. |
| Backup_Builder (restore part) | restore scripts for software, calibration, EEPROM, FPGA, model | Not included yet. A guided restore is planned (phase 2). |
| Doom | starts Doom from a USB stick | Not included. |

## Rules for taking in a community fix

* Read its scripts and check what they change before using anything. Downloaded packages
  are untrusted.
* Fixes that write calibration, the EEPROM, the FPGA bitstream, the kernel or the
  bootloader go into separate packages. Such a package backs up what it changes and asks
  the user to act. Calibration data from another scope is never installed.
* Credit the author and link the forum post. Keep their license terms for binaries we
  cannot rebuild.
* Test in the emulator first, and mark it "not tested on a real scope" until someone has
  done so.
