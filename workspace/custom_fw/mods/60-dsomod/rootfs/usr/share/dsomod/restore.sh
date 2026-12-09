#!/bin/sh
# dsomod guided restore from a backup on the USB stick (docs/RESTORE.md).
# The backup comes from backup.sh (dsomod menu, or the backup package).
#
# Usage: restore.sh plan|apply|auto [usb_root]
#   plan   changes nothing: checks the backup, compares it with the scope and
#          says what each item would change. Writes dsomod_restore_plan.txt
#          and, when it is missing, dsomod_restore.txt to fill in on a PC.
#   apply  restores the items dsomod_restore.txt lists (RESTORE=), after
#          saving the scope's present state of them to
#          dsomod_backup/<serial>_<date>_prerestore/. Every check must pass
#          first: one refused item and nothing is written.
#   auto   apply when dsomod_restore.txt lists items, else plan (the package)
#
# Items (always done in this order: files first; then the EEPROM; then the two
# partitions U-Boot reads, the kernel last. A partition is written only when
# every item before it worked). The files of settings, identity, calibration
# and app are unpacked beside the scope's files first and then all renamed at
# once with dsomod-switch: a power cut leaves either the old or the new files,
# never half-written ones, and the next start (S03dsomod-switch.sh) or the next
# restore run finishes a switch the cut interrupted (docs/RECOVERY.md B17):
#   settings     /data (saved setups, references, masks, waveforms) and
#                /cache/anolis.conf. Files saved after the backup are kept.
#   identity     /cache/system.inf (model, serial number, PCB) and
#                board.data: what a FEL recovery resets. Only from a backup
#                of this scope.
#   calibration  /cache/cali.dat, gnd.dat, dds_calbration.dat. Only from a
#                backup of this scope.
#   app          /dso (phoenix and its files). Not while dsomod is installed.
#   rootfs       the root file system's files from fs_rootfs.tar.gz, with
#                dsomod rootfs (each file written beside its target and
#                renamed over it: old or new, never half). Only from a
#                backup of this scope with the same flash layout; not while
#                dsomod is installed. ROOTFS_EXTRA=remove also deletes files
#                the backup does not have.
#   eeprom       the EEPROM (model, serial number, calibration). Only this
#                scope's own image: dsomod eeprom-write compares the serial.
#   dtb          the device tree partition from mtd2_dtb.bin, with dsomod dtb
#                flash (checks the tree and the board, writes, reads back,
#                puts the old one back on failure)
#   kernel       the kernel partition, with dsomod kernel flash (checks the
#                image, writes, reads back, puts the old one back on failure)
# Never: the boot loader (mtd0 "boot"). The plan compares it with the backup;
# writing it needs FEL (docs/RESTORE.md, "The boot loader").
#
# DRYRUN=yes in dsomod_restore.txt: apply runs every check and says what it
# would write, then stops: no safety copy, nothing written.
#
# "This scope": the backup's serial number equals the scope's, either the one
# in system.inf or the one in the EEPROM. The EEPROM is a separate chip that a
# FEL recovery of the NAND does not write, so it still identifies the scope
# when system.inf was reset. Both copies must pass their MD5SUMS check.
#
# Exit: 0 ok, 1 refused or nothing to do (nothing written), 2 a write failed,
#       3 a kernel or device tree write failed and the old one is not back (FEL),
#       10 plan: dsomod_restore.txt lists items that can be applied,
#       11 dry run: every check passed, nothing written

MODE="${1:-plan}"
ROOT="${2:-/mnt/udisk}"
# the package's own dsomod first: an installed one may be older and lack
# the commands used here
DSOMOD="$(dirname "$0")/dsomod"
[ -x "$DSOMOD" ] || DSOMOD=/usr/bin/dsomod
# the file switch: the package's own first (a stock scope has none)
SW="$(dirname "$0")/dsomod-switch"
[ -f "$SW" ] || SW=/usr/sbin/dsomod-switch
STG=/dso/var/run/restore-stage    # same file system as /cache, /data and /dso
CFG="$ROOT/dsomod_restore.txt"
OUT=/tmp/dsomod_restore.out
READY=/tmp/dsomod_restore.ready
LIST=/tmp/dsomod_restore.list
ITEMS="settings identity calibration app rootfs eeprom dtb kernel"
ROOTDIRS="bin sbin lib usr etc opt root www boot liexec"   # what backup.sh puts in fs_rootfs.tar.gz
RFLIST=/tmp/dsomod_restore.rootfs
IDENT="system.inf board.data"
CAL="cali.dat gnd.dat dds_calbration.dat"
EETMP=/tmp/dsomod_restore.ee

say() { echo "$*"; echo "$*" >> "$OUT"; }
klog() { echo "dsomod-restore: $*" > /dev/kmsg 2>/dev/null; }
finish() {                                   # exit code; the log goes to the stick
  if [ "$MODE" = apply ]; then cp "$OUT" "$ROOT/dsomod_restore.log"
  else cp "$OUT" "$ROOT/dsomod_restore_plan.txt"; fi
  sync
  exit "$1"
}
serial_of() { sed -nr 's/.*Serial=([^ \r]*).*/\1/p' "$1" 2>/dev/null | head -1; }
ee_serial() {     # serial number in an EEPROM image (bytes 8-23), if it looks like one
  s=$(dd if="$1" bs=1 skip=8 count=16 2>/dev/null | tr -d '\000\377')
  echo "$s" | grep -Eq '^[A-Za-z0-9._-]{4,16}$' && echo "$s"
}
cfg() { [ -f "$CFG" ] && sed -n "s/^[ 	]*$1[ 	]*=[ 	]*//p" "$CFG" | tr -d '\r' | tail -1; }
md5_of() { md5sum "$1" 2>/dev/null | cut -d' ' -f1; }
member_md5() { tar -xzOf "$1" "$2" 2>/dev/null | md5sum | cut -d' ' -f1; }
has_member() { tar -tzf "$1" 2>/dev/null | grep -qx "$2"; }

case "$MODE" in plan|apply|auto) ;; *) echo "usage: restore.sh plan|apply|auto [usb_root]"; exit 1 ;; esac
# one package or recovery command at a time (docs/RECOVERY.md B15); run by
# the restore package or the dsomod menu. A dsomod without the lock goes on.
if "$DSOMOD" lock status >/dev/null 2>&1; then
  "$DSOMOD" lock take "restore.sh" $$ || exit 1
  trap '"$DSOMOD" lock drop $$ 2>/dev/null' EXIT
fi
: > "$OUT"; rm -f "$READY"
mount | grep -q " $ROOT " || { echo "ERROR: no USB stick at $ROOT"; exit 1; }

WANT=""
for w in $(cfg RESTORE | tr ',' ' '); do WANT="$WANT $w"; done
if [ "$MODE" = auto ]; then
  if [ -n "$WANT" ]; then MODE=apply; else MODE=plan; fi
fi

template() {                                 # dsomod_restore.txt to fill in
  cat > "$CFG" <<EOF
# dsomod restore: what to put back from a backup (docs/RESTORE.md).
# Fill in RESTORE= on a PC, then install dso3kb_dsomod_restore.upk again
# (or: dsomod menu -> Tools -> Restore from USB backup).
# Before anything is written, the scope's present state of those items is
# saved to dsomod_backup/<serial>_<date>_prerestore/ (choose that folder in
# BACKUP= to undo the restore).
#
# Backup folder under dsomod_backup/. Empty: the only backup of this scope.
BACKUP=$1
#
# Items, separated by spaces:
#   settings identity calibration app rootfs eeprom dtb kernel
# dsomod_restore_plan.txt says what each one would change.
RESTORE=
#
# rootfs: files on the scope that the backup does not have stay (keep), or
# are deleted (remove). dsomod_restore_plan.txt lists them.
ROOTFS_EXTRA=keep
#
# yes: check everything and say what would be written, but write nothing
DRYRUN=
EOF
  sync
  say "Wrote dsomod_restore.txt: fill in RESTORE= on a PC."
}

say "dsomod restore: $MODE"
LIVE=$(serial_of /cache/system.inf)
rm -f "$EETMP"
LIVE_EE=""
"$DSOMOD" eeprom-dump "$EETMP" >/dev/null 2>&1 && LIVE_EE=$(ee_serial "$EETMP")
[ -n "$LIVE" ] || say "NOTE: /cache/system.inf has no serial number"
[ -n "$LIVE_EE" ] || say "NOTE: the EEPROM has no readable serial number"
[ -n "$LIVE$LIVE_EE" ] || say "WARNING: this scope's serial number is unknown: calibration, identity and EEPROM cannot be restored"
of_this_scope() {  # $1 backup folder: 0 when one of its serial numbers is this scope's
  [ -n "$LIVE" ] && [ "$(serial_of "$1/info/cache_system.inf")" = "$LIVE" ] && return 0
  [ -n "$LIVE_EE" ] && [ -f "$1/eeprom.bin" ] && [ "$(ee_serial "$1/eeprom.bin")" = "$LIVE_EE" ] && return 0
  return 1
}

# ------------------------------------------------------------ which backup
BK="$(cfg BACKUP)"
if [ -z "$BK" ]; then
  n=0; : > "$LIST"
  for d in "$ROOT"/dsomod_backup/*_full "$ROOT"/dsomod_backup/*_prerestore "$ROOT"/dsomod_backup/*_gencal; do
    [ -d "$d" ] || continue
    if of_this_scope "$d"; then
      n=$((n + 1)); BK="${d##*/}"; mark="this scope"
    else mark="another scope, or unknown"; fi
    echo "  ${d##*/} ($mark)" >> "$LIST"
  done
  if [ "$n" -ne 1 ]; then
    say "Backups on the stick:"
    while read -r l; do say "$l"; done < "$LIST"
    [ -s "$LIST" ] || say "  none (dsomod_backup/*_full)"
    if [ "$n" -eq 0 ]; then say "No backup of this scope was found."
    else say "$n backups of this scope: choose one with BACKUP= in dsomod_restore.txt."; fi
    [ -f "$CFG" ] || template ""
    finish 1
  fi
fi
B="$ROOT/dsomod_backup/$BK"
[ -d "$B" ] || { say "ERROR: no folder dsomod_backup/$BK on the stick"; finish 1; }
say "Backup: dsomod_backup/$BK"

md5_ok() {        # files of the backup: each must be in MD5SUMS and match it
  for f; do
    want=$(awk -v f="$f" '$2 == f { print $1; exit }' "$B/MD5SUMS" 2>/dev/null)
    [ -n "$want" ] || { say "    $f: not in MD5SUMS, cannot be checked"; return 1; }
    [ "$(md5_of "$B/$f")" = "$want" ] || { say "    $f: checksum wrong, the copy is damaged"; return 1; }
  done
  return 0
}

SAME=0
if [ -f "$B/MD5SUMS" ]; then
  if [ -n "$LIVE" ] && [ "$(serial_of "$B/info/cache_system.inf")" = "$LIVE" ] && md5_ok info/cache_system.inf; then
    SAME=1; say "  made on this scope (same serial number in system.inf)"
  elif [ -n "$LIVE_EE" ] && [ -f "$B/eeprom.bin" ] && [ "$(ee_serial "$B/eeprom.bin")" = "$LIVE_EE" ] && md5_ok eeprom.bin; then
    SAME=1; say "  made on this scope (same serial number in the EEPROM)"
  else
    say "  NOT made on this scope (or its serial number is unknown): identity, calibration and EEPROM stay"
  fi
else
  say "  no MD5SUMS: the copy cannot be checked, nothing is taken from it"
fi

if [ "$MODE" = plan ]; then
  say "[flash] this scope's partitions"
  "$DSOMOD" part info 2>&1 | while read -r l; do say "    $l"; done
  if [ -f "$B/info/proc_mtd.txt" ]; then
    if cmp -s "$B/info/proc_mtd.txt" /proc/mtd; then say "    the backup's flash layout: the same"
    else say "    the backup's flash layout: DIFFERENT (rootfs, dtb and boot are refused)"; fi
  fi
fi

# ------------------------------------------------------------ checks per item
check_settings() {
  [ -f "$B/fs_data.tar.gz" ] || { say "    no fs_data.tar.gz in the backup"; return 1; }
  md5_ok fs_data.tar.gz || return 1
  tar -tzf "$B/fs_data.tar.gz" 2>/dev/null | grep -v '/$' > "$LIST"
  same=0; diff=0; new=0
  while read -r m; do
    if [ ! -f "/$m" ]; then new=$((new + 1))
    elif [ "$(member_md5 "$B/fs_data.tar.gz" "$m")" = "$(md5_of "/$m")" ]; then same=$((same + 1))
    else diff=$((diff + 1)); fi
  done < "$LIST"
  say "    /data: $diff file(s) differ, $new not on the scope, $same the same"
  if [ -f "$B/fs_cache.tar.gz" ] && has_member "$B/fs_cache.tar.gz" cache/anolis.conf; then
    md5_ok fs_cache.tar.gz || return 1
    if [ "$(member_md5 "$B/fs_cache.tar.gz" cache/anolis.conf)" = "$(md5_of /cache/anolis.conf)" ]; then
      say "    /cache/anolis.conf: the same"
    else say "    /cache/anolis.conf: differs"; fi
  fi
  return 0
}

model_of() { sed -nr 's/.*Model=([^ \r]*).*/\1/p' 2>/dev/null | head -1; }
check_identity() {
  [ "$SAME" = 1 ] || { say "    refused: the backup is not from this scope"; return 1; }
  [ -f "$B/fs_cache.tar.gz" ] || { say "    no fs_cache.tar.gz in the backup"; return 1; }
  md5_ok fs_cache.tar.gz || return 1
  has_member "$B/fs_cache.tar.gz" cache/system.inf || { say "    the backup has no cache/system.inf"; return 1; }
  for f in $IDENT; do
    has_member "$B/fs_cache.tar.gz" "cache/$f" || { say "    cache/$f: not in the backup"; continue; }
    if [ "$(member_md5 "$B/fs_cache.tar.gz" "cache/$f")" = "$(md5_of "/cache/$f")" ]; then
      say "    /cache/$f: the same"
    else say "    /cache/$f: differs"; fi
  done
  bm=$(tar -xzOf "$B/fs_cache.tar.gz" cache/system.inf 2>/dev/null | model_of)
  lm=$(model_of < /cache/system.inf)
  [ "$bm" = "$lm" ] || say "    model: ${bm:-none} in the backup, ${lm:-none} now"
  return 0
}

check_calibration() {
  [ "$SAME" = 1 ] || { say "    refused: the backup is not from this scope"; return 1; }
  [ -f "$B/fs_cache.tar.gz" ] || { say "    no fs_cache.tar.gz in the backup"; return 1; }
  md5_ok fs_cache.tar.gz || return 1
  n=0
  for f in $CAL; do
    has_member "$B/fs_cache.tar.gz" "cache/$f" || { say "    cache/$f: not in the backup"; continue; }
    n=$((n + 1))
    if [ "$(member_md5 "$B/fs_cache.tar.gz" "cache/$f")" = "$(md5_of "/cache/$f")" ]; then
      say "    /cache/$f: the same"
    else say "    /cache/$f: differs"; fi
  done
  [ "$n" -gt 0 ] || { say "    the backup has no calibration files"; return 1; }
  return 0
}

check_eeprom() {
  [ "$SAME" = 1 ] || { say "    refused: the backup is not from this scope"; return 1; }
  [ -f "$B/eeprom.bin" ] || { say "    no eeprom.bin in the backup"; return 1; }
  md5_ok eeprom.bin || return 1
  r=$("$DSOMOD" eeprom-write "$B/eeprom.bin" --check 2>&1); rc=$?
  say "    $r"
  return $rc
}

check_app() {
  if [ -f /etc/dsomod/installed ]; then
    say "    refused while dsomod is installed: install dso3kb_dsomod_uninstall.upk first"
    return 1
  fi
  [ -f "$B/fs_dso.tar.gz" ] || { say "    no fs_dso.tar.gz in the backup"; return 1; }
  md5_ok fs_dso.tar.gz || return 1
  has_member "$B/fs_dso.tar.gz" dso/app/phoenix || { say "    the backup has no dso/app/phoenix"; return 1; }
  if [ "$(member_md5 "$B/fs_dso.tar.gz" dso/app/phoenix)" = "$(md5_of /dso/app/phoenix)" ]; then
    say "    phoenix: the same as on the scope"
  else say "    phoenix: differs from the scope's"; fi
  return 0
}

# the flash layout: the backup's copy of /proc/mtd must equal this scope's
layout_ok() {     # $1 = 1: a backup without the copy is refused
  if [ ! -f "$B/info/proc_mtd.txt" ]; then
    [ "$1" = 1 ] && { say "    the backup has no info/proc_mtd.txt: the flash layout cannot be checked"; return 1; }
    return 0
  fi
  md5_ok info/proc_mtd.txt || return 1
  cmp -s "$B/info/proc_mtd.txt" /proc/mtd && return 0
  say "    refused: the backup's flash layout (info/proc_mtd.txt) is not this scope's"
  return 1
}
part_size() { awk -v n="\"$1\"" '$4 == n { print $2 }' /proc/mtd; }
size_ok() {       # $1 backup file, $2 partition: a dump of the whole partition
  ps=$(part_size "$2"); fs=$(wc -c < "$B/$1")
  [ -n "$ps" ] && [ "$fs" -eq "$((0x$ps))" ] && return 0
  say "    refused: $1 is $fs bytes, the $2 partition ${ps:+$((0x$ps)) bytes}"
  return 1
}
model_ok() {      # the backup's model is this scope's (both from system.inf)
  bm=$(model_of < "$B/info/cache_system.inf" 2>/dev/null); lm=$(model_of < /cache/system.inf 2>/dev/null)
  [ -z "$bm" ] || [ -z "$lm" ] || [ "$bm" = "$lm" ] && return 0
  say "    refused: the backup is of a $bm, this scope is a $lm"
  return 1
}
check_rootfs() {
  [ "$SAME" = 1 ] || { say "    refused: the backup is not from this scope"; return 1; }
  if [ -f /etc/dsomod/installed ]; then
    say "    refused while dsomod is installed: install dso3kb_dsomod_uninstall.upk first"
    return 1
  fi
  layout_ok 1 || return 1
  model_ok || return 1
  [ -f "$B/fs_rootfs.tar.gz" ] || { say "    no fs_rootfs.tar.gz in the backup"; return 1; }
  md5_ok fs_rootfs.tar.gz || return 1
  x=""; [ "$(cfg ROOTFS_EXTRA)" = remove ] && x=" (ROOTFS_EXTRA=remove: deleted)"
  gunzip -c "$B/fs_rootfs.tar.gz" | "$DSOMOD" rootfs check --extras --list "$RFLIST" > /tmp/dsomod_restore.rfs 2>&1
  r=$?
  while read -r l; do say "    $l"; done < /tmp/dsomod_restore.rfs
  [ "$r" = 0 ] || { say "    refused: the archive cannot be used"; return 1; }
  n=0
  while read -r k p; do
    case $k in differs|missing|link|hardlink|missing-dir|mode) ;; extra|extra-dir) p="$p (extra$x)" ;; *) continue ;; esac
    n=$((n + 1)); [ $n -le 40 ] && say "      $k $p"
  done < "$RFLIST"
  [ $n -gt 40 ] && say "      ... $((n - 40)) more"
  if tar -tzf "$B/fs_rootfs.tar.gz" 2>/dev/null | grep -qx 'etc/dsomod/installed'; then
    say "    note: the backup holds dsomod's files: restore app too, or install dsomod again afterwards"
  fi
  big=$(sed -n 's/^largest file to write: \([0-9]*\).*/\1/p' /tmp/dsomod_restore.rfs)
  free=$(df -k / | awk 'NR==2 {print $4}')
  if [ -n "$big" ] && [ "$((big / 1024 + 512))" -gt "${free:-0}" ]; then
    say "    refused: the root file system has ${free}KB free, the largest file needs $((big / 1024))KB"
    return 1
  fi
  return 0
}

check_dtb() {
  [ "$SAME" = 1 ] || { say "    refused: the backup is not from this scope"; return 1; }
  layout_ok 1 || return 1
  [ -f "$B/mtd2_dtb.bin" ] || { say "    no mtd2_dtb.bin in the backup"; return 1; }
  md5_ok mtd2_dtb.bin || return 1
  size_ok mtd2_dtb.bin dtb || return 1
  r=$("$DSOMOD" dtb check "$B/mtd2_dtb.bin" 2>&1) || { say "    refused: $(echo "$r" | tail -1 | sed 's/^REJECTED [^:]*: //')"; return 1; }
  say "    backup: $(echo "$r" | head -1 | sed 's/^[^:]*: //')"
  i=$("$DSOMOD" dtb info 2>&1)
  say "    scope:  $(echo "$i" | grep '^current' | sed 's/^current[^:]*: //')"
  bb=$(echo "$i" | sed -n 's/^bad blocks: \([0-9]*\).*/\1/p')
  [ "${bb:-0}" = 0 ] || say "    $(echo "$i" | grep '^bad blocks: ')"
  uboot_area_ok "$i" || return 1
  c=$("$DSOMOD" part compare dtb "$B/mtd2_dtb.bin" 2>&1); rc=$?
  case $rc in
    0) say "    the same as on the scope" ;;
    2) say "    differs from the scope's: $(echo "$c" | tail -1 | sed 's/^DIFFERS: //')" ;;
    *) say "    cannot compare: $(echo "$c" | tail -1)"; return 1 ;;
  esac
  return 0
}

# the boot loader is compared, never written (FEL only)
check_boot() {
  layout_ok 1 || return 1
  [ -f "$B/mtd0_boot.bin" ] || { say "    no mtd0_boot.bin in the backup"; return 1; }
  md5_ok mtd0_boot.bin || return 1
  size_ok mtd0_boot.bin boot || return 1
  c=$("$DSOMOD" part compare boot "$B/mtd0_boot.bin" 2>&1); rc=$?
  case $rc in
    0) say "    the same as on the scope: nothing to restore" ;;
    2) say "    differs from the scope's: $(echo "$c" | tail -1 | sed 's/^DIFFERS: //')" ;;
    *) say "    cannot compare: $(echo "$c" | tail -1)" ;;
  esac
  say "    not written from Linux: a scope that starts Linux has a working boot loader;"
  say "    one that does not start needs FEL (docs/RESTORE.md, \"The boot loader\")"
  return 1
}

# the flashers refuse a bad block where U-Boot reads; refuse it here already,
# so that nothing is written when the partition could not be written at the end
uboot_area_ok() { # $1 = the output of dsomod dtb|kernel info
  ub=$(echo "$1" | sed -n 's/^bad blocks where U-Boot reads: \([0-9]*\).*/\1/p')
  [ -n "$ub" ] || { say "    refused: dsomod did not say whether U-Boot's area has bad blocks"; return 1; }
  [ "$ub" = 0 ] && return 0
  say "    refused: $(echo "$1" | grep '^bad blocks where')"
  return 1
}
kernel_file() { for f in mtd3_kernel.bin kernel.uImage; do [ -f "$B/$f" ] && { echo "$f"; return; }; done; }
crc_of() { echo "$1" | sed -n 's/.*crc \([0-9a-f]*\).*/\1/p' | head -1; }
check_kernel() {
  layout_ok 0 || return 1
  kf=$(kernel_file)
  [ -n "$kf" ] || { say "    no kernel image in the backup"; return 1; }
  md5_ok "$kf" || return 1
  r=$("$DSOMOD" kernel check "$B/$kf" 2>&1) || { say "    refused: $(echo "$r" | tail -1)"; return 1; }
  i=$("$DSOMOD" kernel info 2>&1)
  uboot_area_ok "$i" || return 1
  c=$(echo "$i" | grep 'current image')
  say "    backup: $(echo "$r" | head -1 | sed 's/^[^:]*: //')"
  say "    scope:  ${c#*current image: }"
  if [ -n "$(crc_of "$r")" ] && [ "$(crc_of "$r")" = "$(crc_of "$c")" ]; then
    say "    the same kernel"
  else
    case "$r" in *"nano+"*) ;; *)
      case "$c" in *"nano+"*) say "    note: the backup has a stock kernel: WiFi and USB Ethernet stop working" ;; esac ;;
    esac
  fi
  return 0
}

# ------------------------------------------------------------ plan
CHECK="$ITEMS"
if [ "$MODE" = apply ]; then
  CHECK=""
  for w in $WANT; do
    case " $ITEMS " in *" $w "*) ;; *)
      if [ "$w" = boot ]; then
        say "REFUSED: the boot loader (boot) is never written from Linux; it needs FEL"
        say "(docs/RESTORE.md, \"The boot loader\"). Nothing was written."
      else say "ERROR: unknown item '$w' in RESTORE= (items: $ITEMS)"; fi
      finish 1 ;;
    esac
  done
  for it in $ITEMS; do case " $WANT " in *" $it "*) CHECK="$CHECK $it" ;; esac; done
fi
OKS=""; BAD=""
for it in $CHECK; do
  say "[$it]"
  if [ -f "$B/MD5SUMS" ] && check_$it; then OKS="$OKS $it"; else BAD="$BAD $it"; fi
done

if [ "$MODE" = plan ]; then
  say "[boot] (compared only)"
  [ -f "$B/MD5SUMS" ] && check_boot
  say ""
  say "Can be restored:${OKS:- nothing}"
  say "Never restored here: the boot loader (FEL, docs/RESTORE.md)"
  [ -f "$CFG" ] || template "$BK"
  if [ -n "$WANT" ]; then
    for w in $WANT; do
      case " $OKS " in *" $w "*) ;; *) say "dsomod_restore.txt asks for '$w', which cannot be restored"; finish 0 ;; esac
    done
    echo "$WANT" > "$READY"
    say "dsomod_restore.txt asks for:$WANT"
    finish 10
  fi
  say "Nothing was changed."
  finish 0
fi

# ------------------------------------------------------------ apply
[ -z "$BAD" ] || { say "REFUSED:$BAD. Nothing was written."; finish 1; }
[ -n "$OKS" ] || { say "Nothing to restore."; finish 1; }
if pidof phoenix >/dev/null; then
  say "REFUSED: phoenix is running. Use the restore package or the dsomod menu."
  finish 1
fi
NEED=65536
case " $OKS " in *" rootfs "*) NEED=196608 ;; esac
FREE=$(df -k "$ROOT" | awk 'NR==2 {print $4}')
[ "${FREE:-0}" -ge $NEED ] || { say "REFUSED: the stick needs $((NEED / 1024)) MB free for the safety copy"; finish 1; }
# the files are unpacked on the scope's flash before they are switched
FILES=""; UNP=0
HAVE_CACHE=0; [ -f "$B/fs_cache.tar.gz" ] && HAVE_CACHE=1
for it in $OKS; do
  case $it in
    settings)    FILES="$FILES $it"; UNP=$((UNP + $(gunzip -c "$B/fs_data.tar.gz" | wc -c) / 1024 + 64)) ;;
    identity|calibration) FILES="$FILES $it"; UNP=$((UNP + 256)) ;;
    app)         FILES="$FILES $it"; UNP=$((UNP + $(gunzip -c "$B/fs_dso.tar.gz" | wc -c) / 1024)) ;;
  esac
done
if [ -n "$FILES" ]; then
  [ -f "$SW" ] || { say "REFUSED: dsomod-switch is missing. Nothing was written."; finish 1; }
  UNP=$((UNP + 1024)); FREE=$(df -k /dso | awk 'NR==2 {print $4}')
  [ "${FREE:-0}" -ge $UNP ] || { say "REFUSED: unpacking the files needs ${UNP}KB on the scope, ${FREE}KB free. Nothing was written."; finish 1; }
fi
case "$(cfg DRYRUN)" in yes|YES|1)
  say ""
  say "DRY RUN (DRYRUN=yes in dsomod_restore.txt): every check passed."
  say "A run without DRYRUN would save the present state to dsomod_backup/, then restore,"
  say "in this order:$OKS"
  say "Nothing was written."
  finish 11 ;;
esac

PRE="$ROOT/dsomod_backup/${LIVE:-${LIVE_EE:-unknown}}_$(date +%Y%m%d_%H%M%S)_prerestore"
say "Safety copy -> dsomod_backup/${PRE##*/}"
mkdir -p "$PRE/info" && cp /cache/system.inf "$PRE/info/cache_system.inf" \
  && cp /proc/mtd "$PRE/info/proc_mtd.txt" \
  && tar -czf "$PRE/fs_cache.tar.gz" -C / cache \
  || { say "REFUSED: cannot write the safety copy. Nothing was written."; finish 1; }
for it in $OKS; do
  case $it in
    settings) tar -czf "$PRE/fs_data.tar.gz" -C / data ;;
    eeprom)   "$DSOMOD" eeprom-dump "$PRE/eeprom.bin" 2>/dev/null && [ "$(wc -c < "$PRE/eeprom.bin")" -eq 256 ] ;;
    app)      tar -czf "$PRE/fs_dso.tar.gz" --exclude=dso/var -C / dso ;;
    rootfs)   d=""; for x in $ROOTDIRS; do [ -e /$x ] && d="$d $x"; done
              tar -czf "$PRE/fs_rootfs.tar.gz" -C / $d ;;
    dtb)      "$DSOMOD" dtb backup "$PRE/mtd2_dtb.bin" > /dev/null ;;
    kernel)   "$DSOMOD" kernel backup "$PRE/kernel.uImage" > /dev/null ;;
    *)        true ;;
  esac || { say "REFUSED: the safety copy of $it failed. Nothing was written."; finish 1; }
done
( cd "$PRE" && md5sum $(ls *.tar.gz *.bin *.uImage 2>/dev/null) info/cache_system.inf info/proc_mtd.txt > MD5SUMS )
sync
say "  done"

RC=0
klog "restoring$OKS from $BK"
if [ -n "$FILES" ]; then
  # an earlier switch cut short first, then unpack, stage, switch
  sh "$SW" finish | while read -r l; do say "    $l"; done
  rm -rf "$STG"; mkdir -p "$STG"
  # what fs_cache.tar.gz holds, read once: a stick pulled now is an error, not
  # a member that is missing (which would skip the item and report it done)
  CM=""
  case " $FILES " in *" settings "*|*" identity "*|*" calibration "*)
    if [ "$HAVE_CACHE" = 1 ]; then
      CM=$(tar -tzf "$B/fs_cache.tar.gz" 2>/dev/null) || { say "    cannot read fs_cache.tar.gz"; RC=2; }
    fi ;;
  esac
  in_cache() { echo "$CM" | grep -qx "cache/$1"; }
  for it in $FILES; do
    [ "$RC" = 0 ] || break
    say "[$it] unpacking"
    case $it in
      settings)
        tar -xzf "$B/fs_data.tar.gz" -C "$STG" || RC=2
        if in_cache anolis.conf; then
          tar -xzf "$B/fs_cache.tar.gz" -C "$STG" cache/anolis.conf || RC=2
        fi ;;
      identity|calibration)
        l=$IDENT; [ $it = calibration ] && l=$CAL
        for f in $l; do
          in_cache "$f" || continue
          tar -xzf "$B/fs_cache.tar.gz" -C "$STG" "cache/$f" || RC=2
        done ;;
      app)
        tar -xzf "$B/fs_dso.tar.gz" --exclude=dso/var -C "$STG" || RC=2 ;;
    esac
  done
  if [ "$RC" = 0 ]; then
    (cd "$STG" && find . ! -type d) | while IFS= read -r f; do
      printf '%s\t%s\t%s\n' "$STG/${f#./}" "/${f#./}" own
    done > "$STG.list"
    o=$(sh "$SW" stage "$STG.list" 2>&1) || { say "    $(echo "$o" | tail -1)"; RC=2; }
  fi
  if [ "$RC" = 0 ]; then
    say "    $(echo "$o" | tail -1 | sed 's/staged \([0-9]*\) same \([0-9]*\)/\1 files to write, \2 the same already/')"
    sh "$SW" commit || RC=2
    [ "$RC" = 0 ] && say "[files] switched:$FILES"
  else
    sh "$SW" abort
    say "[files] FAILED: none of the files of$FILES was changed"
  fi
  rm -rf "$STG" "$STG.list"
  # a stock scope keeps no trace of the switch, unless one is pending
  [ -f /etc/dsomod/installed ] || [ -f /etc/dsomod/switch/journal ] || { rm -rf /etc/dsomod/switch; rmdir /etc/dsomod 2>/dev/null; }
  sync
fi
for it in $OKS; do
  case $it in settings|identity|calibration|app) continue ;; dtb|kernel)
    # a boot partition only after everything before it worked
    if [ "$RC" != 0 ]; then say "[$it] not written: an item before it failed"; continue; fi ;;
  esac
  say "[$it] restoring"
  case $it in
    eeprom)
      r=$("$DSOMOD" eeprom-write "$B/eeprom.bin" 2>&1) || RC=2
      say "    $r" ;;
    rootfs)
      x=""; [ "$(cfg ROOTFS_EXTRA)" = remove ] && x=--remove-extras
      { gunzip -c "$B/fs_rootfs.tar.gz" | "$DSOMOD" rootfs apply $x; echo $? > /tmp/dsomod_restore.rrc; } 2>&1 \
        | while read -r l; do say "    $l"; done
      [ "$(cat /tmp/dsomod_restore.rrc 2>/dev/null)" = 0 ] || RC=2 ;;
    dtb)
      { "$DSOMOD" dtb flash "$B/mtd2_dtb.bin"; echo $? > /tmp/dsomod_restore.krc; } 2>&1 \
        | while read -r l; do say "    $l"; done
      k=$(cat /tmp/dsomod_restore.krc 2>/dev/null)
      case "${k:-3}" in 0) ;; 1|2) RC=2 ;; *) RC=3 ;; esac ;;
    kernel)
      { "$DSOMOD" kernel flash "$B/$(kernel_file)"; echo $? > /tmp/dsomod_restore.krc; } 2>&1 \
        | while read -r l; do say "    $l"; done
      k=$(cat /tmp/dsomod_restore.krc 2>/dev/null)
      case "${k:-3}" in 0) ;; 1|2) RC=2 ;; *) RC=3 ;; esac ;;
  esac
  sync
done

mv -f "$CFG" "$CFG.done" 2>/dev/null
case $RC in
  0) say "DONE: restored$OKS. Restart the scope to use it."
     say "To undo: BACKUP=${PRE##*/} in dsomod_restore.txt." ;;
  2) say "FAILED: not everything was restored. The safety copy is dsomod_backup/${PRE##*/}." ;;
  *) say "CRITICAL: the kernel or device tree partition may be damaged. Do not power off."
     say "Run the restore again with BACKUP=${PRE##*/} (kernel: or the stock kernel package)." ;;
esac
klog "restore finished, code $RC"
finish $RC
