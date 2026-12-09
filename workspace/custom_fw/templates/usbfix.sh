#!/bin/sh
# dsomod USB fix (docs/COMMUNITY_MODS.md, "The USB fix"): the narrow version
# of Hantek's dso3kb_usb_fix.upk. It removes only /dso/app/Square_cusp.tmp,
# phoenix's factory-mode marker, after saving it to the stick, and it can put
# it back. Hantek's package also deletes everything in /dso/app/home (saved
# waveforms, settings, references) and lets the updater reset the settings;
# this one changes nothing else.
#
# What the marker does in phoenix 20250418 (read from its code; it only
# checks that the file exists):
#   - USB: while it exists (and the scope is in a state phoenix checks first),
#     the port is switched to device mode (USB-TMC to a PC) every 200 ms, no
#     matter what is plugged in, so a USB stick is not seen;
#   - Utility > Calibrate opens the factory calibration menu instead of the
#     user's self-calibration;
#   - two factory functions in a full-screen window open from the keys;
#   - SCPI PRIVate:FACTORY:RESET deletes it (and the saved UI settings).
#
# Usage: usbfix.sh plan|apply|auto [usb_root]
#   plan   changes nothing: reports the marker, the USB port's mode and what
#          would change; writes dsomod_usbfix.txt to fill in (ACTION=)
#   apply  ACTION=fix: save the marker to dsomod_backup/<serial>_usbfix/,
#          then delete it. ACTION=undo: put the saved copy back.
#   auto   apply when dsomod_usbfix.txt has an ACTION, else plan (the package)
# Exit: 0 done, 1 refused or nothing to do (nothing written), 2 failed,
#       10 plan written

MODE="${1:-plan}"
ROOT="${2:-/mnt/udisk}"
MARK=/dso/app/Square_cusp.tmp
HOME_DIR=/dso/app/home
USBMODE=/sys/devices/platform/soc/1c13000.usb/musb-hdrc.1.auto/mode
CFG="$ROOT/dsomod_usbfix.txt"
OUT=/tmp/dsomod_usbfix.out

say() { echo "$*"; echo "$*" >> "$OUT"; }
klog() { echo "dsomod-usbfix: $*" > /dev/kmsg 2>/dev/null; }
finish() {
  if [ "$MODE" = apply ]; then cp "$OUT" "$ROOT/dsomod_usbfix.log"
  else cp "$OUT" "$ROOT/dsomod_usbfix_plan.txt"; fi
  sync
  exit "$1"
}
cfg() { [ -f "$CFG" ] && sed -n "s/^[ 	]*$1[ 	]*=[ 	]*//p" "$CFG" | tr -d '\r' | tail -1; }
md5_of() { md5sum "$1" 2>/dev/null | cut -d' ' -f1; }

case "$MODE" in plan|apply|auto) ;; *) echo "usage: usbfix.sh plan|apply|auto [usb_root]"; exit 1 ;; esac
: > "$OUT"
mount | grep -q " $ROOT " || { echo "ERROR: no USB stick at $ROOT"; exit 1; }
ACTION=$(cfg ACTION | tr 'A-Z' 'a-z')
if [ "$MODE" = auto ]; then
  if [ -n "$ACTION" ]; then MODE=apply; else MODE=plan; fi
fi

SER=$(sed -nr 's/.*Serial=([^ \r]*).*/\1/p' /cache/system.inf 2>/dev/null | head -1)
SAVE="$ROOT/dsomod_backup/${SER:-unknown}_usbfix"

say "dsomod USB fix: $MODE"
if [ -e "$MARK" ]; then
  say "factory-mode marker $MARK: PRESENT ($(wc -c < "$MARK") bytes, md5 $(md5_of "$MARK"))"
else
  say "factory-mode marker $MARK: not there"
fi
say "USB port mode now: $(cat "$USBMODE" 2>/dev/null || echo unknown)"
n=$(find "$HOME_DIR/" -type f 2>/dev/null | wc -l)   # a link to /data/: the / follows it
say "saved user files in $HOME_DIR: $n (this fix does not touch them)"
if [ -f "$SAVE/Square_cusp.tmp" ]; then
  say "saved copy on the stick: dsomod_backup/${SAVE##*/}/Square_cusp.tmp"
fi

template() {
  cat > "$CFG" <<EOF
# dsomod USB fix (docs/COMMUNITY_MODS.md). dsomod_usbfix_plan.txt says what
# the scope has now. Fill in ACTION= on a PC, then install
# dso3kb_dsomod_usbfix.upk again.
#   fix   save /dso/app/Square_cusp.tmp to the stick, then delete it
#   undo  put the saved copy back
# Nothing else changes: saved waveforms, settings and references stay.
ACTION=
EOF
  sync
}

if [ "$MODE" = plan ]; then
  say ""
  if [ -e "$MARK" ]; then
    say "ACTION=fix would:"
    say "  1. copy $MARK to dsomod_backup/${SAVE##*/}/ on the stick and check the copy"
    say "  2. delete $MARK; nothing else"
    say "Effects: the USB port switches between stick and PC by what is plugged in"
    say "again (seen in the emulator). From phoenix's code, not tried on a scope:"
    say "Utility > Calibrate opens the user's self-calibration, not the factory"
    say "menu; the factory functions in the full-screen window are gone."
    say "Nothing of yours is lost. ACTION=undo puts the marker back."
  else
    say "Nothing to fix: the marker is not there, so a USB problem has another cause."
    [ -f "$SAVE/Square_cusp.tmp" ] && say "ACTION=undo would put the saved marker back."
  fi
  [ -f "$CFG" ] || template
  say "Nothing was changed."
  finish 10
fi

# ------------------------------------------------------------ apply
case "$ACTION" in
fix)
  [ -e "$MARK" ] || { say "Nothing to fix: the marker is not there. Nothing was changed."; finish 1; }
  [ -f "$MARK" ] || { say "REFUSED: $MARK is not a plain file. Nothing was changed."; finish 1; }
  if [ -f "$SAVE/Square_cusp.tmp" ] && [ "$(md5_of "$SAVE/Square_cusp.tmp")" != "$(md5_of "$MARK")" ]; then
    say "REFUSED: dsomod_backup/${SAVE##*/} already holds a different marker. Nothing was changed."
    finish 1
  fi
  mkdir -p "$SAVE" && cp -p "$MARK" "$SAVE/Square_cusp.tmp" && sync \
    && [ "$(md5_of "$SAVE/Square_cusp.tmp")" = "$(md5_of "$MARK")" ] \
    || { say "REFUSED: the copy on the stick failed. Nothing was changed."; finish 1; }
  ls -la /dso/app > "$SAVE/dso_app_before.txt" 2>&1
  ( cd "$SAVE" && md5sum Square_cusp.tmp > MD5SUMS )
  say "saved -> dsomod_backup/${SAVE##*/}/Square_cusp.tmp (checked)"
  rm -f "$MARK"; sync
  [ -e "$MARK" ] && { say "FAILED: $MARK could not be deleted"; finish 2; }
  klog "removed $MARK (saved to the stick)"
  say "DONE: the marker is deleted. The scope restarts; then try the USB stick."
  say "To undo: ACTION=undo in dsomod_usbfix.txt."
  mv -f "$CFG" "$CFG.done" 2>/dev/null
  finish 0 ;;
undo)
  [ -e "$MARK" ] && { say "Nothing to undo: the marker is already there. Nothing was changed."; finish 1; }
  [ -f "$SAVE/Square_cusp.tmp" ] || { say "REFUSED: no saved marker in dsomod_backup/${SAVE##*/}. Nothing was changed."; finish 1; }
  ( cd "$SAVE" && md5sum -c MD5SUMS >/dev/null 2>&1 ) || { say "REFUSED: the saved marker fails its MD5SUMS check. Nothing was changed."; finish 1; }
  cp -p "$SAVE/Square_cusp.tmp" "$MARK" && sync && [ "$(md5_of "$MARK")" = "$(md5_of "$SAVE/Square_cusp.tmp")" ] \
    || { rm -f "$MARK"; sync; say "FAILED: the marker could not be put back"; finish 2; }
  klog "put $MARK back"
  say "DONE: the marker is back (factory mode as before). The scope restarts."
  mv -f "$CFG" "$CFG.done" 2>/dev/null
  finish 0 ;;
*)
  say "ERROR: ACTION= in dsomod_usbfix.txt must be fix or undo, not '$ACTION'. Nothing was changed."
  finish 1 ;;
esac
