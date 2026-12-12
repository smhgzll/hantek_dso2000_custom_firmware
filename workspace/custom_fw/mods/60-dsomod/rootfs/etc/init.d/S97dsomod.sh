#!/bin/sh
# dsomod services: overclock-at-boot (with crash failsafe), menu hotkey watcher,
# USB keyboards/mice -> front panel (USB_KEYS=0 in dsomod.conf: off),
# the plugins' boot event (experimental feature PLUGINS)
case "$1" in
  start)
        [ -f /tmp/dsomod-safeboot ] && { echo "dsomod services: off in safe mode (dsomod-boot status)"; exit 0; }
        mkdir -p /etc/dsomod
        # the clock from an RTC module, if there is one: before S99's date daemon
        /usr/bin/dsomod clock boot >/dev/null 2>&1
        /usr/bin/dsomod oc boot  >/dev/null 2>&1 &
        /usr/bin/dsomod watch    >/dev/null 2>&1 &
        /usr/bin/dsomod usbkeys  >/dev/null 2>&1 &
        /usr/bin/dsomod plugin event boot >/dev/null 2>&1 &
        ;;
  stop)
        killall dsomod 2>/dev/null
        ;;
  restart|reload)
        "$0" stop; "$0" start ;;
  *)
        echo "Usage: $0 {start|stop|restart}"; exit 1 ;;
esac
