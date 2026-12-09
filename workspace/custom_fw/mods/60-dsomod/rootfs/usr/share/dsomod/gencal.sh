#!/bin/sh
# dsomod signal generator calibration, driven by dsomod_gencal.txt on the
# USB stick (docs/GENCAL.md). Used by dso3kb_dsomod_gencal.upk.
#
# Usage: gencal.sh [usb_root]
#   no dsomod_gencal.txt, or STEP= empty: shows the present values and writes
#     a dsomod_gencal.txt to fill in. Nothing changes.
#   STEP=reset      saves the present calibration, then A = 1, B = 0
#   STEP=calibrate  saves it, then A and B from REF, HI, LO (mV) measured
#                   after the reset step
#   STEP=set        saves it, then the given A and B (for example old values)
# The copy goes to dsomod_backup/<serial>_<date>_gencal/; the restore package
# puts it back (RESTORE=calibration eeprom, BACKUP=<that folder>).
#
# Exit: 0 ok, 1 refused or nothing to do (nothing written), 2 a write failed

ROOT="${1:-/mnt/udisk}"
# the package's own dsomod first: an installed one may be older and lack
# the commands used here
DSOMOD="$(dirname "$0")/dsomod"
[ -x "$DSOMOD" ] || DSOMOD=/usr/bin/dsomod
CFG="$ROOT/dsomod_gencal.txt"
OUT=/tmp/dsomod_gencal.out

say() { echo "$*"; echo "$*" >> "$OUT"; }
finish() { cp "$OUT" "$ROOT/dsomod_gencal.log"; sync; exit "$1"; }
cfg() { [ -f "$CFG" ] && sed -n "s/^[ 	]*$1[ 	]*=[ 	]*//p" "$CFG" | tr -d '\r' | tail -1; }
serial_of() { sed -nr 's/.*Serial=([^ \r]*).*/\1/p' "$1" 2>/dev/null | head -1; }
eebytes() { "$DSOMOD" eeprom-dump - 2>/dev/null | od -A n -t x1 -j 220 -N 20 | tr -s ' \n' ' '; }

template() {          # $1 = step to suggest
  cat > "$CFG" <<EOF
# dsomod signal generator calibration (docs/GENCAL.md)
#
# 1. STEP=reset: saves the present calibration to the stick, sets the
#    neutral values (A 1, B 0) and restarts the scope.
# 2. Let the scope warm up for 20 minutes. Run Utility -> Self Cal first if
#    the channels need it. Connect the generator output to CH1 (BNC cable,
#    probe setting x1, DC coupling). Generator: sine, 1 kHz, 1 Vpp (REF),
#    offset 0. Choose a V/div at which the sine fills most of the screen.
#    Read the positive peak (Vmax) and the negative peak (Vmin) in mV.
# 3. STEP=calibrate with REF, HI (= Vmax) and LO (= Vmin) in mV, for example
#    REF=1000 HI=513 LO=-532. Run the package again. It saves the present
#    calibration again, computes and writes A and B, and restarts the scope.
# 4. Measure again: Vmax and Vmin should now be close to +/- REF/2.
#
# STEP=set writes A and B directly (for example values noted before).
# To undo: the restore package with RESTORE=calibration eeprom and
# BACKUP=<the _gencal folder> in dsomod_restore.txt.
STEP=$1
REF=1000
HI=
LO=
A=
B=
EOF
  sync
}

# one package or recovery command at a time (docs/RECOVERY.md B15); run by
# the gencal package or the dsomod menu. A dsomod without the lock goes on.
if "$DSOMOD" lock status >/dev/null 2>&1; then
  "$DSOMOD" lock take "gencal.sh" $$ || exit 1
  trap '"$DSOMOD" lock drop $$ 2>/dev/null' EXIT
fi
: > "$OUT"
mount | grep -q " $ROOT " || { echo "ERROR: no USB stick at $ROOT"; exit 1; }
say "dsomod generator calibration"
"$DSOMOD" gencal show 2>&1 | while read -r l; do say "  $l"; done

STEP=$(cfg STEP)
if [ -z "$STEP" ]; then
  [ -f "$CFG" ] || { template ""; say "Wrote dsomod_gencal.txt: set STEP= on a PC (start with STEP=reset)."; }
  say "Nothing was changed."
  finish 1
fi

case "$STEP" in
  reset) ARGS="reset" ;;
  calibrate)
    REF=$(cfg REF); HI=$(cfg HI); LO=$(cfg LO)
    [ -n "$REF" ] && [ -n "$HI" ] && [ -n "$LO" ] || { say "REFUSED: STEP=calibrate needs REF, HI and LO (mV)"; finish 1; }
    "$DSOMOD" gencal show | grep -q '^reset values' \
      || { say "REFUSED: measure after STEP=reset (the present values are not A 1, B 0)"; finish 1; }
    r=$("$DSOMOD" gencal compute "$REF" "$HI" "$LO" 2>&1); rc=$?
    echo "$r" | while read -r l; do say "  $l"; done
    [ $rc = 0 ] || { say "REFUSED: nothing was written"; finish 1; }
    set -- $(echo "$r" | sed -n 's/^out: A \([^ ]*\)  B \([^ ]*\)$/\1 \2/p')
    [ -n "$2" ] || { say "REFUSED: no result"; finish 1; }
    ARGS="set $1 $2" ;;
  set)
    A=$(cfg A); B=$(cfg B)
    [ -n "$A" ] && [ -n "$B" ] || { say "REFUSED: STEP=set needs A and B"; finish 1; }
    ARGS="set $A $B" ;;
  *) say "REFUSED: unknown STEP=$STEP (reset, calibrate or set)"; finish 1 ;;
esac

# check everything before writing anything
r=$("$DSOMOD" gencal $ARGS --check 2>&1); rc=$?
echo "$r" | while read -r l; do say "  $l"; done
[ $rc = 0 ] || { say "REFUSED: nothing was written"; finish 1; }

LIVE=$(serial_of /cache/system.inf)
PRE="$ROOT/dsomod_backup/${LIVE:-unknown}_$(date +%Y%m%d_%H%M%S)_gencal"
mkdir -p "$PRE/info" && cp /cache/system.inf "$PRE/info/cache_system.inf" \
  && tar -czf "$PRE/fs_cache.tar.gz" -C / cache \
  && "$DSOMOD" eeprom-dump "$PRE/eeprom.bin" 2>/dev/null \
  && [ "$(wc -c < "$PRE/eeprom.bin")" -eq 256 ] \
  && ( cd "$PRE" && md5sum fs_cache.tar.gz eeprom.bin info/cache_system.inf > MD5SUMS ) \
  || { say "REFUSED: the copy to the stick failed. Nothing was written."; finish 1; }
sync
say "Present calibration saved -> dsomod_backup/${PRE##*/}"

say "EEPROM 0xDC..0xEF before: $(eebytes)"
r=$("$DSOMOD" gencal $ARGS 2>&1); rc=$?
echo "$r" | while read -r l; do say "  $l"; done
say "EEPROM 0xDC..0xEF after:  $(eebytes)"
mv -f "$CFG" "$CFG.done"
if [ $rc != 0 ]; then
  say "FAILED (code $rc). To undo: restore package, BACKUP=${PRE##*/}, RESTORE=calibration eeprom"
  finish 2
fi
if [ "$STEP" = reset ]; then
  template calibrate
  say "Next: after the restart, measure and fill in HI and LO in dsomod_gencal.txt (STEP=calibrate)."
fi
say "DONE. To undo: restore package, BACKUP=${PRE##*/}, RESTORE=calibration eeprom"
finish 0
