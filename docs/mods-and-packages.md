# Mods and packages

`workspace/custom_fw/scripts/mkpkg.sh` builds every dsomod package from a script template
in `workspace/custom_fw/templates/`. This page explains what goes into each package, what
the install script does on the scope, and how to write a new mod. Paths below are inside
`workspace/custom_fw/` unless they start with `/` (a path on the scope).

## The packages

| Package | Make target | Template | What it does |
|---|---|---|---|
| `dso3kb_dsomod_<version>.upk` | `make upk` | `do_update_install.sh` | Installs the official firmware (`BASE_FW`) and the mods in `MODS` |
| `dso3kb_dsomod_adapters.upk` | `make adapters` | `do_update_adapters.sh` | Adds drivers for more network adapters and for iPhones next to an installed dsomod of the same version or later ([below](#the-adapters-package)) |
| `dso3kb_dsomod_backup.upk` | `make backup` | `do_update_backup.sh` | Copies the whole system to the USB stick ([Backups](guides/backup-and-recovery.md#backups)) |
| `dso3kb_dsomod_uninstall.upk` | `make uninstall` | `do_update_uninstall.sh` | Removes all mods |
| `dso3kb_dsomod_restore.upk` | `make restore` | `do_update_restore.sh` | Puts chosen parts of a backup back, after a plan run ([RESTORE.md](RESTORE.md)); runs `tools/restore.sh` |
| `dso3kb_dsomod_gencal.upk` | `make gencal` | `do_update_gencal.sh` | Signal generator calibration, step by step ([GENCAL.md](GENCAL.md)); runs `tools/gencal.sh` |
| `dso3kb_dsomod_usbfix.upk` | `make usbfix` | `do_update_usbfix.sh` | Removes only phoenix's factory-mode file, saved first ([COMMUNITY_MODS.md](COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090)); runs `tools/usbfix.sh` |
| `dso3kb_dsomod_kernel_net.upk` | `make kernel-upk` | `do_update_kernel.sh` | Writes the network kernel ([kernel.md](kernel.md)) |
| `dso3kb_dsomod_kernel_stock.upk` | `make kernel-upk` | `do_update_kernel_stock.sh` | Writes the original kernel back |
| `dso3kb_dsomod_kernel_fw.upk` | `make kernel-fw` | `do_update_kernel.sh` | Installs the firewall kernel's modules and writes that kernel ([kernel.md](kernel.md#the-firewall-kernel)) |

`make` builds all but the kernel packages. Those are built only on request because
they rewrite the kernel partition.

Every package carries `tools/dsomod`, the on-device program. The scripts copy it to
`/tmp/dsomod_ui` and use it to draw the install log on the screen (`showlog`). The kernel
packages also use it to write the flash.

Every package also carries `tools/pkgcheck.sh` (from `templates/pkgcheck.sh`), which its
`do_update.sh` sources first: `pkg_lock` takes the lock that lets one package or recovery
command run at a time, and `pkg_board` runs `dsomod preflight`, the check for a suniv
DSO2000 with the known flash layout and model and for room on the flash or the stick.
What each package checks is in
[RECOVERY.md](RECOVERY.md#one-package-at-a-time-and-the-board-check).

`mkpkg.sh` replaces these placeholders in the template: `@FW_NAME@`, `@FW_VERSION@`,
`@BASE_FW@`, `@MODS@` and `@BUILD_DATE@`.

## config.mk

| Setting | Meaning |
|---|---|
| `FW_NAME` | Package name prefix (`dsomod`) |
| `FW_VERSION` | Version in the main package name |
| `BASE_FW` | Official release bundled in the main package: a folder name under `workspace/extracted/official/`. Empty means a mods-only package |
| `MODS` | Folders under `mods/` to put in the main package |

You can override a setting for one build: `make upk MODS="10-usb-console 60-dsomod"`.

## What a mod looks like

```text
mods/NN-name/
├── mod.conf        DESC="one line that says what the mod does"
├── rootfs/         files copied to / on the scope, at the same paths
├── preinstall.sh   optional: runs before rootfs/ is copied
├── install.sh      optional: runs after rootfs/ is copied
└── uninstall.sh    saved on the scope; runs when the mod is removed
```

The number at the front sets the install order: the scope installs the mod folders in
alphabetical order. `mod.conf` is for people reading the folder. A `CONFLICTS=` line in
it is a note only; nothing checks it.

The mods in this repository:

| Mod | rootfs/ | Scripts |
|---|---|---|
| `10-usb-console` | USB serial gadget modules, setup script, init script | preinstall, install, uninstall |
| `20-bmp2png` | `bmp2png`, its daemon, init script | uninstall |
| `30-date-daemon` | `/usr/bin/date_daemon`, `/etc/init.d/S99_Date_Daemon.sh` | uninstall (one line) |
| `35-factory-reset-daemon` | `reset_daemon`, init script | uninstall |
| `40-small-english-font` | replacement font (not in the repository: you add it) | preinstall (keeps the stock font), uninstall (puts it back) |
| `60-dsomod` | init script, backup script, default settings, Utility menu items (`menu.d/60-dsomod.menu`); the build adds the `dsomod` binary and `nograb.so` | install, uninstall |
| `70-network` | `dsomod-net`, init script, DHCP script, example settings file, Utility menu items (`menu.d/70-network.menu`); the build adds kernel modules and firmware | install, uninstall |

### How mkpkg.sh packs a mod

1. It copies `mod.conf` and the `*.sh` files to `package/mods/<mod>/`.
2. It merges `rootfs/` with `build/generated/<mod>/`, if that exists. `make` puts built
   files there: the `dsomod` binary and `nograb.so` for `60-dsomod`
   (`make dsomod`), and the kernel modules and firmware for `70-network`
   (`make net-modules`, [adding-drivers.md](adding-drivers.md)).
3. It makes every file in an `init.d/` folder executable.
4. It packs the result into `rootfs.tar` with owner root. The tar holds files and
   symbolic links only, no folders, so folders that already exist on the scope keep their
   owner and permissions. `tar` creates missing folders when it unpacks.

Then everything in the main package but `do_update.sh` and `Manifest.xml` (Hantek's files,
the mods, `tools/`) goes into one file, `payload.tar.xz` (since 0.16.0). The scope's updater
keeps the `.upk`, what it decrypts, the tar and the unpacked folder on the flash at the same
time, about four times the size of the package. With 6.1 MB (0.15.0) that was about 24 MB,
more than some scopes have free, and the updater stopped with error -5; with 3.6 MB it is
about 14. `mkpkg.sh` unpacks the file again and compares it, and writes its MD5 into
`do_update.sh`. BusyBox's `xz` on the scope reads it: CRC32 only, no filters.
Unpacked the contents are 20 MB, about 12 MB on the scope's flash, which packs its files itself.
With the copies that phoenix keeps meanwhile the whole installation needs about 18 MB free: in the
emulator 0.16.0 went over 0.15.0 with 17.5 MB free, 1.6 MB of them left at the lowest point; with
15.5 MB it refused and changed nothing. 0.17.0 went over 0.16.0 with 17.8 MB free, and only 0.1 MB was left at the
lowest point; much the same with 0.18.0 over 0.17.0, 0.19.0 over 0.18.0, 0.20.0 over 0.19.0 and 0.21.0 over 0.20.0. 18 MB is the least it should have.

## The adapters package

The README and the release call it the driver package.

`make adapters` builds `dso3kb_dsomod_adapters.upk` (2.2 MB): 53 kernel modules, their firmware, the iPhone program and
their licences ([what they are for](guides/network-adapters.md)). It is a package of its own because the main package has no
room for them (above).

* It checks that dsomod 0.19.0 or later is installed (`adapters_merge` in `/usr/sbin/dsomod-net`); otherwise it changes nothing.
* It needed 9 to 9.5 MB of free flash while it was installed in the emulator, and takes 4.4 MB afterwards. With 6 MB free it refused
  and changed nothing.
* It writes with `dsomod-switch`, like the main package: all files or none, also after a power cut.
* It is not a mod in `/etc/dsomod/installed`, so an update of the main package leaves it alone. Its remover is
  `/etc/dsomod/mods/adapters.uninstall`; the uninstall package runs it.
* The network kernel is not checked, only named in the log: the files do nothing without it.

## What the main package does on the scope

`templates/do_update_install.sh`, in order:

1. Deletes the updater's `.upk` and tar, which are not needed any more, checks
   `payload.tar.xz` against its MD5 and unpacks it into the package's folder. If that
   fails, it writes `FAILED:` with the reason and `Nothing was changed.` to the log,
   deletes `/dso/var/run` and reboots.
   Then it takes the package lock (waits up to 10 minutes for another package; changes nothing
   if it stays taken), copies `tools/dsomod` to `/tmp/dsomod_ui`, stops phoenix and
   D-Bus, and stops any running `dsomod`. Then checks the board, the flash layout and
   the model; a refusal changes nothing.
2. Puts `dsomod-switch` and its start script `S03dsomod-switch.sh` in place (each synced
   before its rename), and lets it finish anything an earlier install left.
3. **[1/5] Free space.** The mods' files are unpacked next to the package before they
   are switched, one mod after the other, and each mod's `rootfs.tar` is deleted as soon
   as it is unpacked. So there must be room for the largest one; without it the install
   stops here and changes nothing.
4. **[2/5] Staging.**
   - Hantek's files: `mkpkg.sh` turns the steps of Hantek's `do_update.sh` into
     `official/files.list` (`scripts/official_files.py`, which refuses a script with
     steps it does not know). Hantek's script itself is not run, and neither is its hook
     that runs `do_other_update` from the USB stick. A mods-only package has no list.
   - Every mod's `preinstall.sh` runs, then its `rootfs.tar` is unpacked to
     `/dso/var/run/stage/<mod>/`.
   - `dsomod-switch stage` moves each new file next to the file it replaces, as
     `FILE.dsomod-new`, and skips files that are already the same. If anything fails, the
     staged files are removed and nothing was changed.
5. **[3/5] Dropped mods.** Reads `/etc/dsomod/installed`. A mod listed there but missing
   from this package is removed with its saved uninstall script.
6. **[4/5] Switch.** `dsomod-switch commit` writes its journal to the flash, then
   renames every staged file over the old one. After a power cut in between,
   `S03dsomod-switch.sh` finishes the renames at the next start, before anything else of
   dsomod or phoenix starts.
7. **[5/5] Install steps.** Every mod's `install.sh`, then its `uninstall.sh` is saved as
   `/etc/dsomod/mods/<mod>.uninstall`.
8. Writes the list of installed mods to `/etc/dsomod/installed` and the version to
   `/etc/dsomod/version`.
9. Saves the log as `/etc/dsomod/install.log` and `dsomod_install.log` on the stick,
   deletes `/dso/var/run` and reboots. Rebooting here also skips the factory reset that
   the stock updater would do next ([upk-format.md](upk-format.md)).

Installing a newer main package over an older one is the normal way to update: each
mod's files are replaced, and mods no longer in `MODS` are removed in step 5.

The uninstall package (`templates/do_update_uninstall.sh`) stops phoenix, runs every
`/etc/dsomod/mods/*.uninstall` and deletes `/etc/dsomod`. The official firmware stays.
If the network kernel is installed, the kernel stays too, and so do the files the stock
kernel package needs (`/etc/dsomod/kernel`, `kernel_orig.uImage`, `kernel_install.log`).

## Writing the scripts

- They run as root in BusyBox `sh`.
- `preinstall.sh` and `install.sh` are sourced (`.`) in a subshell whose current folder
  is the mod's folder in the package. All mods' `preinstall.sh` run before any file is
  replaced, and all `install.sh` after all files are in place. `uninstall.sh` is sourced in a subshell whose
  current folder is `/`. `exit` ends only that step.
- A failing command does not stop the install. Check what you depend on and print a
  clear message; the output goes to the screen and the install log.
- `uninstall.sh` must undo everything that `rootfs/` and `install.sh` did. It is copied
  to the scope at install time, so it cannot use files from the package.
- To replace a stock file, back it up in `preinstall.sh` (before `rootfs.tar` overwrites
  it) and put it back in `uninstall.sh`. `40-small-english-font` does this.
- User settings must survive a reinstall. Do not put them in `rootfs/`; create them in
  `install.sh` only when they are missing. `60-dsomod` does this with `dsomod.conf` and
  `oc.conf`.
- To change a system file (`/etc/inittab`, `/etc/mdev.conf`, `/etc/passwd`,
  `/etc/shadow`), write `FILE.new` (start it with `cp -p FILE FILE.new` to keep the mode),
  check it, sync, then rename it: the `put_file` function in `10-usb-console/install.sh`
  does this. Never `sed -i` or `>>` a boot file: after a power cut it can be empty
  ([RECOVERY.md](RECOVERY.md), U8 and B4). `tests/safety/sysfiles_test.sh` tests the mods
  that do it.
- Programs that start at boot go in `/etc/init.d/` as `S<NN>name.sh`.
- Programs must be built for the scope: ARMv5TE (ARM926EJ-S), soft float. The scope has
  glibc 2.23; a static binary avoids library mismatches. `src/dsomod/Makefile` shows the
  compiler flags dsomod uses in the build container.

## Adding a mod

1. Make the folder:
   ```sh
   cd workspace/custom_fw
   mkdir -p mods/50-hello/rootfs/usr/bin
   cp ~/hello mods/50-hello/rootfs/usr/bin/hello
   echo 'DESC="Example: installs /usr/bin/hello"' > mods/50-hello/mod.conf
   echo 'rm -f /usr/bin/hello' > mods/50-hello/uninstall.sh
   ```
2. Add `50-hello` to `MODS` in `config.mk`.
3. If the mod has something the user should reach from the scope, give it an item in
   the phoenix menu where it belongs: `mods/50-hello/rootfs/usr/share/dsomod/menu.d/50-hello.menu`,
   and an `rm -f` of that file in `uninstall.sh`. The format and the rules for the
   command are in [NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md).
4. Run `make upk`. The build prints `[ok] verified dso3kb_dsomod_<version>.upk`.
5. Install the package in the emulator ([emulator.md](emulator.md)) and check
   `/etc/dsomod/install.log`. Then install the uninstall package and check that nothing
   is left behind.

## Checks during the build

- The `BASE_FW` folder must exist (run `workspace/tools/extract_all.sh`).
- `mkpkg.sh` refuses a `BASE_FW` that is a full `/dso` copy rather than an official update
  ([upk-format.md](upk-format.md), "Packages from other people").
- The `WORKPATH=` change in Hantek's script must succeed.
- Every name in `MODS` must be a folder under `mods/`.
- `do_update.sh` must pass `sh -n`.
- Every package is unpacked again and compared with what went into it
  (`[ok] verified`).
- The kernel packages have their own checks ([kernel.md](kernel.md)).
