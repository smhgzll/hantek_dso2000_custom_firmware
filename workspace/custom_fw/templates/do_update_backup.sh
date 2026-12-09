#!/bin/sh
# @FW_NAME@ standalone system backup -> USB drive.
# Works on a STOCK scope: run this BEFORE installing anything.
# Changes nothing on the scope. Output: /mnt/udisk/dsomod_backup/<serial>_<date>_full/
PKG=/dso/var/run/package
# one package or recovery command at a time; a busy scope is left as it is
. "$PKG/tools/pkgcheck.sh"
pkg_lock "@FW_NAME@ backup package" || exit 1
cp "$PKG/tools/dsomod" "$PKG/tools/backup.sh" /tmp/
chmod +x /tmp/dsomod /tmp/backup.sh

touch /tmp/kill_my_daemons
sleep 2
# stop the scope app: consistent filesystem state and more free RAM
/dso/etc/S30dbus stop >/dev/null 2>&1
touch /tmp/dsomod_phoenix_stopped   # the dsomod watchdog leaves phoenix stopped
pidof phoenix dbus-daemon vga_test | xargs kill -9 2>/dev/null

( sh /tmp/backup.sh full /mnt/udisk; echo "exit=$?" ) 2>&1 | ( /tmp/dsomod showlog "@FW_NAME@ system backup" || cat >/dev/null )
sync
sleep 5
cd /
rm -rf /dso/var/run
sync
umount /mnt/udisk 2>/dev/null
reboot -f
