# Backups, uninstall and recovery

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

## Backups

### Full backup

You can make a full backup in two ways:
- with `dso3kb_dsomod_backup.upk`, which works on a stock scope;
- after installation, from the dsomod menu: **Tools → Full system backup**.

The backup changes nothing on the scope. It needs at least 256 MB free on the stick and
takes a few minutes. Don't unplug the stick or turn the scope off until it has finished.
At the end it reads every file back and checks it; if anything could not be written, it
says "the backup is NOT complete" and what is missing. Such a backup is not a backup:
make it again.

It is written to `dsomod_backup/<serial>_<date>_full/` on the stick. The scope has no
clock battery, so the date can show as 1970-01-01.

| File | What it is | What it is for |
|---|---|---|
| `eeprom.bin` | model, serial number and calibration data | **The part you cannot get anywhere else.** Keep it safe. |
| `mtd0_boot.bin`, `mtd2_dtb.bin`, `mtd3_kernel.bin` | raw images of the boot loader, device tree and kernel partitions | Can be written back over FEL/fastboot. |
| `fs_rootfs.tar.gz`, `fs_dso.tar.gz`, `fs_cache.tar.gz`, `fs_data.tar.gz` | the file systems, including the scope's calibration files in `/cache` | Restoring files. |
| `mtd1_cache.bin`, `mtd4_rootfs.bin`, `mtd5_data.bin` | raw images of the UBI partitions | Reference, and building an [emulator](../BUILDING.md#8-test-in-the-emulator-before-you-flash-recommended) image. **Never write these back raw**: that corrupts the flash. Restore from the `.tar.gz` files instead. |
| `info/` | system information, kernel log, versions | Troubleshooting. |
| `MD5SUMS` | checksums of all the files | Checking the copy. |

### Check the copy

After copying the backup to your PC, check it:
```sh
cd dsomod_backup/<serial>_<date>_full
md5sum -c MD5SUMS        # every line must end in "OK"
```

Also make sure `eeprom.bin` is there. If the scope could not read the EEPROM, the reason
is in `info/eeprom.err`.

### Keeping it safe

- Keep at least two copies, for example on your PC and on a second disk.
- Keep the backup private: it contains your serial number and calibration data.

### Kernel backups

The network kernel package saves the kernel automatically, in two places:
- **On the stick, every time:** `dsomod_backup/kernel/<serial>_<date>_kernel.uImage`.
  Copy it to your PC as well.
- **On the scope, once:** the original kernel, as `kernel_orig.uImage` in `/data/dsomod/` (in
  `/etc/dsomod/` when the scope has no data partition mounted).
  `dso3kb_dsomod_kernel_stock.upk` restores from this copy.

### Restore

`dso3kb_dsomod_restore.upk` (or dsomod menu → Tools → Restore from USB backup) puts back
settings, the model and serial number, calibration files, the EEPROM, `/dso` or the
kernel from a backup. It also puts them back after a FEL recovery. Identity, calibration
and EEPROM data are only taken from a backup of the same scope. The first run changes
nothing and writes a plan to the stick. Step by step: [docs/RESTORE.md](../RESTORE.md).

### When to make a new backup

- before you install a kernel package or a new version;
- after you run a self-calibration on the scope, because the calibration data changes.

## Uninstall and recovery

- **Start once without dsomod**, to see whether a problem comes from it: switch the scope on
  with a stick that has an empty file named `dsomod_safe`
  ([docs/RECOVERY.md](../RECOVERY.md#safe-mode-and-the-boot-menu)).
- **Remove the mods:** install `dso3kb_dsomod_uninstall.upk`. The official firmware and
  the kernel stay.
- **Put back settings, calibration or files from a backup:** `dso3kb_dsomod_restore.upk`
  ([docs/RESTORE.md](../RESTORE.md)).
- **Go back to the original kernel:** install `dso3kb_dsomod_kernel_stock.upk`. It uses
  the copy your scope saved when the network kernel was installed. The kernel inside the
  package is only a last resort.
- **The scope hangs at the boot logo or freezes after a settings change:** the saved UI
  settings may be damaged. Put an empty `dsomod_menu` file on a stick and plug it in, then
  dsomod menu → Tools → Reset scope UI settings. Over SSH or the USB console the same is
  `rm -f /data/setup/last.pho /dso/etc/aslf/*` and `/sbin/reboot`. Without dsomod, the
  community's factory reset daemon (`35-factory-reset-daemon`, off by default) or the SCPI
  command `PRIVate:FACTORY:RESET` do the same (forum reports; dsomod has not tested
  either on a hung scope).
- **The scope hangs after overclocking:** power-cycle it. Put an empty `DISABLE_OC` file
  on the stick if needed; the failsafe also switches overclock off after a crash.
- **The scope does not boot after a kernel install:** use FEL recovery. See
  [If the scope does not boot](../kernel.md#if-the-scope-does-not-boot) in the developer
  documentation, and note the warning above about newer units.
