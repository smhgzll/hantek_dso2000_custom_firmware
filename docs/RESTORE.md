# Restore from a backup

dsomod's guided restore puts parts of a [full backup](guides/backup-and-recovery.md#backups) back on the
scope. It works in two steps. The first run only checks and reports; you choose on a PC
what to restore; the second run restores exactly that. Before anything is written, the
scope's present state of those parts is saved to the stick, so a restore can be undone.

| | |
|---|---|
| Where | `dso3kb_dsomod_restore.upk` (works on a stock scope too); dsomod menu → Tools → **Restore from USB backup** |
| Package | separate package; the script is `mods/60-dsomod/rootfs/usr/share/dsomod/restore.sh` |
| Emulator | tested (2026-12-07; rootfs, dtb, dry run: 2026-12-09), see [below](#tests) |
| Real scope | **not tested yet** |

## What can be restored

| Item | What it writes | Taken only when |
|---|---|---|
| `settings` | `/data` (saved setups, references, masks, waveforms) and `/cache/anolis.conf`. Files saved after the backup stay. | the backup's checksums are right |
| `identity` | `/cache/system.inf` (model, serial number, PCB, language) and `/cache/board.data`: what a FEL recovery resets | the backup was made on **this** scope |
| `calibration` | `/cache/cali.dat`, `/cache/gnd.dat`, `/cache/dds_calbration.dat` | the backup was made on **this** scope |
| `eeprom` | the 256-byte EEPROM: model, serial number, calibration | the backup was made on this scope, **and** the serial number inside the EEPROM image equals the chip's (checked again by `dsomod eeprom-write`). Only differing bytes are written; the whole chip is read back. |
| `app` | `/dso`: phoenix, its libraries and files (not `/dso/var`) | dsomod is not installed (install the uninstall package first) |
| `rootfs` | the root file system's files from `fs_rootfs.tar.gz`, file by file ([below](#the-root-file-system)) | the backup was made on **this** scope, with the same flash layout and model; dsomod is not installed |
| `dtb` | the device tree partition from `mtd2_dtb.bin` ([below](#the-device-tree)) | the backup was made on this scope, with the same flash layout; the tree is for this board; no bad block where U-Boot reads it |
| `kernel` | the kernel partition, with the same flasher as the kernel packages: it checks the image (CRC, size, U-Boot's 3 MiB limit), refuses bad blocks in the area U-Boot reads, writes, reads back, and puts the old kernel back if the write fails | the image passes those checks; the backup's flash layout is this scope's |

Never restored by this tool: the boot loader (`mtd0`, [below](#the-boot-loader)). The plan
only compares it with the backup. The raw UBI images in a backup (`mtd1_cache.bin`,
`mtd4_rootfs.bin`, `mtd5_data.bin`) are never written back: the root file system comes
back from its `.tar.gz`, file by file.

"The same flash layout" means: the backup's copy of `/proc/mtd` (`info/proc_mtd.txt`)
equals the scope's, byte for byte. The plan shows the scope's partitions (size, erase
block, page size, writable, bad blocks) and says whether the layout matches.

Identity, calibration and EEPROM data from another scope are always refused. Each scope
has its own.

"Made on this scope" means: the serial number in the backup's `system.inf` equals the one
in the scope's `/cache/system.inf`, **or** the serial number in the backup's `eeprom.bin`
equals the one in the scope's EEPROM. The copy it is taken from must pass its `MD5SUMS`
check. The second way is there for a scope whose `/cache` was reset (below): the EEPROM is
a separate chip that a FEL recovery of the NAND does not write.

## How to use it

1. Put the stick with the backup (`dsomod_backup/<serial>_<date>_full/`) into the scope.
2. Install `dso3kb_dsomod_restore.upk` (Utility → Update), or open the dsomod menu →
   Tools → Restore from USB backup. This first run changes nothing. It:
   * picks the backup: the only one of this scope on the stick, or the one named in
     `BACKUP=`;
   * checks the files against the backup's `MD5SUMS`;
   * compares each item with the scope (for example `/cache/gnd.dat: differs`);
   * writes the report to `dsomod_restore_plan.txt` and a `dsomod_restore.txt` to fill
     in.
3. On a PC, open `dsomod_restore.txt` and list the items, for example:

   ```text
   BACKUP=
   RESTORE=settings calibration
   ```

   To see what a run would do without writing anything, add `DRYRUN=yes`. The package
   then runs every check, lists what it would write and stops ("Nothing was changed - dry
   run").
4. Run the package (or the menu item) again. Every listed item is checked first; if one
   is refused, nothing is written. Then:
   * the present state of those items goes to `dsomod_backup/<serial>_<date>_prerestore/`;
   * the items are restored in this order: settings, identity, calibration, app, rootfs,
     eeprom, dtb, kernel. Files come first; the two partitions U-Boot reads come last,
     the kernel at the very end. A partition is written only when every item before it
     worked;
   * the files of settings, identity, calibration and app are unpacked on the scope's
     flash first, beside the files they replace, and then all renamed at once with
     `dsomod-switch`, the main package's [file switch](RECOVERY.md#the-file-switch).
     Files that are already the same are not written. A power cut leaves the old or the
     new files, never half-written ones; the next start (with dsomod installed) or the
     next restore run finishes a switch the cut interrupted. The restore refuses to
     start when the scope's flash has no room to unpack them;
   * the log goes to `dsomod_restore.log`;
   * `dsomod_restore.txt` is renamed to `dsomod_restore.txt.done`, so the next run does
     not repeat the restore.

   In the dsomod menu, the plan is shown first and the restore needs a confirmation.
   The package reboots the scope when it has finished.

**To undo** a restore, name the `_prerestore` folder in `BACKUP=` and run it again with
the same items.

## After a FEL recovery

Hantek's Platform-tools (FEL) write the whole NAND, `/cache` included. Afterwards the
scope shows "undefined" or wrong values for model and serial number, and the channel and
generator calibration are gone (forum reports; see [COMMUNITY_MODS.md](COMMUNITY_MODS.md)).
dsomod is not installed any more, but the restore package brings its own tools:

1. Put the stick with the scope's backup in and install `dso3kb_dsomod_restore.upk`. The
   plan should say "made on this scope (same serial number in the EEPROM)". If the
   EEPROM was changed too, it says "NOT made on this scope", and the identity and
   calibration cannot be restored with this package.
2. Put `RESTORE=identity calibration` in `dsomod_restore.txt` and install the package
   again.
3. After the reboot, check Utility → System Info, then reinstall dsomod if you want it.

This path was tested in the emulator by resetting `/cache` by hand; a real FEL recovery
was not done.

## Results

| Package message | Meaning |
|---|---|
| OK - restored, rebooting | every listed item was restored |
| Nothing was changed | plan only, or a check refused an item; the reason is in the log |
| Nothing was changed - dry run | `DRYRUN=yes`: every check passed; the log lists what would be written |
| FAILED - not everything was restored | a write failed. The safety copy is on the stick. A failed kernel or device tree write puts the old one back. |
| CRITICAL - kernel or device tree partition may be damaged | the write failed and the old contents could not be written back. Do not power off. Run the restore again with the `_prerestore` folder in `BACKUP=` (kernel: or install the stock kernel package) while the scope still runs. If it does not boot: FEL. |

`restore.sh` exit codes: 0 done, 1 refused or nothing to do (nothing written), 2 a write
failed, 3 the kernel or device tree partition may be damaged, 10 (plan) the listed items
can be applied, 11 dry run (every check passed, nothing written).

## The root file system

The root file system is UBIFS on `mtd4`, mounted as `/` while the scope runs. A raw
write of the partition would need it unmounted, and the scope would not boot for the
whole write. So `rootfs` works on files instead, with `dsomod rootfs`:

```text
gunzip -c fs_rootfs.tar.gz | dsomod rootfs check|apply [--list FILE] [--extras|--remove-extras]
```

* It reads the backup's tar archive (ustar, GNU and pax long names) and checks every
  header. A damaged or cut-off archive, a member with `..` or an empty path, and an
  empty archive are refused before anything is written.
* `check` compares each member with the live file (content, link target, owner, mode)
  and writes nothing. The plan lists what differs, what is missing and, with
  `--extras`, the files the backup does not have.
* `apply` writes each file that differs beside its target (`.dsomod-rst.<name>`), with
  the owner, mode and time from the archive, syncs it and renames it over the target.
  Each file is either the old one or the new one, never half written. Symbolic and hard
  links are made the same way; folders are created; a different owner or mode is fixed
  in place. Before each file, it checks that the file system has room for it.
* It leaves paths on other file systems (`/dso`, `/cache`, `/data`, `/tmp`, `/proc`, ...)
  and device files alone.
* Files the backup does not have stay, unless `ROOTFS_EXTRA=remove` is set in
  `dsomod_restore.txt`. `/etc/dsomod` is always kept. If the backup lacks a file the
  system cannot start without (busybox, `/sbin/init`, `/etc/inittab`, the C library,
  ...), removal is refused: the archive is incomplete.
* It ignores hang-up, interrupt and termination signals while it writes.

`rootfs` is refused while dsomod is installed (the backup does not have dsomod's files;
install the uninstall package first) and when the backup's model (`system.inf`) differs
from the scope's. The safety copy takes the scope's present files of the same folders.

## The device tree

The device tree partition (`mtd2`, 2 MiB) holds one flattened device tree. U-Boot reads
its first 0x5000 bytes, raw, without skipping bad blocks (`spi_nand read 80c00000 d00000
5000`). `dsomod dtb` does the work:

```text
dsomod dtb info | check FILE | backup FILE | flash FILE [--backup FILE]...
dsomod part info | compare NAME FILE
```

* `info` shows the partition, its bad blocks (and those in the area U-Boot reads) and the
  present tree.
* `check` reads the tree's header and its root `model` and `compatible`. It refuses a
  tree larger than U-Boot's 0x5000 bytes, a file larger than the partition, a file with
  anything but erased bytes (`FF`) after the tree, and a tree whose `compatible` is not
  the running board's (`/proc/device-tree/compatible`).
* `flash` refuses a bad block in the area U-Boot reads. It reads the present first erase
  block, keeps the present tree at 1 MiB in the partition (flash 0xE00000, which U-Boot
  does not read), writes the new tree, reads it back and compares. If the write or the
  comparison fails, it writes the old block back (exit 2), and says "RESTORE FAILED" when
  that fails too (exit 3: FEL). If the partition already holds the same tree, it writes
  nothing. After a power cut during the write, the scope boots with the kept tree from
  the UART ([RECOVERY.md](RECOVERY.md#booting-the-kept-device-tree)), and `flash` then
  repairs the partition: a damaged tree with a valid kept copy below it is taken as the
  dtb partition, and the kept copy is what a failed write puts back.
* `check` also accepts a dump of the partition that holds a kept tree at 1 MiB.
* `part compare` compares a backup's dump with a partition, erase block by erase block,
  skipping bad blocks, and writes nothing.

## The boot loader

The `boot` partition (`mtd0`, 3 MiB) holds the boot0 SPL (`eGON.BT0`, at 0), U-Boot
(at 0xD000) and the boot logo (at 0x200000). The restore never writes it, from the
package or the menu. `RESTORE=boot` is refused with a message that FEL is needed. The
plan compares it with the backup's `mtd0_boot.bin` and says whether it differs.

Why not:

* **No way back on failure.** Writing `mtd0` starts with erasing its first block, which
  holds the SPL. If the write fails or the power goes, the scope cannot start at all;
  only FEL can bring it back. For the kernel and the device tree, a failed write still
  leaves a running Linux that can write the old contents back.
* **FEL is not proven for newer scopes.** The U-Boot files in Hantek's platform-tools do
  not know the GD5F1GQ5UExxG flash of newer scopes ([kernel.md](kernel.md#if-the-scope-does-not-boot)).
  On those, a damaged boot loader may have no tested way back.
* **It cannot be tested here.** The emulator starts the kernel itself and does not run
  the boot ROM, the SPL or U-Boot, so a written boot partition could not be checked.
* **It is not needed.** A scope that boots Linux has a working boot loader. A scope
  whose boot loader is damaged does not boot, so it cannot run the restore package
  anyway: that is FEL's job. The 2021 and 2023 boot loaders also differ (U-Boot
  2018.01 builds of 2021-05-25 and 2023-06-12; the 2023 one knows the newer flash chip),
  so a boot loader from the wrong backup could make a working scope unbootable.

dsomod never writes `mtd0` anywhere.

## The EEPROM

`dsomod eeprom-write FILE [--check]` is the only way dsomod writes the EEPROM.

* It refuses any file that is not 256 bytes.
* It refuses unless the serial number field (bytes 8–23) of the file is readable and
  equal to the chip's.
* It writes only the bytes that differ, one byte per I²C write, so the chip's page size
  does not matter.
* It retries a write while the chip is busy (up to 50 ms).
* It reads the whole chip back and compares it with the file.
* `--check` reports how many bytes differ and writes nothing.

## Tests

In the suniv emulator ([emulator.md](emulator.md)), with a made-up test EEPROM (model
`DSO2D15`, serial `TEST00000000001`; no real scope's data):

* `dsomod eeprom-write` with an identical image wrote nothing.
* An image with a different serial number was refused.
* An image with 2 changed bytes: `--check` reported 2; the write wrote and verified
  them; the chip then equalled the file; writing the original back worked.
* The emulated EEPROM does not model the chip's busy time during a write, so the retry
  path is not tested.

The restore runs (plan, apply, refusals, undo, a kernel round trip) are listed in
[IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md#test-results-040-additions).

`rootfs`, `dtb` and the dry run (2026-12-09, emulator instance with the stock firmware,
dsomod uninstalled, a full backup on the stick):

* **Host test** `tests/restore/rfs_test.py`: `dsomod rootfs` built for the PC, on a small
  made-up root (ustar, GNU and pax archives): differing, missing, link, mode and owner
  changes; extras kept and removed (`etc/dsomod` kept); a cut-off archive, a damaged
  header, `..` in a name and the removal of system files refused. All pass.
* **Through the package** (Utility → Update, `RESTORE=rootfs dtb`), after changing
  `/etc/profile`, the mode of `/etc/hosts` and the `/usr/bin/unzip` link, adding two extra
  files and flashing a device tree with another model name: the plan listed each change;
  the run made the `_prerestore` copy, wrote 2 files and the link, fixed the mode, left
  the extras (`ROOTFS_EXTRA=keep`), wrote the device tree and read it back, and restarted. After the restart the files were the backup's,
  `/proc/device-tree/model` was the original, `dsomod part compare dtb` found the
  partition equal to the backup's dump, and `dsomod_restore.txt` was renamed `.done`.
* **`ROOTFS_EXTRA=remove`** with `/etc/issue` deleted and a file added to `/etc/dsomod`:
  `/etc/issue` came back, both extras were removed, the `/etc/dsomod` file stayed.
* **Refused, nothing written** (each with `DRYRUN=yes`, so a check that passed wrongly
  would have shown as a dry run): phoenix running (apply outside the package); dsomod
  installed (`rootfs`); a damaged `info/proc_mtd.txt` (checksum); a different flash layout
  with a matching checksum (`dtb`); a damaged `mtd2_dtb.bin` (checksum); another model in
  the backup's `system.inf` (`rootfs`); `RESTORE=boot` (FEL); a bad block in the first
  erase block of the device tree partition (`dtb`) and in the first 3 MiB of the kernel
  partition (`kernel`). A bad block in the device tree partition after the area U-Boot
  reads was accepted. `dsomod dtb check` refused a device tree for another board.
  `tests/restore/refusals_emu.sh` runs these cases. It marks bad blocks with
  `tests/restore/mtd_markbad.c` (emulator only). Linux erases a block before it marks
  it bad, and the emulator keeps that erase: copy the instance's `nand.bin` before the
  test and put it back after.
* Found by these runs and fixed: a bad block where U-Boot reads was refused only when the
  partition was written, after the items before it had been restored. The check now
  refuses it first (`bad blocks where U-Boot reads:` in `dsomod dtb info` and `dsomod
  kernel info`).

* **The kept device tree and the file switch** (2026-12-09, emulator, dsomod 0.9.0):
  `dsomod dtb flash` with a tree of another model name kept the present one at 1 MiB,
  byte for byte the tree the scope had started with; a second write in the same start
  left that copy alone; with the first page of the tree zeroed, as after a cut, `dtb
  info` showed the tree invalid and the copy valid, and `flash` wrote the tree back
  from there. A dump with something else at 1 MiB was refused. The restore package
  with `RESTORE=settings calibration`, after a calibration file and a `/data` file
  were changed: 2 files written through the switch, 8 already the same, both files the
  backup's again. A restore held after the first of those renames and killed left the
  switch pending, one file new and one old; the next restore run finished the switch
  first, then found nothing left to write.

* **The USB stick pulled** (2026-12-09, emulator, `tests/safety/safety.py usbpull`):
  with `RESTORE=settings calibration` the stick was pulled as soon as the restore
  unpacked. It said "none of the files of settings calibration was changed" and FAILED;
  every file was as before and no switch was left pending. Before this was fixed, the
  restore read the unreadable backup as one without calibration files, skipped them and
  reported success.

Not tested: a write that fails part way (the emulated flash does not fail), a real power
cut during a restore (the switch's own power-cut test is in
[RECOVERY.md](RECOVERY.md#the-main-packages-file-switch)), the UART boot command.
None of this was tested on a real scope yet.
