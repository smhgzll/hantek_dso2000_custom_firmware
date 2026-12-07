#!/bin/sh
# @FW_NAME@ uninstaller: removes every dsomod mod, keeps the official firmware.
PKG=/dso/var/run/package
cp "$PKG/tools/dsomod" /tmp/dsomod_ui && chmod +x /tmp/dsomod_ui   # different name: survives "killall dsomod"
LOGF=/tmp/dsomod_uninstall.log

main() {
log() { echo "$*"; echo "dsomod-uninstall: $*" >/dev/kmsg 2>/dev/null; }
log "Removing @FW_NAME@ mods"
touch /tmp/kill_my_daemons
sleep 2
/dso/etc/S30dbus stop >/dev/null 2>&1
touch /tmp/dsomod_phoenix_stopped   # the dsomod watchdog leaves phoenix stopped
pidof phoenix dbus-daemon vga_test | xargs kill -9 2>/dev/null
killall dsomod 2>/dev/null
for u in /etc/dsomod/mods/*.uninstall; do
  [ -f "$u" ] || continue
  log "    $(basename "$u" .uninstall)"
  (cd / && . "$u")
done
if [ -f /etc/dsomod/kernel ]; then
  # the network kernel stays (the stock scope runs on it); keep what
  # dso3kb_@FW_NAME@_kernel_stock.upk needs to write the device's own kernel back
  log "NOTE: the network kernel stays installed. To go back to the original"
  log "      kernel run dso3kb_@FW_NAME@_kernel_stock.upk"
  rm -rf /etc/.dsomod_old
  mv /etc/dsomod /etc/.dsomod_old && mkdir -p /etc/dsomod
  for f in kernel kernel_orig.uImage kernel_install.log; do
    [ -f /etc/.dsomod_old/$f ] && mv /etc/.dsomod_old/$f /etc/dsomod/
  done
  rm -rf /etc/.dsomod_old
else
  rm -rf /etc/dsomod
fi
sync
log "Done. Rebooting..."
}

main 2>&1 | tee $LOGF | ( /tmp/dsomod_ui showlog "@FW_NAME@ uninstall" || cat >/dev/null )
mount | grep -q " /mnt/udisk " && cp $LOGF /mnt/udisk/dsomod_uninstall.log
cd /
rm -rf /dso/var/run
sync
sleep 3
umount /mnt/udisk 2>/dev/null
reboot -f
