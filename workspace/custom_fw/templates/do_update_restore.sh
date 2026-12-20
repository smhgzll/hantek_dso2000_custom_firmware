#!/bin/sh
# @FW_NAME@ guided restore from a backup on the USB stick (docs/RESTORE.md).
# Works on a stock scope too. Without a dsomod_restore.txt that lists items
# (RESTORE=) it only checks the backup and writes dsomod_restore_plan.txt to
# the stick: nothing on the scope changes. With one, it restores those items
# after saving their present state to the stick.
PKG=/dso/var/run/package
# one package or recovery command at a time; a busy scope is left as it is
. "$PKG/tools/pkgcheck.sh"
pkg_lock "@FW_NAME@ restore package" || exit 1
cp "$PKG/tools/dsomod" "$PKG/tools/restore.sh" "$PKG/tools/dsomod-switch" /tmp/
chmod +x /tmp/dsomod /tmp/restore.sh
RCF=/tmp/dsomod_restore.rc

touch /tmp/kill_my_daemons
sleep 2
# stop the scope app: it must not write its files while they are restored
/dso/etc/S30dbus stop >/dev/null 2>&1
touch /tmp/dsomod_phoenix_stopped   # the dsomod watchdog leaves phoenix stopped
pidof phoenix dbus-daemon vga_test | xargs kill -9 2>/dev/null
killall dsomod 2>/dev/null
sync

PFO=/tmp/dsomod_pkgcheck.out
( if pkg_board --model-optional > $PFO 2>&1; then cat $PFO; sh /tmp/restore.sh auto /mnt/udisk; echo $? > $RCF
  else cat $PFO; cp $PFO /tmp/dsomod_restore.out; echo 1 > $RCF; fi ) 2>&1 \
  | ( /tmp/dsomod showlog "@FW_NAME@ restore" || cat >/dev/null )
RC=$(cat $RCF 2>/dev/null); RC=${RC:-1}
case "$RC" in
  0)  MSG="OK - restored, rebooting" ;;
  1)  MSG="Nothing was changed - see dsomod_restore_plan.txt or dsomod_restore.log on the stick" ;;
  2)  MSG="FAILED - not everything was restored, see dsomod_restore.log; the safety copy is on the stick" ;;
  10) MSG="Nothing was changed - plan written to the stick" ;;
  11) MSG="Nothing was changed - dry run: every check passed, see dsomod_restore.log" ;;
  *)  MSG="CRITICAL - kernel or device tree partition may be damaged. DO NOT POWER OFF. Run the restore again with the _prerestore copy (kernel: or the stock kernel package)" ;;
esac
grep -q '^REFUSED' $PFO && MSG="REFUSED - $(grep -m1 '^REFUSED' $PFO | cut -c10-); nothing was changed"
FAILOPT=""; case "$RC" in 0|1|10|11) ;; *) FAILOPT=--failed ;; esac
{ tail -n 18 /tmp/dsomod_restore.out 2>/dev/null; echo; echo ">>> $MSG"; } \
  | /tmp/dsomod showlog "restore: result" $FAILOPT >/dev/null 2>&1
if [ "$RC" = 3 ]; then
  # as in the stock kernel package: keep running from RAM, bring the scope UI
  # back so the restore (or the stock kernel package) can be run right away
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
sleep 3
cd /
rm -rf /dso/var/run
sync
umount /mnt/udisk 2>/dev/null
reboot -f
