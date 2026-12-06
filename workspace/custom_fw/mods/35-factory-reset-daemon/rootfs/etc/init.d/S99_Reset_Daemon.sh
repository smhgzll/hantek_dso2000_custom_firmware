#!/bin/sh

case "$1" in
  start)
        /usr/bin/reset_daemon &
        ;;
  stop)
        ;;
  restart|reload)
        ;;
  *)
        echo "Usage: $0 {start|stop|restart}"
        exit 1
esac
