#!/bin/sh
# @FW_NAME@ signal generator calibration (docs/GENCAL.md). Changes the
# generator's calibration only as dsomod_gencal.txt on the stick asks, after
# saving the present one to the stick. Without that file it changes nothing.
PKG=/dso/var/run/package
cp "$PKG/tools/dsomod" "$PKG/tools/gencal.sh" /tmp/
chmod +x /tmp/dsomod /tmp/gencal.sh
RCF=/tmp/dsomod_gencal.rc

touch /tmp/kill_my_daemons
sleep 2
/dso/etc/S30dbus stop >/dev/null 2>&1
touch /tmp/dsomod_phoenix_stopped   # the dsomod watchdog leaves phoenix stopped
pidof phoenix dbus-daemon vga_test | xargs kill -9 2>/dev/null
sync

( sh /tmp/gencal.sh /mnt/udisk; echo $? > $RCF ) 2>&1 \
  | ( /tmp/dsomod showlog "@FW_NAME@ generator calibration" || cat >/dev/null )
RC=$(cat $RCF 2>/dev/null); RC=${RC:-1}
case "$RC" in
  0) MSG="OK - written, rebooting" ;;
  1) MSG="Nothing was changed - see dsomod_gencal.log on the stick" ;;
  *) MSG="FAILED - see dsomod_gencal.log; the previous calibration is saved on the stick" ;;
esac
FAILOPT=""; [ "$RC" -le 1 ] 2>/dev/null || FAILOPT=--failed
{ tail -n 18 /tmp/dsomod_gencal.out 2>/dev/null; echo; echo ">>> $MSG"; } \
  | /tmp/dsomod showlog "calibration: result" $FAILOPT >/dev/null 2>&1
sleep 3
cd /
rm -rf /dso/var/run
sync
umount /mnt/udisk 2>/dev/null
reboot -f
