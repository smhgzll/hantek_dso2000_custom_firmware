#!/bin/sh
# @FW_NAME@ USB fix (docs/COMMUNITY_MODS.md, "The USB fix"). Works on a stock
# scope too. Without a dsomod_usbfix.txt that says ACTION=fix or ACTION=undo it
# only reports and writes dsomod_usbfix_plan.txt to the stick: nothing on the
# scope changes. ACTION=fix saves /dso/app/Square_cusp.tmp to the stick and
# deletes it; ACTION=undo puts the saved copy back. Nothing else is touched.
PKG=/dso/var/run/package
# one package or recovery command at a time; a busy scope is left as it is
. "$PKG/tools/pkgcheck.sh"
pkg_lock "@FW_NAME@ USB fix package" || exit 1
cp "$PKG/tools/dsomod" "$PKG/tools/usbfix.sh" /tmp/
chmod +x /tmp/dsomod /tmp/usbfix.sh
RCF=/tmp/dsomod_usbfix.rc

touch /tmp/kill_my_daemons
sleep 2
/dso/etc/S30dbus stop >/dev/null 2>&1
touch /tmp/dsomod_phoenix_stopped   # the dsomod watchdog leaves phoenix stopped
pidof phoenix dbus-daemon vga_test | xargs kill -9 2>/dev/null
killall dsomod 2>/dev/null
sync

PFO=/tmp/dsomod_pkgcheck.out
( if pkg_board --model-optional > $PFO 2>&1; then cat $PFO; sh /tmp/usbfix.sh auto /mnt/udisk; echo $? > $RCF
  else cat $PFO; cp $PFO /tmp/dsomod_usbfix.out; echo 1 > $RCF; fi ) 2>&1 \
  | ( /tmp/dsomod showlog "@FW_NAME@ USB fix" || cat >/dev/null )
RC=$(cat $RCF 2>/dev/null); RC=${RC:-1}
case "$RC" in
  0)  MSG="OK - done, rebooting" ;;
  10) MSG="Nothing was changed - report written to the stick (dsomod_usbfix_plan.txt)" ;;
  1)  MSG="Nothing was changed - see dsomod_usbfix.log on the stick" ;;
  *)  MSG="FAILED - see dsomod_usbfix.log on the stick" ;;
esac
grep -q '^REFUSED' $PFO && MSG="REFUSED - $(grep -m1 '^REFUSED' $PFO | cut -c10-); nothing was changed"
FAILOPT=""; case "$RC" in 0|1|10) ;; *) FAILOPT=--failed ;; esac
{ tail -n 18 /tmp/dsomod_usbfix.out 2>/dev/null; echo; echo ">>> $MSG"; } \
  | /tmp/dsomod showlog "USB fix: result" $FAILOPT >/dev/null 2>&1
sleep 3
cd /
rm -rf /dso/var/run
sync
umount /mnt/udisk 2>/dev/null
reboot -f            # also skips the updater's factory reset of the settings
