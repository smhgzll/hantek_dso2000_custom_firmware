#!/bin/sh
# pkgguard_test.sh - the package lock and the board check (docs/RECOVERY.md
# B14, B15): dsomod lock, dsomod preflight, and the lock in the commands that
# write the flash or the EEPROM.
#
#   sh pkgguard_test.sh [DSOMOD]          as root, in the emulator
#
# Writes nothing outside /tmp: every write command it starts is refused by the
# lock before it opens anything, or is given a file that does not exist. The
# board check is shown other boards by bind-mounting small files from /tmp over
# /proc/mtd, the device tree's compatible and /cache/system.inf for a moment;
# the real files are not changed and nothing of them is printed.
D=${1:-/usr/bin/dsomod}
T=/tmp/pgt.$$
mkdir -p $T
fail=0
ok()  { echo "ok   $*"; }
bad() { echo "FAIL $*"; fail=1; }
has() { echo "$2" | grep -q "$1"; }

[ "$($D lock status)" = free ] && ok "lock free at the start" || bad "lock not free: $($D lock status)"

# ---------------------------------------------------------------- a holder
sh -c "$D lock take holder \$\$ >/dev/null; sleep 30" &
H=$!
for i in 1 2 3 4 5 6 7 8 9 10; do $D lock status | grep -q '^taken' && break; sleep 1; done
s=$($D lock status)
has "taken: holder (pid $H)" "$s" && ok "taken by the holder" || bad "status: $s"

o=$($D lock take other $$); r=$?
[ $r = 1 ] && has "busy: holder (pid $H) is running" "$o" && ok "a second taker is refused" || bad "second taker: rc $r $o"
o=$($D kernel flash $T/none.uImage 2>&1); r=$?
[ $r = 1 ] && has "another package or recovery command" "$o" && ok "kernel flash refused" || bad "kernel flash: rc $r $o"
o=$($D dtb flash $T/none.dtb 2>&1); r=$?
[ $r = 1 ] && has "another package or recovery command" "$o" && ok "dtb flash refused" || bad "dtb flash: rc $r $o"
o=$($D eeprom-write $T/none.bin 2>&1); r=$?
[ $r = 1 ] && has "another package or recovery command" "$o" && ok "eeprom-write refused" || bad "eeprom-write: rc $r $o"
mkdir -p $T/root
o=$(printf '' | $D rootfs apply --root $T/root 2>&1); r=$?
[ $r = 1 ] && has "another package or recovery command" "$o" && ok "rootfs apply refused" || bad "rootfs apply: rc $r $o"
o=$($D gencal set 1 0 --check 2>&1)
has "another package" "$o" && bad "gencal --check (writes nothing) was locked" || ok "gencal --check is not locked"
$D lock drop $$; has "holder" "$($D lock status)" && ok "drop by another pid does nothing" || bad "drop by another pid removed the lock"

# the stale lock of an ended holder is taken over
kill -9 $H; wait $H 2>/dev/null
has "^stale: holder" "$($D lock status)" && ok "a killed holder leaves a stale lock" || bad "status after kill: $($D lock status)"
o=$($D lock take next $$); r=$?
[ $r = 0 ] && has "taken: next (pid $$)" "$($D lock status)" && ok "a stale lock is taken over" || bad "stale take: rc $r $o"
dmesg | tail -20 | grep -q "removed a stale lock of holder" && ok "the takeover is in the kernel log" || bad "no kernel log line"

# ---------------------------------------------------------------- commands run by the holder
o=$($D lock take again $$); r=$?
[ $r = 0 ] && has "lock held by next" "$o" && ok "the holder takes it again" || bad "retake: rc $r $o"
o=$(sh -c "$D lock take child \$\$" 2>&1); r=$?
[ $r = 0 ] && has "lock held by next" "$o" && ok "a child of the holder goes on" || bad "child: rc $r $o"
o=$(printf '' | $D rootfs apply --root $T/root 2>&1)
has "another package" "$o" && bad "rootfs apply under the holder was refused: $o" || ok "a write command under the holder goes on"
o=$($D kernel flash $T/none.uImage 2>&1)
has "another package" "$o" && bad "kernel flash under the holder was refused" || ok "kernel flash under the holder goes on (then: no such file)"
has "taken: next" "$($D lock status)" && ok "the commands leave the holder's lock" || bad "lock after commands: $($D lock status)"
$D lock drop $$ && [ "$($D lock status)" = free ] && ok "dropped by the holder" || bad "drop: $($D lock status)"

# a command that takes the lock itself drops it when it ends
printf '' | $D rootfs apply --root $T/root >/dev/null 2>&1
[ "$($D lock status)" = free ] && ok "a command's own lock ends with it" || bad "left: $($D lock status)"

# waiting: the holder ends after 3 s, the waiter (up to 10 s) gets it
sh -c "$D lock take short \$\$ >/dev/null; sleep 3" &
for i in 1 2 3 4 5; do $D lock status | grep -q '^taken' && break; sleep 1; done
o=$($D lock take waiter $$ --wait 10); r=$?
[ $r = 0 ] && has "waiting up to 10 s: short" "$o" && has "taken: waiter" "$($D lock status)" \
  && ok "a waiter gets the lock when the holder ends" || bad "waiter: rc $r $o"
$D lock drop $$
sh -c "$D lock take long \$\$ >/dev/null; sleep 20" &
L=$!
for i in 1 2 3 4 5; do $D lock status | grep -q '^taken' && break; sleep 1; done
o=$($D lock take waiter $$ --wait 2); r=$?
[ $r = 1 ] && has "busy: long" "$o" && ok "a waiter gives up after its time" || bad "waiter timeout: rc $r $o"
kill -9 $L; wait $L 2>/dev/null
$D lock take cleanup $$ >/dev/null; $D lock drop $$

# ---------------------------------------------------------------- the board check
o=$($D preflight); r=$?
[ $r = 0 ] && has "^board: suniv, DSO2000 flash layout, model DSO2" "$o" && ok "this board passes: $(echo "$o" | sed -n 's/.*\(model DSO2[A-Z0-9]*\).*/\1/p')" || bad "preflight: rc $r $o"
o=$($D preflight --room / 1 --room /tmp 1); r=$?
[ $r = 0 ] && [ "$(echo "$o" | grep -c '^room:')" = 2 ] && ok "room on two places" || bad "room: rc $r $o"
o=$($D preflight --room / 999999999); r=$?
[ $r = 1 ] && has "REFUSED: not enough room on /: 999999999 KB needed" "$o" && ok "too little room is refused" || bad "no room: rc $r $o"
o=$($D preflight --room $T/missing 1); r=$?
[ $r = 1 ] && has "REFUSED: $T/missing" "$o" && ok "a missing place is refused" || bad "missing: rc $r $o"

over() {   # FILE TARGET CMD...: run CMD with FILE bind-mounted over TARGET
  f=$1; t=$2; shift 2
  mount -o bind "$f" "$t" || { echo "cannot bind $t"; return 9; }
  "$@"; rr=$?
  umount "$t"
  return $rr
}
printf 'Model=DSO3D10\r\n' > $T/sysinf
o=$(over $T/sysinf /cache/system.inf $D preflight --model-optional); r=$?
[ $r = 1 ] && has "the model DSO3D10 is not a DSO2C10" "$o" && ok "another model is refused (also with --model-optional)" || bad "model: rc $r $o"
printf 'Other=1\r\n' > $T/sysinf
o=$(over $T/sysinf /cache/system.inf $D preflight); r=$?
[ $r = 1 ] && has "the model is unknown" "$o" && ok "no model is refused" || bad "no model: rc $r $o"
o=$(over $T/sysinf /cache/system.inf $D preflight --model-optional); r=$?
[ $r = 0 ] && has "model unknown (system.inf has none" "$o" && ok "no model passes with --model-optional" || bad "no model optional: rc $r $o"
sed 's/"dtb"/"misc"/' /proc/mtd > $T/mtd
o=$(over $T/mtd /proc/mtd $D preflight); r=$?
[ $r = 1 ] && has 'mtd2 is "misc"' "$o" && ok "another partition name is refused" || bad "mtd name: rc $r $o"
sed 's/^\(mtd3: \)00600000/\100400000/' /proc/mtd > $T/mtd
o=$(over $T/mtd /proc/mtd $D preflight); r=$?
[ $r = 1 ] && has 'mtd3 is "kernel" (4096 KiB)' "$o" && ok "another kernel partition size is refused" || bad "mtd size: rc $r $o"
grep -v '^mtd5' /proc/mtd > $T/mtd
o=$(over $T/mtd /proc/mtd $D preflight); r=$?
[ $r = 1 ] && has "5 flash partitions" "$o" && ok "a missing partition is refused" || bad "mtd count: rc $r $o"
printf 'hantek,other\0rockchip,rk3308\0' > $T/compat
o=$(over $T/compat /proc/device-tree/compatible $D preflight); r=$?
[ $r = 1 ] && has "not an Allwinner suniv" "$o" && ok "another SoC is refused" || bad "compatible: rc $r $o"
o=$($D preflight); r=$?
[ $r = 0 ] && ok "the real files are back" || bad "after the binds: rc $r"

rm -rf $T
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
