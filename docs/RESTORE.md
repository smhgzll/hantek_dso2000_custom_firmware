# Restore from a backup

dsomod's guided restore puts parts of a [full backup](../README.md#backups) back on the
scope. It works in two steps. The first run only checks and reports; you choose on a PC
what to restore; the second run restores exactly that. Before anything is written, the
scope's present state of those parts is saved to the stick, so a restore can be undone.

| | |
|---|---|
| Where | `dso3kb_dsomod_restore.upk` (works on a stock scope too); dsomod menu → Tools → **Restore from USB backup** |
| Package | separate package; the script is `mods/60-dsomod/rootfs/usr/share/dsomod/restore.sh` |
| Emulator | tested (2026-12-07), see [below](#tests) |
| Real scope | **not tested yet** |

## What can be restored

| Item | What it writes | Taken only when |
|---|---|---|
| `settings` | `/data` (saved setups, references, masks, waveforms) and `/cache/anolis.conf`. Files saved after the backup stay. | the backup's checksums are right |
| `identity` | `/cache/system.inf` (model, serial number, PCB, language) and `/cache/board.data`: what a FEL recovery resets | the backup was made on **this** scope |
| `calibration` | `/cache/cali.dat`, `/cache/gnd.dat`, `/cache/dds_calbration.dat` | the backup was made on **this** scope |
| `eeprom` | the 256-byte EEPROM: model, serial number, calibration | the backup was made on this scope, **and** the serial number inside the EEPROM image equals the chip's (checked again by `dsomod eeprom-write`). Only differing bytes are written; the whole chip is read back. |
| `app` | `/dso`: phoenix, its libraries and files (not `/dso/var`) | dsomod is not installed (install the uninstall package first) |
| `kernel` | the kernel partition, with the same flasher as the kernel packages: it checks the image (CRC, size, U-Boot's 3 MiB limit), refuses bad blocks in the area U-Boot reads, writes, reads back, and puts the old kernel back if the write fails | the image passes those checks |

Never restored by this tool: the boot loader, the device tree and the root file system.
They cannot be rewritten safely from the running system. Use FEL for them
([kernel.md](kernel.md#if-the-scope-does-not-boot)). The raw UBI images in a backup
(`mtd1_cache.bin`, `mtd4_rootfs.bin`, `mtd5_data.bin`) are never written back.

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

4. Run the package (or the menu item) again. Every listed item is checked first; if one
   is refused, nothing is written. Then:
   * the present state of those items goes to `dsomod_backup/<serial>_<date>_prerestore/`;
   * the items are restored, in the order settings, identity, calibration, eeprom, app,
     kernel;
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
| FAILED - not everything was restored | a write failed. The safety copy is on the stick. A failed kernel write puts the old kernel back. |
| CRITICAL - kernel partition may be damaged | the kernel write failed and the old kernel could not be written back. Do not power off; install the stock kernel package while the scope still runs. If it does not boot: FEL. |

`restore.sh` exit codes: 0 done, 1 refused or nothing to do (nothing written), 2 a write
failed, 3 the kernel partition may be damaged, 10 (plan) the listed items can be applied.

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
[IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md#test-results-040-additions). None of
this was tested on a real scope yet.
