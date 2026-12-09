#!/bin/sh

case "$1" in
  start)
        [ -f /tmp/dsomod-nomods ] && { echo "bmp2png: off, all mods are off (dsomod-boot status)"; exit 0; }
        /usr/bin/bmp2png_daemon &
        ;;
  stop)
        ;;
  restart|reload)
        ;;
  *)
        echo "Usage: $0 {start|stop|restart}"
        exit 1
esac
