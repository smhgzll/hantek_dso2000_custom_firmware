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
# Items (always done in this order):
#   settings     /data (saved setups, references, masks, waveforms) and
#                /cache/anolis.conf. Files saved after the backup are kept.
#   identity     /cache/system.inf (model, serial number, PCB) and
#                board.data: what a FEL recovery resets. Only from a backup
#                of this scope.
#   calibration  /cache/cali.dat, gnd.dat, dds_calbration.dat. Only from a
#                backup of this scope.
#   eeprom       the EEPROM (model, serial number, calibration). Only this
#                scope's own image: dsomod eeprom-write compares the serial.
#   app          /dso (phoenix and its files). Not while dsomod is installed.
#   kernel       the kernel partition, with dsomod kernel flash (checks the
#                image, writes, reads back, puts the old one back on failure)
# Never: the boot loader, the device tree, the root file system (FEL only).
#
# "This scope": the backup's serial number equals the scope's, either the one
# in system.inf or the one in the EEPROM. The EEPROM is a separate chip that a
# FEL recovery of the NAND does not write, so it still identifies the scope
# when system.inf was reset. Both copies must pass their MD5SUMS check.
#
# Exit: 0 ok, 1 refused or nothing to do (nothing written), 2 a write failed,
#       3 the kernel write failed and the old kernel is not back (FEL),
#       10 plan: dsomod_restore.txt lists items that can be applied

MODE="${1:-plan}"
ROOT="${2:-/mnt/udisk}"
# the package's own dsomod first: an installed one may be older and lack
# the commands used here
DSOMOD="$(dirname "$0")/dsomod"
[ -x "$DSOMOD" ] || DSOMOD=/usr/bin/dsomod
CFG="$ROOT/dsomod_restore.txt"
OUT=/tmp/dsomod_restore.out
READY=/tmp/dsomod_restore.ready
LIST=/tmp/dsomod_restore.list
ITEMS="settings identity calibration eeprom app kernel"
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
# Items, separated by spaces: settings identity calibration eeprom app kernel
# dsomod_restore_plan.txt says what each one would change.
RESTORE=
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

kernel_file() { for f in mtd3_kernel.bin kernel.uImage; do [ -f "$B/$f" ] && { echo "$f"; return; }; done; }
crc_of() { echo "$1" | sed -n 's/.*crc \([0-9a-f]*\).*/\1/p' | head -1; }
check_kernel() {
  kf=$(kernel_file)
  [ -n "$kf" ] || { say "    no kernel image in the backup"; return 1; }
  md5_ok "$kf" || return 1
  r=$("$DSOMOD" kernel check "$B/$kf" 2>&1) || { say "    refused: $(echo "$r" | tail -1)"; return 1; }
  c=$("$DSOMOD" kernel info 2>&1 | grep 'current image')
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
    case " $ITEMS " in *" $w "*) ;; *) say "ERROR: unknown item '$w' in RESTORE= (items: $ITEMS)"; finish 1 ;; esac
  done
  for it in $ITEMS; do case " $WANT " in *" $it "*) CHECK="$CHECK $it" ;; esac; done
fi
OKS=""; BAD=""
for it in $CHECK; do
  say "[$it]"
  if [ -f "$B/MD5SUMS" ] && check_$it; then OKS="$OKS $it"; else BAD="$BAD $it"; fi
done

if [ "$MODE" = plan ]; then
  say ""
  say "Can be restored:${OKS:- nothing}"
  say "Never restored here: boot loader, device tree, root file system (FEL, docs/kernel.md)"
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
FREE=$(df -k "$ROOT" | awk 'NR==2 {print $4}')
[ "${FREE:-0}" -ge 65536 ] || { say "REFUSED: the stick needs 64 MB free for the safety copy"; finish 1; }

PRE="$ROOT/dsomod_backup/${LIVE:-${LIVE_EE:-unknown}}_$(date +%Y%m%d_%H%M%S)_prerestore"
say "Safety copy -> dsomod_backup/${PRE##*/}"
mkdir -p "$PRE/info" && cp /cache/system.inf "$PRE/info/cache_system.inf" \
  && tar -czf "$PRE/fs_cache.tar.gz" -C / cache \
  || { say "REFUSED: cannot write the safety copy. Nothing was written."; finish 1; }
for it in $OKS; do
  case $it in
    settings) tar -czf "$PRE/fs_data.tar.gz" -C / data ;;
    eeprom)   "$DSOMOD" eeprom-dump "$PRE/eeprom.bin" 2>/dev/null && [ "$(wc -c < "$PRE/eeprom.bin")" -eq 256 ] ;;
    app)      tar -czf "$PRE/fs_dso.tar.gz" --exclude=dso/var -C / dso ;;
    kernel)   "$DSOMOD" kernel backup "$PRE/kernel.uImage" > /dev/null ;;
    *)        true ;;
  esac || { say "REFUSED: the safety copy of $it failed. Nothing was written."; finish 1; }
done
( cd "$PRE" && md5sum $(ls *.tar.gz *.bin *.uImage 2>/dev/null) info/cache_system.inf > MD5SUMS )
sync
say "  done"

RC=0
klog "restoring$OKS from $BK"
for it in $OKS; do
  say "[$it] restoring"
  case $it in
    settings)
      tar -xzf "$B/fs_data.tar.gz" -C / || RC=2
      if has_member "$B/fs_cache.tar.gz" cache/anolis.conf; then
        tar -xzf "$B/fs_cache.tar.gz" -C / cache/anolis.conf || RC=2
      fi ;;
    identity)
      for f in $IDENT; do
        has_member "$B/fs_cache.tar.gz" "cache/$f" || continue
        tar -xzf "$B/fs_cache.tar.gz" -C / "cache/$f" || RC=2
      done ;;
    calibration)
      for f in $CAL; do
        has_member "$B/fs_cache.tar.gz" "cache/$f" || continue
        tar -xzf "$B/fs_cache.tar.gz" -C / "cache/$f" || RC=2
      done ;;
    eeprom)
      r=$("$DSOMOD" eeprom-write "$B/eeprom.bin" 2>&1) || RC=2
      say "    $r" ;;
    app)
      tar -xzf "$B/fs_dso.tar.gz" --exclude=dso/var -C / || RC=2 ;;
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
  *) say "CRITICAL: the kernel partition may be damaged. Do not power off; run the stock kernel package." ;;
esac
klog "restore finished, code $RC"
finish $RC
