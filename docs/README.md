# Developer documentation

These notes explain how dsomod is built, for anyone who wants to change it, check it, or
reuse parts of it. The user guide (warnings, installation, backups) is the
[README](../README.md) in the repository root. Read its warnings first.

| Document | What it covers |
|---|---|
| [upk-format.md](upk-format.md) | The `.upk` update file: its layers, how the scope installs it, how to unpack and build one by hand |
| [mods-and-packages.md](mods-and-packages.md) | How the dsomod packages are put together, the install and uninstall order, how to write a mod |
| [kernel.md](kernel.md) | Why the kernel had to change; how the network kernel is configured, patched and built; how it is written to the scope and put back |
| [adding-drivers.md](adding-drivers.md) | Step by step: add a USB WiFi or Ethernet driver |
| [emulator.md](emulator.md) | The QEMU emulators: what they model, how to run them, how to test packages and kernels before they reach a real scope |

Paths are given from the repository root. "The scope" means a Hantek DSO2C10, DSO2C15,
DSO2D10 or DSO2D15. Hantek's internal name for this family is `dso3kb`, which is why every
package name starts with it.

## How the pieces fit

```text
Hantek GPL source ──► kernel/build.sh net ──┬─► uImage ──► mkpkg.sh kernel ──► dso3kb_dsomod_kernel_net.upk
                                            └─► modules ──► kernel/stage_modules.sh ──► build/generated/70-network/

official .upk ──► tools/extract_all.sh ──► extracted/official/20250418/ ──┐
mods/<NN-name>/ ──────────────────────────────────────────────────────────┤
build/generated/<NN-name>/ ───────────────────────────────────────────────┤
                                                                          └─► mkpkg.sh install ──► dso3kb_dsomod_<version>.upk
```

`kernel/`, `mods/`, `build/` and `mkpkg.sh` (in `scripts/`) are under
`workspace/custom_fw/`; `tools/` and `extracted/` are under `workspace/`. `make kernel`,
`make` and `make kernel-upk` in `workspace/custom_fw/` run these steps (see "Building
from source" in the README).

## Working notes

The notes written while the work was done have more detail on some topics that these
pages leave out, such as the web UI, network SCPI and the model of the measurement FPGA:
[workspace/custom_fw/docs/NETWORK.md](../workspace/custom_fw/docs/NETWORK.md),
[emu/suniv/README.md](../workspace/custom_fw/emu/suniv/README.md) and the other README
files under `workspace/`. They are dated logs of what was found and tested, so some
details may be older than these pages.
