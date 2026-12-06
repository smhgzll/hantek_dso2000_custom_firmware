#!/bin/sh

case "$1" in
  start)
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
