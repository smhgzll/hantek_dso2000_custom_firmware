#!/bin/sh
# dsomod 70-network: WiFi / USB-ethernet supervisor (settings: dsomod_wifi.txt on a USB stick)
case "$1" in
  start)
        [ -f /tmp/dsomod-safeboot ] && { echo "dsomod network: off in safe mode (dsomod-boot status)"; exit 0; }
        /usr/sbin/dsomod-net daemon </dev/null >/dev/null 2>&1 &
        ;;
  stop)
        /usr/sbin/dsomod-net stop >/dev/null 2>&1
        ;;
  restart|reload)
        "$0" stop; "$0" start ;;
  *)
        echo "Usage: $0 {start|stop|restart}"; exit 1 ;;
esac
