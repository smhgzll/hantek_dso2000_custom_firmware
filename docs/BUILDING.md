# Building from source

[← Back to the README](../README.md) · [Warnings](../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Everything that goes on the scope is compiled inside a container (`dsomod-env`: Debian with
an ARM cross compiler), so the host needs only a few tools.

In short, once the [files that are not in this repository](#3-add-the-files-that-are-not-in-this-repository)
are in place:

```sh
cd workspace
tools/extract_all.sh       # unpack the official firmware
cd custom_fw
make kernel                # the network kernel and its drivers (once)
make                       # dsomod and its packages
make kernel-upk            # the two kernel packages
make release               # checksums
ls -l out/
```

| Step | Command | Output |
|---|---|---|
| Unpack the official firmware | `tools/extract_all.sh` | `workspace/extracted/official/` |
| Container image (the first `make` builds it) | `make image` | `dsomod-env`, about 1.4 GB |
| Network kernel and drivers | `make kernel` | `kernel/build/out-net/`; the whole build tree takes about 1.3 GB |
| dsomod and the main, backup, restore, gencal, usbfix and uninstall packages | `make` | `out/*.upk` |
| Kernel packages | `make kernel-upk` | `out/dso3kb_dsomod_kernel_{net,stock}.upk` |
| Firewall kernel (optional) | `make kernel-fw` | `out/dso3kb_dsomod_kernel_fw.upk` |
| Checksums and the list of packages | `make release` | `out/SHA256SUMS`, `out/compatibility.json` |

## 1. Install the host tools

You need Linux on x86-64 with **rootless podman**, `make`, `gpg`, `python3`, `tar`,
`gzip` and `file`.

```sh
sudo dnf install podman make gnupg2 python3 file        # Fedora
sudo apt install podman make gnupg python3 file         # Debian / Ubuntu
```

Free disk space: about 3 GB for the firmware build, plus about 2 GB if you also build the
emulator.

Only for the [checks](#7-run-the-checks) and the emulator's helper scripts: `gcc`, `g++`,
`node`, Python with NumPy, SciPy and Pillow, and `mtools`.

## 2. Get the source

```sh
git clone -b slop_firmware https://github.com/smhgzll/hantek_dso2000_custom_firmware.git dsomod
cd dsomod
```

## 3. Add the files that are not in this repository

These files are copyrighted or specific to your device, so you have to provide them
yourself:

| File | Put it here | Needed for |
|---|---|---|
| Official firmware `dso3kb_20250418.upk` (from Hantek) | `resources/firmware/official/dso3kb_20250418.upk` | every package: the main package bundles it, and all packages use its manifest as a template |
| Hantek's GPL source release (`SourceCode.rar`) | unpack it so that `workspace/extracted/sources/SourceCode/linux_220412.tar.gz` exists | `make kernel` |
| Your scope's stock kernel | `workspace/extracted/dumps/hantek-kernel-156/uImage` | `make kernel-upk` (the stock package) and the boot logo of the network kernel |

Hantek's GPL source and the community firmware collection are linked from the EEVblog
thread [Hacking the DSO2x1x](https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/).

The stock kernel comes from your own backup (`dso3kb_dsomod_backup.upk`, see
[Installation](../README.md#installation)). The kernel partition is `mtd3_kernel.bin`; this cuts the
kernel image out of it:

```sh
K=dsomod_backup/<serial>_<date>_full/mtd3_kernel.bin
mkdir -p workspace/extracted/dumps/hantek-kernel-156
head -c $((64 + $(od -An -tu4 --endian=big -j12 -N4 "$K"))) "$K" \
  > workspace/extracted/dumps/hantek-kernel-156/uImage
```

The folder name says 156 because that is the kernel version on current scopes. If your
scope runs an older kernel, put that one here instead.

## 4. Unpack the official firmware

```sh
cd workspace
tools/extract_all.sh
```

This decrypts every `.upk` under `../resources/` into `extracted/official/<date>/` and
`extracted/mods/`. You can run it again at any time; it skips what is already unpacked.

## 5. Build the network kernel

Do this before the packages, also if you do not want to install the kernel: the main package
carries its WiFi and Ethernet drivers. To build without any network part, take `70-network`
out of `MODS` in `config.mk` and skip this step.

```sh
cd custom_fw
make kernel            # JOBS=8 make kernel uses 8 parallel jobs (default 4)
```

The first run builds the container image, which needs an internet connection and takes
the longest. Then `kernel/build.sh`:

1. unpacks Hantek's kernel source;
2. applies `kernel/patches/`, which add the NAND chip of newer scopes and fix the boot logo;
3. adds the network options from `kernel/net.config`;
4. builds the kernel (XZ-compressed) and its modules.

The build stops with an error if the kernel image is larger than 3 MiB, because the
scope's boot loader reads only the first 3 MiB.

The kernel shows Hantek's logo from your own stock kernel. `make kernel LOGO=dsomod` builds
it with dsomod's picture instead ([docs/kernel.md](kernel.md#patches)).

## 6. Build the packages

```sh
make             # dsomod, then the six packages below
make kernel-upk  # _kernel_net.upk and _kernel_stock.upk
make kernel-fw   # only if you want it: _kernel_fw.upk (builds the firewall kernel first)
make release     # out/SHA256SUMS and out/compatibility.json
ls -l out/
```

`make` writes `dso3kb_dsomod_<version>.upk` and the `_backup`, `_restore`, `_gencal`,
`_usbfix` and `_uninstall` packages to `out/`. One of them alone: `make upk`, `make backup`,
and so on.

Each package is unpacked again after it is built and compared with its contents; the
build prints `[ok] verified` for it. `make kernel-upk` also refuses to build a network
kernel package if the kernel lacks the driver for any flash chip that Hantek's own kernel
supports. `make release` stops if a package of another version is still in `out/`: move it
away first.

Settings are in `workspace/custom_fw/config.mk`:
- `FW_VERSION`: the version in the package name and in the dsomod menu. For one build:
  `make FW_VERSION=0.10.1`.
- `BASE_FW`: the official firmware bundled in the main package. Leave it empty for a
  mods-only package; the scope must then already run 20250418.
- `MODS`: the mods to install, in install order.

Other useful targets:
- `make dsomod` rebuilds only the device tool and the hooks (`nograb.so`).
- `make plugins` packs the example plugins; `make plugin-sign` builds the tool that signs
  plugins ([docs/PLUGINS.md](PLUGINS.md)).
- `make shell` opens a shell in the build container.
- `make clean` removes `build/` and `out/`, with everything you kept there.

## 7. Run the checks

These run on the PC, without a scope or an emulator:

```sh
for t in web sdk la gfx clock keys mouse term text menu trig align meas smooth cal jitter resp rate spectrum harm brand meter cam sdr ext plugins; do
  make test-$t > /tmp/test-$t.log 2>&1 && echo "$t ok" || echo "$t FAILED: /tmp/test-$t.log"
done
```

The comment at the top of `workspace/custom_fw/Makefile` says what each one checks.

## 8. Test in the emulator before you flash (recommended)

```sh
cd emu
make suniv-qemu                  # build QEMU with the scope machine (once)
make usb                         # virtual USB stick with ../out/*.upk on it
NAND=build/nand.bin USB=1 suniv/run.sh
```

The screen is on `vnc://127.0.0.1:5901`. Install the packages there through
**Utility → Update → Update Firmware**, exactly as on the scope.

With the network kernel and the main package installed there, `USBNET=1` adds a wired
network: the web page is then on `http://127.0.0.1:8080`, SSH on port 2223 and SCPI on port
5025 of your PC.

```sh
NAND=build/nand.bin USB=1 USBNET=1 suniv/run.sh
```

`NAND=` takes a 128 MiB flash image, which must be inside the `workspace` folder. To make
one from your backup, run this in its `*_full` folder:

```sh
cat mtd0_boot.bin mtd1_cache.bin mtd2_dtb.bin mtd3_kernel.bin mtd4_rootfs.bin mtd5_data.bin \
  > ../../workspace/custom_fw/emu/build/nand.bin
```

For scopes with GD5F1GQ5 NAND (2023+ production), also set
`QEMU_EXTRA="-global spi-nand.jedec-id=0xc85100 -global spi-nand.oob-size=128"`. More
details, including how to test a kernel and how to pass a real WiFi dongle to the
emulator, are in [docs/emulator.md](emulator.md).

## Troubleshooting

| Message | Fix |
|---|---|
| `official 20250418 not extracted (run tools/extract_all.sh)` | Check that `resources/firmware/official/dso3kb_20250418.upk` exists, then run step 4. |
| `linux_220412.tar.gz: Cannot open` (from `tar`) | Hantek's GPL source is missing (step 3). |
| `net kernel not built: run 'kernel/build.sh net'` (from `make`), `kernel not built: run 'make kernel' ...` (from `make kernel-upk`) | Run step 5 first. |
| `out/... is not a ... package: move it away first` (from `make release`) | A package of another version, or a file you added, is in `out/`. Move it somewhere else. |
| `missing .../hantek-kernel-156/uImage` | Add your stock kernel (step 3). |
| `network kernel lacks SPI NAND ...` | A file in `kernel/patches/` did not apply. Delete `kernel/build/linux` and run `make kernel` again. |
| `ERROR: uImage is ... bytes, U-Boot loads only 3145728` | The kernel configuration grew too much. Remove options from `kernel/net.config`. |
| podman permission errors | Use rootless podman as your normal user, not `sudo`. |

## Repository layout

```
docs/                       developer documentation
workspace/
├── custom_fw/              the firmware project
│   ├── config.mk           version, official firmware, mods
│   ├── src/dsomod/         dsomod (C): menu, instruments, web server and page, SCPI, kernel
│   │                       flasher; nograb.so, the in-memory hooks into the scope application
│   ├── mods/               one folder per mod: files plus install/uninstall scripts
│   ├── kernel/             network kernel: config fragments, patches, build, module staging
│   ├── templates/          the update scripts inside the packages
│   ├── scripts/            package builder (mkpkg.sh), release files (release_files.sh)
│   ├── tests/              checks that run on the PC (make test-...)
│   ├── emu/                QEMU emulators (suniv/ = model of the scope's SoC)
│   └── docs/NETWORK.md     network and kernel design notes, recovery
├── tools/                  .upk unpack/pack, firmware and flash dump extraction, record tools
├── sdk/python/             the web API from Python (dsomod_web.py, dsomod_multi.py)
├── plugins/                example plugins
├── ext/                    firmware for an ESP32 or RP2040 module on the USB port
└── toolchain/              container image with the cross compiler
gallery/                    photos and screenshots
```

Developer documentation is in [docs/](README.md):

- [The UPK update file](upk-format.md): its format, and how to unpack and build one
- [Mods and packages](mods-and-packages.md): what the packages do on the scope, how
  to write a mod
- [The network kernel](kernel.md): how it is built and written, and how to recover
- [Adding a USB network driver](adding-drivers.md)
- [The emulators](emulator.md)
- [The hardware test plan](HARDWARE_TEST_PLAN.md): what to try on a real scope, safest
  first, and what to report

More detailed working notes are in `workspace/custom_fw/docs/NETWORK.md` (network and
kernel design) and the README files under `workspace/` (emulators, front-panel codes, the
FPGA protocol).
