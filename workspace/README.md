# Hantek DSO2x1x: custom firmware workspace

> **AI-generated firmware.** This branch (`slop_firmware`) was written by an AI, Anthropic's
> Claude, at the owner's request. For the network firmware only (WiFi, SSH, the web page)
> use the [`main` branch](https://github.com/smhgzll/hantek_dso2000_custom_firmware/tree/main).

Target devices: **Hantek DSO2C10 / 2C15 / 2D10 / 2D15** (firmware family `dso3kb`).

| | |
|---|---|
| SoC | Allwinner **F1C100s / F1C200s** ("suniv") |
| CPU | **ARM926EJ-S**, ARMv5TEJ, single core, no VFP (soft float, EABI5) |
| Clocks | stock CPU 408 MHz (PLL_CPU N=16), DDR PLL 312 MHz (PLL_DDR N=12) |
| RAM | 64 MB SIP DDR (about 55 MB usable) |
| Flash | 128 MB SPI NAND (W25N01GV / GD5F1GQ5), UBI/UBIFS |
| Display | 800x480 RGB, `/dev/fb0` (sun4i-drm), 16 bpp |
| Kernel | Linux 5.2.0-licheepi-nano (Buildroot 2017.02, gcc 5.4) |
| Userspace | glibc 2.23, busybox, gpg 1.4.21, `phoenix` (Hantek's GUI), FPGA (SPI) |
| Keys | FPGA → I2C (`fpga_i2c_kb.ko`, input "afg3050_kbd" → `/dev/input/event0`) |

## Folders

Project root:

```text
hantek_dso_custom_firmware/
├── workspace/          ★ this folder: tools, unpacked reference material, custom_fw, SDK, plugins
├── docs/               developer documentation (English)
├── dsomod_backup/      full backup of the scope (holds the serial number and calibration: do not share)
├── gallery/            project photos and screenshots
└── resources/          downloaded third-party material (read-only input)
    ├── docs/           ★ information: hardware/ (DSO2D10 schematic, block pictures, serial console),
    │                   manuals/ (user and SCPI manuals), datasheets/ (F1C200s, W25N01GV),
    │                   device_logs/ (dmesg, /proc and a phoenix strace from a stock scope)
    ├── firmware/       OficialFirmware (20250418 base + 20240326 with FPGA 3209), NewFirmware (20250509 from 4PDA)
    ├── community/      the "Hantek DSO2x1x" community pack: all official releases, platform-tools,
    │                   FEL drivers, GPL sources, NAND dumps, recovery tools; Mods
    ├── tools/          FlashTools (Hantek's PhoenixSuit + the platform-tools_2D1XX recovery tool)
    └── logos/          boot logos (RGB565 .bin + .png)
```

`dsomod_backup/` and `resources/` are not in the Git repository (see `.gitignore`).

`workspace/`:

```text
workspace/
├── tools/                  host tools
│   ├── upk_extract.sh      .upk → package/   (gpg "dso3000c" → tar.gz → dso3kb.upk.tar)
│   ├── upk_build.sh        package/ → .upk   (same GPG packet layout as the official packages)
│   ├── extract_all.sh      unpacks every official firmware and mod UPK into extracted/
│   ├── extract_dumps.sh    splits 128 MB NAND dumps into MTD partitions, unpacks UBIFS (in the container)
│   ├── psf2h.py            console font → C header (the dsomod menu font)
│   ├── dsomod_wave.py      a Quick Save record (.bin) → CSV, or its settings
│   └── dsomod_rate.py      is a record's sample rate real: measured, copied or computed samples
├── toolchain/Containerfile podman image "dsomod-env": arm-linux-gnueabi gcc, qemu, ubi_reader, mtd-utils
├── extracted/              (generated, read-only reference)
│   ├── official/<date>/    37 official updates (20201118 … 20250418, usb_fix)
│   ├── mods/<mod>/         community mods (DavidAlfa / EEVblog), including the zipped ones
│   └── dumps/
│       ├── DSO2C10_DUMP_ORIGINAL/parts/   boot, cache, dtb, kernel, rootfs, data .bin + *_fs/ (unpacked)
│       ├── DSO2XXX_GD5F1GQ5UEYIG/parts/   (rootfs UBI is damaged: LEB 321; raw partitions only)
│       ├── platform-tools/                2022.10.28 rootfs/cache/data, uImage, dtb (+dts)
│       └── filesystem_20210416_FW3000/    copy of a file system from EEVblog
├── custom_fw/              ★ the firmware project: see custom_fw/README.md
├── sdk/python/             the scope's web API from Python: see sdk/python/README.md
├── plugins/                example plugins: see plugins/README.md
└── ext/                    firmware, protocol and simulator of the external module: see ext/README.md
```

Quick start:

```bash
cd workspace
tools/extract_all.sh                         # unpack official + mod UPKs (safe to run again)
podman run --rm -v "$PWD/..":/proj:Z -w /proj/workspace dsomod-env tools/extract_dumps.sh
cd custom_fw
make kernel                                  # network kernel and drivers (once)
make && make kernel-upk && make release      # dsomod, its packages, checksums → custom_fw/out/
cd emu && make suniv-qemu && make usb        # the emulator (once) and a virtual USB stick
USB=1 suniv/run.sh                           # boot the scope's own firmware (VNC 127.0.0.1:5901)
```

The second command needs the NAND dumps and is only for looking into them and for the
emulator's default flash image. The files you have to provide, and every step in detail, are in
the [README](../README.md#building-from-source) in the repository root.

## Notes on the firmware releases

* **20250418** (`resources/firmware/OficialFirmware/`): the newest official package. It
  updates only `phoenix`, `libanolis`, the resources, help, fonts and the FPGA bitstream
  (the same as in 20240326, FW 3209). `custom_fw` uses it as its base.
* **20250509** (4PDA): not a normal update but a **full `/dso` backup** taken from someone's
  scope (`backup.tar.gz`; it runs `rm -rf /dso/app …` and unpacks the backup). Its
  `phoenix` differs from 20250418 (dated June 2025). Do **not** use it as a base: it carries
  someone else's calibration and model files. `mkpkg.sh` refuses packages of this kind. To
  inspect it: `extracted/official/20250509/backup_contents/`.
* Updater flow: Utility → Update → `.upk` → `/dso/var/run/package/` → the `<cmd>` lines in
  `Manifest.xml` (`do_update.sh`). The community mods run `reboot -f` themselves ("to avoid
  the updater's factory reset after the update").

## Sources

* EEVblog – Hacking the DSO2X1X: https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/
* EEVblog – firmware updates FAQ: https://www.eevblog.com/forum/testgear/hantek-dso2x1x-firmware-updates-and-best-use-practices/
* F1C100s/F1C200s datasheet and user manual: `resources/docs/datasheets/`
