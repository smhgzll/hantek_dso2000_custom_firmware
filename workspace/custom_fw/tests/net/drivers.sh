#!/bin/sh
# Which driver a plugged-in device gets (dsomod-net's driver_for), with the real
# modules.alias of the staged module set and with a made-up USB port; adapters
# that show a driver CD first; the adapters package's lines among the main one's; an iPhone's pairing, with a stand-in for usbmuxd.
cd "$(dirname "$0")" || exit 1
P=../../mods/70-network/rootfs/usr/sbin/dsomod-net
M=$(ls -d ../../build/generated/70-network/lib/modules/* 2>/dev/null | head -n 1)
[ -f "$M/modules.alias" ] || { echo "drivers: SKIPPED, no staged modules (make net-modules)"; exit 0; }
T=$(mktemp -d) || exit 1
SH=sh; command -v busybox >/dev/null 2>&1 && SH="busybox ash"
{
  sed -n '/^AUTO=/p; /^driver_for() {/,/^}/p; /^is_net_module() {/p; /^STACK_WAIT=/p; /^wifi_in_use() {/p; /^unload() {/,/^}/p; /^wifi_stack() {/,/^}/p; /^usb_drivers() {/,/^}/p; /^no_private() {/p; /^one() {/p; /^adapters_text() {/,/^}/p; /^CD_SEEN=/p; /^cd_check() {/,/^}/p; /^say() {/p; /^AP_ON=/p; /^apple_there() {/,/^}/p; /^apple_check() {/,/^}/p; /^apple_stop() {/p; /^adapters_merge() {/,/^}/p; /^ADP_UPK=/p; /^alive() /p; /^killpid() /p' $P |
    sed "s|/usr/bin/dsomod|$T/dsomod|g; s|/var/lib/lockdown|$T/lockdown|g"
  cat <<'X'
bad=0
is() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: \"$2\", not \"$3\""; bad=1; fi; }
log() { LOGS="$LOGS|$*"; }
modprobe() { MODS="$MODS $1"; }
dmesg() { printf '%s\n' "[1.0] usb 1-1: New USB device found, idVendor=0bda" "[1.0] usb 1-1: SerialNumber: 00e04c000001" "[1.1] r92su 1-1:1.0 wlan0: address 00:e0:4c:81:92:aa"; }
g() {   # NAME VENDOR PRODUCT CLASS/SUB/PROTO[/interface's] EXPECTED
  set -- "$1" "$(echo "$2" | tr a-f A-F)" "$(echo "$3" | tr a-f A-F)" "$4" "$5"
  driver_for "usb:v$2p$3d0200dc00dsc00dp00ic${4%%/*}isc$(echo $4 | cut -d/ -f2)ip$(echo $4 | cut -d/ -f3)in00" "$MODDIR/modules.alias"
  r=""; for m in ${DRV_ID:-$DRV_KIND}; do is_net_module $m && r="$r $m"; done
  is "$1 ($2:$3)" "${r# }" "$5"
}
# the main package alone: Android phones and the adapters it always had; for
# the others it names the package that is missing
said() { cat "$RUN/said" 2>/dev/null | tr '\n' '|'; : > "$RUN/said"; }
g "main package: AR9271"        0cf3 9271 FF/00/00 ath9k_htc
g "main package: RTL8192EU"     0bda 818b FF/FF/FF rtl8xxxu
g "main package: RTL8153"       0bda 8153 FF/FF/00 r8152
g "main package: Android"       18d1 4ee3 E0/01/03 rndis_host
g "main package: no RTL8192SU"  0bda 8174 FF/FF/FF ""
adapters_merge; is "no adapters package: nothing to merge" "$(grep -c '^# adapters' $MODDIR/modules.alias)" 0
dev() { mkdir -p "$SYSUSB/$1/$1:1.0"; echo $2 > "$SYSUSB/$1/idVendor"; echo $3 > "$SYSUSB/$1/idProduct"; echo "$5" > "$SYSUSB/$1/product"; echo "$4" > "$SYSUSB/$1/$1:1.0/modalias"; echo ff > "$SYSUSB/$1/$1:1.0/bInterfaceClass"; ln -s "$1/$1:1.0" "$SYSUSB/$1:1.0"; }
AUTO=1; dev 1-1 0bda 8174 usb:v0BDAp8174d0200dc00dsc00dp00icFFiscFFipFFin00 "RTL8191S WLAN Adapter"
usb_drivers 1; is "it says which package is missing" "$(said)" "toast USB adapter 0bda:8174 needs one more package: dso3kb_dsomod_adapters.upk|"
usb_drivers 2; is "said once" "$(said)" ""
dev 1-2 0bda 2838 usb:v0BDAp2838d0100dc00dsc00dp00icFFiscFFipFFin00 stick
usb_drivers 3; is "not for an RTL-SDR stick" "$(said)" ""
mv "$SYSUSB" "$RUN/usb-first"; AUTO=""; USB_SEEN=" "; MODS=""; LOGS=""; RPT_AT=0

# with the adapters package: its lines in front, the two older drivers out
cp -r "$PACK" "$ADP"; echo "0.19.0 (a)" > "$ADP/version"; mkdir -p "$MODDIR/kernel/drivers/net/adapters"
cp "$MODDIR/modules.alias" "$RUN/main.alias"; cp "$MODDIR/modules.dep" "$RUN/main.dep"
adapters_merge; is "merged" "$(grep -c '^# adapters 0.19.0 (a)$' $MODDIR/modules.alias)" 1
is "one rtl8xxxu, the newer" "$(grep 'rtl8xxxu.ko:' $MODDIR/modules.dep | cut -d: -f1)" kernel/drivers/net/adapters/rtl8xxxu.ko
is "one r8152, the newer" "$(grep '^[^:]*r8152.ko:' $MODDIR/modules.dep | cut -d: -f1)" kernel/drivers/net/adapters/r8152.ko
n1=$(cat $MODDIR/modules.dep $MODDIR/modules.alias | wc -l)
LOGS=""; adapters_merge; is "a second time: nothing to do" "$LOGS" ""
echo "0.19.1 (b)" > "$ADP/version"; adapters_merge; is "a newer adapters package: no line twice" "$(cat $MODDIR/modules.dep $MODDIR/modules.alias | wc -l)" "$n1"
cp "$RUN/main.alias" "$MODDIR/modules.alias"; cp "$RUN/main.dep" "$MODDIR/modules.dep"
adapters_merge; is "after an update of dsomod: merged again" "$(cat $MODDIR/modules.dep $MODDIR/modules.alias | wc -l)" "$n1"
is "every driver's file is named once" "$(grep -o '^[^:#]*' $MODDIR/modules.dep | sed 's/.*\///' | sort | uniq -d | wc -l)" 0
g "RTL8192SU, RTL8188SU"        0bda 8174 FF/FF/FF r92su
g "RTL8712U"                    0bda 8712 FF/FF/FF r92su
g "AR9271 (TL-WN722N v1)"       0cf3 9271 FF/00/00 ath9k_htc
g "RT5370"                      148f 5370 FF/FF/FF rt2800usb
g "MT7601U"                     148f 7601 FF/FF/FF mt7601u
g "RTL8188CU"                   0bda 8176 FF/FF/FF rtl8xxxu
g "RTL8188EU"                   0bda 8179 FF/FF/FF rtl8xxxu
g "RTL8188FU"                   0bda f179 FF/FF/FF rtl8xxxu
g "RTL8192EU"                   0bda 818b FF/FF/FF rtl8xxxu
g "RTL8723DU"                   0bda d723 FF/FF/FF rtw_8723du
g "RTL8812AU"                   0bda 8812 FF/FF/FF rtw_8812au
g "RTL8821AU"                   0bda 0811 FF/FF/FF rtw_8821au
g "RTL8814AU"                   0bda 8813 FF/FF/FF rtw_8814au
g "RTL8811CU, RTL8821CU"        0bda c811 FF/FF/FF rtw_8821cu
g "RTL8812BU"                   0bda b812 FF/FF/FF rtw_8822bu
g "RTL8812CU"                   0bda c812 FF/FF/FF rtw_8822cu
g "MT7610U"                     0e8d 7610 FF/FF/FF mt76x0u
g "MT7612U"                     0e8d 7612 FF/FF/FF mt76x2u
g "RTL8152 Ethernet"            0bda 8152 FF/FF/00 "r8152"
g "AX88772 Ethernet"            0b95 7720 FF/FF/00 asix
g "AX88179 Ethernet"            0b95 1790 FF/FF/00 ax88179_178a
g "LAN7800 Ethernet"            0424 7800 FF/00/FF lan78xx
g "LAN9512 Ethernet"            0424 ec00 FF/00/FF smsc95xx
g "AQC111 5 Gbit Ethernet"      2eca c101 FF/FF/00 aqc111
g "iPhone's network"            05ac 12a8 FF/FD/01 ipheth
g "Android, RNDIS"              18d1 4ee3 E0/01/03 rndis_host
g "Android, NCM"                18d1 4eec 02/0D/00 cdc_ncm
g "an adapter by its kind, ECM" 1234 5678 02/06/00 cdc_ether
g "an RTL-SDR stick: none"      0bda 2838 FF/FF/FF ""
g "a camera: not ours"          1234 5678 0E/01/00 ""
g "a USB stick: none"           0781 5567 08/06/50 ""
for p in 8153 8155 8156 8157; do g "RTL$p Ethernet, not by its kind" 0bda $p FF/FF/00 r8152; done
# RTL8156 in its second configuration: the maker's driver comes before the kind's
driver_for usb:v0BDAp8156d3100dc02dsc00dp00ic02isc0Dip00in00 "$MODDIR/modules.alias"
case " $DRV_ID " in *" r8152 "*) r=yes ;; *) r=no ;; esac; is "RTL8156 as NCM: its own driver" $r yes

# the port: three devices, one of them with a driver already
mkdir -p "$SYSUSB"
LOGS=""; usb_drivers 1; is "DRIVERS= given: nothing by itself" "$MODS" ""
AUTO=1; usb_drivers 1; is "nothing plugged in" "$MODS" ""
dev 1-1 0bda 8174 usb:v0BDAp8174d0200dc00dsc00dp00icFFiscFFipFFin00 "RTL8191S WLAN Adapter"
usb_drivers 2; is "plugged in: its driver" "$MODS" " r92su"
usb_drivers 3; is "only once" "$MODS" " r92su"
dev 1-2 0cf3 9271 usb:v0CF3p9271d0108dcFFdscFFdpFFicFFisc00ip00in00 x; touch "$SYSUSB/1-2/1-2:1.0/driver"
usb_drivers 4; is "one that has a driver is left alone" "$MODS" " r92su"
dev 1-3 0bda 2838 usb:v0BDAp2838d0100dc00dsc00dp00icFFiscFFipFFin00 stick
usb_drivers 5; is "one without a network driver" "$MODS" " r92su"
is "the log" "$LOGS" "|USB 0bda:8174: loaded r92su"
usb_drivers 10; is "the report waits" "$(ls $RUN/adapters 2>/dev/null)" ""
usb_drivers 11; is "and is there after six passes" "$(grep -c '^USB ' $RUN/adapters)" 3
is "it names the device" "$(grep -c '^USB 0bda:8174 .*RTL8191S WLAN Adapter' $RUN/adapters)" 1
is "without a serial number" "$(grep -c -i serial $RUN/adapters)" 0
is "without a MAC address" "$(grep -c '81:92' $RUN/adapters)" 0
is "but with the rest of the line" "$(grep -c 'wlan0: address <MAC>' $RUN/adapters)" 1

# WiFi 6 and the older WiFi drivers: each has its own WiFi stack, one at a time
g "MT7921AU (WiFi 6)"           0e8d 7961 FF/FF/FF mt7921u
g "Netgear A8000 (WiFi 6)"      0846 9060 FF/FF/FF mt7921u
is "it brings its own stack" "$(grep '/mt7921u.ko:' $MODDIR/modules.dep | grep -c 'w6_cfg80211.ko.*\|w6_mac80211.ko.*')" 1
is "and none of the kernel's" "$(grep '/wifi6/' $MODDIR/modules.dep | grep -c '/net/wireless/cfg80211.ko\|/net/mac80211/mac80211.ko')" 0
mv "$SYSUSB" "$RUN/usb-second"; mkdir -p "$SYSUSB" "$SYSNET"
modprobe() { MODS="$MODS $1"; case $1 in     # as the kernel does: the module, and what it needs
    mt7921u) printf '%s\n' "mt7921u 1 0 - Live 0x0" "w6_mac80211 2 1 mt7921u, Live 0x0" "w6_cfg80211 3 2 mt7921u,w6_mac80211, Live 0x0" ;;
    *) printf '%s\n' "$1 1 0 - Live 0x0" "mac80211 2 1 $1, Live 0x0" "cfg80211 3 2 $1,mac80211, Live 0x0" ;; esac >> "$PROCMOD"; }
rmmod() { MODS="$MODS -$1"; grep -q "^$1 " "$PROCMOD" || return 1
  sed -i "/^$1 /d; s/\([ ,]\)$1,/\1/" "$PROCMOD"; sed -i 's/^\([^ ]* [0-9]* [0-9]*\)  */\1 /; s/^\([^ ]* [0-9]* [0-9]*\) Live/\1 - Live/' "$PROCMOD"; }
echo "usbnet 1 0 - Live 0x0" > "$PROCMOD"; MODS=""; USB_SEEN=" "; WIFI_AT=-99; said > /dev/null
A9=usb:v0CF3p9271d0108dcFFdscFFdpFFicFFisc00ip00in00; W6=usb:v0E8Dp7961d0100dcEFdsc02dp01icFFiscFFipFFin03
dev 1-1 0cf3 9271 $A9 AR9271; usb_drivers 100; is "the older stack for an AR9271" "$MODS" " ath9k_htc"
touch "$SYSUSB/1-1/1-1:1.0/driver"
dev 1-2 0e8d 7961 $W6 WiFi6; usb_drivers 101; is "a WiFi 6 stick a moment later: it waits, nothing said" "$MODS$(said)" " ath9k_htc"
mkdir -p "$SYSNET/wlan0/phy80211"; for i in 102 103 104 105 106 107 108 109; do usb_drivers $i; done
is "still waiting, the AR9271 works" "$MODS$(said)" " ath9k_htc"
STACK_WAIT=""; USB_SEEN=" "; usb_drivers 110; is "beside an adapter that works: it says so" "$(said)" "toast USB adapter 0e8d:7961 does not work beside the other WiFi adapter: take that one out|"
usb_drivers 111; usb_drivers 112; is "once" "$MODS$(said)" " ath9k_htc"
mv "$SYSUSB/1-1" "$RUN/away"; mv "$SYSUSB/1-1:1.0" "$RUN/away-l" 2>/dev/null; rm -r "$SYSNET/wlan0"; MODS=""; usb_drivers 113
is "that one taken out: the other stack goes, users first, WiFi 6 comes" "$MODS" " -ath9k_htc -mac80211 -cfg80211 mt7921u"
is "the kernel's list has one stack" "$(cut -d' ' -f1 $PROCMOD | tr '\n' ' ')" "usbnet mt7921u w6_mac80211 w6_cfg80211 "
touch "$SYSUSB/1-2/1-2:1.0/driver"; mkdir -p "$SYSNET/wlan0/phy80211"; usb_drivers 114
mv "$SYSUSB/1-2" "$RUN/away2"; mv "$SYSUSB/1-2:1.0" "$RUN/away2-l" 2>/dev/null; rm -r "$SYSNET/wlan0"; MODS=""; usb_drivers 125
mv "$RUN/away" "$SYSUSB/1-1"; mv "$RUN/away-l" "$SYSUSB/1-1:1.0" 2>/dev/null; rm "$SYSUSB/1-1/1-1:1.0/driver"; usb_drivers 126
is "back to the AR9271: its driver again" "$MODS" " -mt7921u -w6_mac80211 -w6_cfg80211 ath9k_htc"
rm -r "$SYSUSB"; mv "$RUN/usb-second" "$SYSUSB"

# a CD in the port: one of an adapter (what is ejected decides dsomod usb-eject)
said > /dev/null; LOGS=""; cd_check; is "no CD: nothing asked" "$(said)" ""
mkdir -p "$SCSIGEN/sg0/device"; echo 0 > "$SCSIGEN/sg0/device/type"
cd_check; is "a USB stick is no CD" "$(said)" ""
mkdir -p "$SCSIGEN/sg1/device"; echo 5 > "$SCSIGEN/sg1/device/type"
cd_check; cd_check; is "a CD: asked once" "$(said)" "usb-eject|"
rm -r "$SCSIGEN/sg1"; cd_check; is "gone: nothing" "$(said)" ""
mkdir -p "$SCSIGEN/sg1/device"; echo 5 > "$SCSIGEN/sg1/device/type"
cd_check; is "the next one: asked again" "$(said)" "usb-eject|"

# an iPhone: 1. never seen, 2. paired before but its hotspot is off, 3. unplugged
wait_log() { i=0; while [ $i -lt 40 ] && ! grep -q "$1" "$RUN/usbmuxd.log" 2>/dev/null; do i=$((i+1)); sleep 0.1; done; }
LOGS=""; C_DRIVERS=""; apple_check 1; is "no iPhone: no pairing program" "$AP_ON" ""
dev 2-1 05ac 1460 usb:v05ACp1460d0100dc00dsc00dp00ic03isc00ip00in00 "Something else of Apple's"
apple_check 1; is "another Apple device: neither" "$AP_ON" ""
dev 2-2 05ac 12a8 usb:v05ACp12A8d1500dc00dsc00dp00ic06isc01ip01in00 iPhone
C_DRIVERS=asix; apple_check 1; is "DRIVERS= without ipheth: neither" "$AP_ON" ""
C_DRIVERS=""; echo new > "$RUN/phone"; apple_check 2; is "an iPhone: it starts" "$AP_ON" 1
wait_log "trust this"; apple_check 3
is "what to do is said" "$(said)" "toast iPhone: making the keys for the pairing (once), please wait|toast iPhone: unlock it and tap Trust on its screen|"
printf "[1] np_callback: user trusted this com" >> "$RUN/usbmuxd.log"; apple_check 4
echo "puter on device 00001234, pairing now" >> "$RUN/usbmuxd.log"
apple_check 4; is "trusted" "$(said)" "toast iPhone: paired|"
apple_check 11; is "its network has some time to come" "$(said)" ""
apple_check 12; is "then: the hotspot is off" "$(said)" "toast iPhone: turn on Settings > Personal Hotspot > Allow Others to Join|"
apple_check 13; is "said once" "$(said)" ""
is "the phone's number is not in our log" "$(echo "$LOGS" | grep -c 00001234)" 0
p=$(cat "$RUN/usbmuxd.pid"); mv "$SYSUSB/2-2" "$RUN/phone-gone"; apple_check 14
is "unplugged: it stops" "$AP_ON$(ls "$RUN/usbmuxd.pid" 2>/dev/null)" ""
i=0; while grep -q sleep "/proc/$p/cmdline" 2>/dev/null && [ $i -lt 20 ]; do i=$((i+1)); sleep 0.1; done
is "really" "$(grep -q sleep "/proc/$p/cmdline" 2>/dev/null && echo runs)" ""
mv "$RUN/phone-gone" "$SYSUSB/2-2"; echo known > "$RUN/phone"
mkdir -p "$SYSUSB/2-2/2-2:4.2/net/eth0"; echo 1 > "$SYSUSB/2-2/2-2:4.2/net/eth0/carrier"; ln -s ../../../../bus/usb/drivers/ipheth "$SYSUSB/2-2/2-2:4.2/driver"
ln -s "2-2/2-2:4.2" "$SYSUSB/2-2:4.2"
apple_check 20; wait_log success; apple_check 21; apple_check 40; is "paired before, hotspot on: nothing to say" "$(said)" ""
apple_stop; echo dies > "$RUN/phone"; LOGS=""
for i in 1 2 3 4 5 6; do apple_check 5$i; wait 2>/dev/null; done
is "a program that ends at once is started three times" "$(echo "$LOGS" | tr '|' '\n' | grep -c started)" 3
apple_stop
MUXD=/nowhere; apple_check 60; apple_check 61; is "an iPhone without the adapters package" "$(said)" "toast An iPhone needs one more package: dso3kb_dsomod_adapters.upk|"
exit $bad
X
} > $T/t.sh
printf '#!/bin/sh\necho "$*" >> %s/said\n' "$T" > $T/dsomod
cat > $T/muxd <<X
#!/bin/sh
# stands in for dsomod-usbmuxd -v
read -r k < $T/phone
case "\$k" in
  new) echo "[1] Keys for the pairing: being made"; echo "[1] Keys ready"; echo "[1] w: Waiting for user to trust this computer on device 00001234" ;;
  known) echo "[1] Keys for the pairing: there"; echo "[1] w: StartSession success for device 00001234" ;;
  *) exit 1 ;;
esac >&2
exec sleep 60
X
chmod +x $T/dsomod $T/muxd
: > $T/procmod; mkdir -p $T/mod $T/share; cp $M/modules.alias $M/modules.dep $T/mod/
PACK=$PWD/../../build/generated/adapters/usr/share/dsomod-net/adapters
[ -f "$PACK/modules.dep" ] || { echo "drivers: SKIPPED, no staged adapters package (make net-modules)"; exit 0; }
cp ../../build/generated/70-network/usr/share/dsomod-net/adapters.alias $T/share/
PACK=$PACK SHARE=$T/share ADP=$T/share/adapters MODDIR=$T/mod SYSUSB=$T/usb SCSIGEN=$T/scsi SYSNET=$T/net PROCMOD=$T/procmod MUXD=$T/muxd RUN=$T LOG=$T/log $SH $T/t.sh; r=$?
rm -r "$T"
[ $r = 0 ] && echo "drivers: all ok"
exit $r
