#!/bin/sh
# @FW_NAME@: write the original (stock) kernel back to the "kernel" partition.
# Source, first found: /data/dsomod/kernel_orig.uImage (saved by the network
# kernel installer), /etc/dsomod/kernel_orig.uImage, USB:/dsomod_kernel_orig.uImage
# (copy one of your dsomod_backup/kernel/*.uImage there), then the stock kernel
# bundled in this package (Hantek 5.2.0-licheepi-nano #156 2024-01-02: #127
# of 2021 plus the GD5F1GQ5UExxG NAND of newer scopes, so it boots on all).
PKG=/dso/var/run/package
# one package or recovery command at a time; a busy scope is left as it is
. "$PKG/tools/pkgcheck.sh"
pkg_lock "@FW_NAME@ stock kernel package" || exit 1
cp "$PKG/tools/dsomod" /tmp/dsomod_ui && chmod +x /tmp/dsomod_ui
LOGF=/tmp/dsomod_kernel.log
RCF=/tmp/dsomod_kernel.rc

main() {
log() { echo "$*"; echo "dsomod-kernel: $*" >/dev/kmsg 2>/dev/null; }
log "@FW_NAME@ stock kernel restore (@BUILD_DATE@)"
SRC=""
for f in /data/dsomod/kernel_orig.uImage /etc/dsomod/kernel_orig.uImage /mnt/udisk/dsomod_kernel_orig.uImage "$PKG/kernel/stock.uImage"; do
  [ -f "$f" ] || continue
  if /tmp/dsomod_ui kernel check "$f" >/dev/null 2>&1; then SRC=$f; break; fi
  log "skipping $f (not a valid stock kernel image)"
done
[ -n "$SRC" ] || { log "REFUSED: no valid stock kernel image found"; echo 1 > $RCF; return; }
log "source: $SRC"
log "Stopping scope application..."
touch /tmp/kill_my_daemons
sleep 2
/dso/etc/S30dbus stop >/dev/null 2>&1
touch /tmp/dsomod_phoenix_stopped   # the dsomod watchdog leaves phoenix stopped
pidof phoenix dbus-daemon vga_test | xargs kill -9 2>/dev/null
killall dsomod 2>/dev/null
pf=$(pkg_board --model-optional) || { echo "$pf" | while read -r l; do log "$l"; done; echo 1 > $RCF; return; }
log "$pf"
sync
/tmp/dsomod_ui kernel info
/tmp/dsomod_ui kernel flash "$SRC"
R=$?
echo $R > $RCF
# the flasher verified the partition against $SRC: the on-device copy is not needed any more
case "$SRC" in
  /data/dsomod/*|/etc/dsomod/*)
    [ "$R" = 0 ] && rm -f "$SRC" && log "removed $SRC (now in the kernel partition; USB backups are kept)"
    rmdir /data/dsomod 2>/dev/null ;;
esac
}

main 2>&1 | tee $LOGF | ( /tmp/dsomod_ui showlog "@FW_NAME@ stock kernel restore" || cat >/dev/null )
RC=$(cat $RCF 2>/dev/null); RC=${RC:-3}
case "$RC" in
  0) rm -f /etc/dsomod/kernel; MSG="OK - stock kernel written, rebooting"
     [ -f /etc/dsomod/installed ] || CLEAN=1 ;;   # no mods either: leave no /etc/dsomod
  1) MSG="REFUSED - nothing was written, the scope is unchanged" ;;
  2) MSG="FAILED - the previous kernel was restored and verified" ;;
  *) MSG="CRITICAL - kernel partition may be damaged. DO NOT POWER OFF. Run this update again" ;;
esac
echo "result: $MSG (code $RC)" >> $LOGF
mount | grep -q " /mnt/udisk " && cp $LOGF /mnt/udisk/dsomod_kernel.log
cp $LOGF /etc/dsomod/kernel_install.log 2>/dev/null
[ "${CLEAN:-0}" = 1 ] && rm -rf /etc/dsomod
sync
FAILOPT=""; [ "$RC" = 0 ] || FAILOPT=--failed
{ tail -n 18 $LOGF; echo; echo ">>> $MSG"; } | /tmp/dsomod_ui showlog "stock kernel: result" $FAILOPT >/dev/null 2>&1
if [ "$RC" = 3 ]; then
  # still running from RAM: keep it that way and bring the scope UI back so
  # the update (or the stock kernel package) can be run again
  rm -rf /dso/var/run/package /tmp/kill_my_daemons
  sleep 10
  # phoenix starts its bus itself; started here too, no stick plugged in
  # later would reach it (docs/PHOENIX_HOOKS.md, phoenix's message bus)
  rm -f /var/run/messagebus.pid /tmp/dbus_session_bus_address
  unset DBUS_SESSION_BUS_ADDRESS
  export LD_LIBRARY_PATH=/dso/lib:$LD_LIBRARY_PATH
  cd /dso/app && (./phoenix >/dev/null 2>&1 &)
  exit 1
fi
[ "$RC" = 0 ] && sleep 3 || sleep 10
cd /
rm -rf /dso/var/run
sync
umount /mnt/udisk 2>/dev/null
reboot -f
