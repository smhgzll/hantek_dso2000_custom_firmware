#!/bin/sh
# refusals_emu.sh - EMULATOR TEST ONLY: the restore's refusals (docs/RESTORE.md#tests).
# Each case runs with DRYRUN=yes, so a check that wrongly passes still writes
# nothing (exit 11 instead of 1). The backup files it edits are copied first and
# put back after each case.
#
# It marks bad blocks (mtd2 at 0 and 0x20000, mtd3 at 0x100000). The marks are
# gone when QEMU stops, but Linux ERASES each block before it marks it, and that
# erase stays in the instance's nand.bin: the device tree and part of the kernel
# are lost and the instance no longer boots. Before the test, with QEMU stopped,
# copy build/sunivN/nand.bin on the host; after it, stop QEMU and copy it back.
#
# Needs, in the emulator: /tmp/rt/dsomod, /tmp/rt/restore.sh and /tmp/rt/mtd_markbad
# (tests/restore/mtd_markbad.c), dsomod not installed, phoenix stopped, a full
# backup of this instance on the stick and a dsomod_restore.txt (or .done) made by
# the plan. Optional: /mnt/udisk/other_board_full.bin, a dtb partition dump of
# another board.
#   sh refusals_emu.sh emu
U=/mnt/udisk
[ -f /etc/dsomod_emu ] || [ -e /proc/device-tree/emulator ] || [ "$1" = emu ] || { echo "not the emulator"; exit 1; }
B=$(ls -d $U/dsomod_backup/*_full | head -1)
K=/tmp/bk; mkdir -p $K
cp "$B/MD5SUMS" "$B/info/proc_mtd.txt" "$B/info/cache_system.inf" "$B/mtd2_dtb.bin" $K/ || exit 1
T=$U/dsomod_restore.txt.done; [ -f "$T" ] || T=$U/dsomod_restore.txt
cp "$T" $K/template.txt || exit 1
put_back() { cp $K/MD5SUMS "$B/"; cp $K/proc_mtd.txt $K/cache_system.inf "$B/info/"; cp $K/mtd2_dtb.bin "$B/"; sync; }
remd5() {   # $1 = path in the backup: its MD5SUMS line follows the edit
  n=$(md5sum "$B/$1" | cut -d' ' -f1)
  awk -v f="$1" -v n="$n" '$2 == f { $1 = n } { print $1 "  " $2 }' $K/MD5SUMS > "$B/MD5SUMS"
}
run() {     # name, RESTORE=, wanted exit code
  sed -e "s/^RESTORE=.*/RESTORE=$2/" -e "s/^ROOTFS_EXTRA=.*/ROOTFS_EXTRA=keep/" -e "s/^DRYRUN=.*/DRYRUN=yes/" \
    $K/template.txt > $U/dsomod_restore.txt
  sh /tmp/rt/restore.sh apply $U > /tmp/rr.out 2>&1; rc=$?
  why=$(grep -iE "refused|checksum wrong|bad block|dry run|FEL" /tmp/rr.out | head -2 | sed 's/^ *//' | tr '\n' '|')
  if [ "$rc" = "$3" ]; then echo "PASS $1: rc=$rc $why"; else echo "FAIL $1: rc=$rc, wanted $3: $why"; fi
  put_back
}

run baseline "rootfs dtb" 11
mkdir -p /etc/dsomod; touch /etc/dsomod/installed
run dsomod-installed rootfs 1
rm -f /etc/dsomod/installed
echo "mtd9: 00100000 00020000 \"extra\"" >> "$B/info/proc_mtd.txt"
run layout-copy-damaged dtb 1
echo "mtd9: 00100000 00020000 \"extra\"" >> "$B/info/proc_mtd.txt"; remd5 info/proc_mtd.txt
run layout-differs dtb 1
printf 'X' | dd of="$B/mtd2_dtb.bin" bs=1 seek=100 conv=notrunc 2>/dev/null
run dtb-copy-damaged dtb 1
sed -i -r 's/Model=[^ \r]*/Model=XTEST1/' "$B/info/cache_system.inf"; remd5 info/cache_system.inf
run other-model rootfs 1
run boot boot 1
MTD_MARKBAD_EMULATOR=1 /tmp/rt/mtd_markbad /dev/mtd2 0x20000
run bad-block-outside-uboot-area dtb 11
MTD_MARKBAD_EMULATOR=1 /tmp/rt/mtd_markbad /dev/mtd2 0
run bad-block-in-uboot-area dtb 1
/tmp/rt/dsomod dtb flash $U/dsomod_backup/*_full/mtd2_dtb.bin > /tmp/rr.out 2>&1; rc=$?
echo "dtb flash with the bad block: rc=$rc $(grep -iE "refused|bad" /tmp/rr.out | head -1)"
if [ -f $U/other_board_full.bin ]; then
  /tmp/rt/dsomod dtb check $U/other_board_full.bin > /tmp/rr.out 2>&1; rc=$?
  echo "dtb check other board: rc=$rc $(grep -iE "rejected|compatible" /tmp/rr.out | head -1)"
fi
MTD_MARKBAD_EMULATOR=1 /tmp/rt/mtd_markbad /dev/mtd3 0x100000
run kernel-bad-block-in-uboot-area kernel 1
rm -f $U/dsomod_restore.txt
[ "$T" = $U/dsomod_restore.txt ] && cp $K/template.txt "$T"
sync
cmp -s $K/MD5SUMS "$B/MD5SUMS" && cmp -s $K/mtd2_dtb.bin "$B/mtd2_dtb.bin" && echo "backup files back"
echo "the marked blocks are erased: stop QEMU and put the copied nand.bin back"
