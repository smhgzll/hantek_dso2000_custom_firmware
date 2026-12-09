#!/bin/sh
# dsomod: finish a file switch that a power cut interrupted (dsomod-switch),
# before anything else of dsomod or phoenix starts. Runs in safe mode too:
# it only completes renames the last install had already decided on.
case "$1" in
  start|"") [ -x /usr/sbin/dsomod-switch ] && /usr/sbin/dsomod-switch finish ;;
  *) ;;
esac
exit 0
