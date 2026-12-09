#!/bin/sh
# dsomod full system backup -> USB drive
#
# Usage: backup.sh [full|logs] [dest_root]
#   full : raw MTD partitions + filesystem tarballs + EEPROM + system info
#   logs : system info / logs only (fast)
#
# Output: <dest_root>/dsomod_backup/<serial>_<date>/
# Every line printed is shown live in the dsomod menu, keep them short.
# Exit code 0 = success.
#
# NOTE on restoring (see README.md, "Backups"):
#  - mtd*_boot/dtb/kernel.bin are plain images, flashable with fastboot/FEL.
#  - cache/rootfs/data are UBI: their raw dumps are for forensics; restore those
#    from the fs_*.tar.gz tarballs (or platform-tools + restore UPK).
#  - eeprom.bin holds model/serial/calibration: KEEP IT SAFE.

MODE="${1:-full}"
ROOT="${2:-/mnt/udisk}"
DSOMOD=/usr/bin/dsomod
[ -x "$DSOMOD" ] || DSOMOD="$(dirname "$0")/dsomod"

say() { echo "$*"; echo "dsomod-backup: $*" >/dev/kmsg 2>/dev/null; }
fail() { say "ERROR: $*"; exit 1; }
ERRS=""                     # steps that failed: the backup is not complete
err() { say "    $*"; ERRS="$ERRS; $*"; }

mount | grep -q " $ROOT " || fail "USB drive not mounted at $ROOT"
# one package or recovery command at a time (docs/RECOVERY.md B15); run by
# the backup package or the dsomod menu. A dsomod without the lock goes on.
if "$DSOMOD" lock status >/dev/null 2>&1; then
  "$DSOMOD" lock take "backup.sh" $$ || fail "another package or recovery command is running"
  trap '"$DSOMOD" lock drop $$ 2>/dev/null' EXIT
fi

SERIAL="$(sed -nr 's/.*Serial=([^ \r]*).*/\1/p' /cache/system.inf 2>/dev/null | head -1)"
[ -n "$SERIAL" ] || SERIAL=unknown
STAMP="$(date +%Y%m%d_%H%M%S)"
DST="$ROOT/dsomod_backup/${SERIAL}_${STAMP}_${MODE}"
mkdir -p "$DST/info" || fail "cannot create $DST"
cd "$DST" || fail "cd"

# free space check (KB)
FREE=$(df -k "$ROOT" | awk 'NR==2{print $4}')
NEED=4096; [ "$MODE" = full ] && NEED=262144
[ "${FREE:-0}" -ge $NEED ] || fail "not enough space: ${FREE}KB free, need ${NEED}KB"

say "Backup ($MODE) -> ${DST#$ROOT/}"

# ---------------------------------------------------------------- info
say "[1] System info"
for f in cpuinfo meminfo mtd cmdline version partitions interrupts iomem modules mounts; do
  cat /proc/$f > info/proc_$f.txt 2>&1
done
dmesg            > info/dmesg.txt 2>&1
ps               > info/ps.txt 2>&1
mount            > info/mount.txt 2>&1
df -k            > info/df.txt 2>&1
lsmod            > info/lsmod.txt 2>&1
uname -a         > info/uname.txt 2>&1
ls -laR /dev     > info/dev.txt 2>&1
cat /etc/inittab > info/inittab.txt 2>&1
ls -la /etc/init.d > info/initd.txt 2>&1
for f in /cache/system.inf /dso/app/sys_inf.new /etc/dsomod/version /etc/dsomod/*.conf; do
  [ -f "$f" ] && cp "$f" "info/$(echo "${f#/}" | tr / _)"
done
md5sum /dso/app/phoenix /lib/firmware/*.bin > info/md5_core.txt 2>&1
for r in 0x01C20000 0x01C20020 0x01C20050 0x01C20054; do
  echo "$r $(devmem $r 32 2>/dev/null)"; done > info/ccu_regs.txt

if [ "$MODE" = logs ]; then
  md5sum info/* > MD5SUMS 2>/dev/null && sync && md5sum -c -s MD5SUMS 2>/dev/null \
    || fail "the files on the stick do not read back as written"
  say "Done."; exit 0
fi

# ---------------------------------------------------------------- eeprom
say "[2] EEPROM (i2c-0 @0x50)"
if "$DSOMOD" eeprom-dump eeprom.bin >/dev/null 2>info/eeprom.err; then
  say "    eeprom.bin OK"
else
  err "EEPROM read failed (see info/eeprom.err)"
fi

# ---------------------------------------------------------------- mtd raw
say "[3] Raw MTD partitions (slow)"
sync
grep '^mtd' /proc/mtd > /tmp/dsomod_backup.mtd
while read dev size erase name; do
  n="${dev%:}"; name="$(echo $name | tr -d '"')"
  say "    $n $name ($((0x$size / 1024))KB)"
  dd if=/dev/$n of="${n}_${name}.bin" bs=128k 2>>info/dd.log || err "$n: read or write error"
done < /tmp/dsomod_backup.mtd
rm -f /tmp/dsomod_backup.mtd
sync

# ---------------------------------------------------------------- tarballs
say "[4] Filesystems (tar.gz)"
tarit() { # name dirs...
  n=$1; shift
  say "    fs_$n.tar.gz"
  tar -czf "fs_$n.tar.gz" -C / "$@" 2>>info/tar.log || err "fs_$n.tar.gz: tar failed"
}
tarit cache  cache
tarit data   data
tarit dso    dso
ROOTDIRS=""
for d in bin sbin lib usr etc opt root www boot liexec; do [ -e /$d ] && ROOTDIRS="$ROOTDIRS $d"; done
tarit rootfs $ROOTDIRS
sync

# ---------------------------------------------------------------- checksums
say "[5] MD5SUMS, then everything read back"
md5sum *.bin *.tar.gz info/* > MD5SUMS 2>/dev/null || err "MD5SUMS could not be written"
sync
[ -s MD5SUMS ] && md5sum -c -s MD5SUMS 2>/dev/null || err "the files on the stick do not read back as written"
if [ -n "$ERRS" ]; then
  say "ERROR: the backup is NOT complete:${ERRS#;}"
  exit 1
fi
say "Done. $(du -sk . | cut -f1)KB written and checked."
exit 0
