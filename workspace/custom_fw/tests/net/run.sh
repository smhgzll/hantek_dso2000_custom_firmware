#!/bin/sh
# The guard of dsomod-net for a WiFi adapter that stops to send: its two
# functions are cut out of the program and run with a router that is made up.
cd "$(dirname "$0")" || exit 1
P=../../mods/70-network/rootfs/usr/sbin/dsomod-net
T=$(mktemp -d) || exit 1
SH=sh; command -v busybox >/dev/null 2>&1 && SH="busybox ash"
{
  sed -n '/^gw_read() {/,/^}/p; /^GD_NEXT=/p; /^wifi_guard() {/,/^}/p' $P | sed "s|/sys/class/net|$T/net|; s|/proc/net/route|$T/route|"
  cat <<'X'
bad=0
is() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: $2, not $3"; bad=1; fi; }
log() { LOGS="$LOGS|$*"; }
if_down() { DOWNS="$DOWNS $n"; }
ping() { PINGS=$((PINGS + 1)); LASTGW=$5; [ "$UP" = 1 ]; }
run() { to=$((n + $1)); while [ $n -lt $to ]; do n=$((n + 1)); wifi_guard $n; done; }    # as many passes
new() { n=0; PINGS=0; DOWNS=""; LOGS=""; GD_NEXT=0; GD_OK=""; GD_MISS=0; GD_NEED=4; UP=1; echo 1 > $T/net/wlan0/carrier; }
WIFI_IF=wlan0; mkdir -p $T/net/wlan0
printf 'Iface\tDestination\tGateway \tFlags\nwlan0\t0001A8C0\t00000000\t0001\neth0\t00000000\t0102030A\t0003\nwlan0\t00000000\tFE01A8C0\t0003\n' > $T/route

gw_read wlan0 $T/route; is "the router's address" "$GW" 192.168.1.254
gw_read eth0 $T/route;  is "another interface's" "$GW" 10.3.2.1
gw_read wlan1 $T/route; is "none" "$GW" ""

new; run 100; is "a router that answers: one question in ten passes" "$PINGS" 10; is "and nothing else" "$DOWNS" ""
is "it is asked at its address" "$LASTGW" 192.168.1.254
UP=0; run 6; is "silent: down after four questions" "$DOWNS" " 104"
UP=1; run 20; is "back: no more" "$DOWNS" " 104"; case "$LOGS" in *"answers again"*) is "and the log says so" 1 1;; *) is "and the log says so" 0 1;; esac
UP=0; run 6; is "the next time again after four" "$DOWNS" " 104 130"
new; run 11; UP=0; run 600; is "silent for good: less and less often" "$DOWNS" " 24 32 48 80 144 272 422 572"
new; UP=0; run 200; is "one that never answered is left alone" "$DOWNS" ""
new; run 11; UP=0; run 11; echo 0 > $T/net/wlan0/carrier; run 50; is "not joined: not the guard's work" "$DOWNS" ""
new; run 11; UP=0; run 2; UP=1; run 3; UP=0; run 2; UP=1; run 30; is "a question lost now and then" "$DOWNS" ""
new; : > $T/route; run 50; is "no router: no question" "$PINGS" 0
exit $bad
X
} > $T/t.sh
T=$T $SH $T/t.sh; r=$?
$SH -n $P || r=1
rm -r "$T"
[ $r = 0 ] && echo "net: all ok"
exit $r
