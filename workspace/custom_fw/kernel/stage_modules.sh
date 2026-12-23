#!/usr/bin/env bash
# Stage the network kernel's modules + firmware for the 70-network mod.
# Runs in dsomod-env after "./build.sh net".
#   ./stage_modules.sh [net]  the 70-network mod's set:
#   -> ../build/generated/70-network/lib/modules/<kver>/...  (+ modules.dep, depmod)
#   -> ../build/generated/70-network/lib/firmware/ath9k_htc/htc_9271-1.4.0.fw
#   -> ../build/generated/70-network/lib/firmware/rt2870.bin
#   -> ../build/generated/70-network/lib/firmware/rtlwifi/*.bin, mt7601u.bin
#   -> ../build/generated/70-network/lib/firmware/regulatory.db(.p7s)
#   ./stage_modules.sh fw     the firewall kernel's own set, after "./build.sh fw",
#                             for its package (dso3kb_dsomod_kernel_fw.upk):
#   -> ../build/generated/kernel-fw/lib/modules/dsomod-fw/<kver>/...
#   -> ../build/generated/kernel-fw/lib/firmware/rtlwifi/rtl8188eufw.bin
#   -> ../build/generated/kernel-fw/etc/init.d/S01kmodset.sh (70-network's copy;
#      another in usr/share/dsomod-fw, which the uninstall package puts back)
#   The other firmware files come with the 70-network mod.
set -euo pipefail
cd "$(dirname "$0")"
FLAVOR=${1:-net}
case "$FLAVOR" in
  net) O=build/out-net; GEN=../build/generated/70-network; SET="" ;;
  fw)  O=build/out-fw;  GEN=../build/generated/kernel-fw;  SET=dsomod-fw/ ;;
  *) echo "usage: stage_modules.sh [net|fw]" >&2; exit 1 ;;
esac
[ -f "$O/arch/arm/boot/uImage" ] || { echo "$FLAVOR kernel not built: run 'kernel/build.sh $FLAVOR'" >&2; exit 1; }
KVER=$(cat "$O/include/config/kernel.release")

# Shipped drivers. Only what is useful on the front USB port; everything else
# stays in the kernel build. WiFi: ath9k_htc (AR9271, TL-WN722N v1, open
# firmware) and rt2800usb (Ralink RT5370 etc., rt2870.bin, Ralink's binary
# licence allows redistribution). rtl8xxxu (RTL8188CU/8192CU/8192EU/8723AU/
# 8723BU) and mt7601u (MT7601U) are packaged too, firmware from linux-firmware
# 20241210, but they are not tested with real hardware (docs/NETWORK.md).
WANT="cfg80211 mac80211 ath ath9k_hw ath9k_common ath9k_htc
      crc-ccitt rt2x00lib rt2x00usb rt2800lib rt2800usb rtl8xxxu mt7601u
      mii usbnet asix ax88179_178a r8152 cdc_ether libphy
      uvcvideo dsomod_usbfifo dsomod_ring dsomod_usbhub"
# the firewall kernel (fw.config): the packet filter's modules (iptables loads
# the rest by itself) and the RTL8188EU(S) driver
[ "$FLAVOR" = fw ] && WANT="$WANT x_tables ip_tables iptable_filter nf_conntrack
      xt_conntrack xt_state xt_tcpudp xt_multiport xt_limit xt_recent xt_iprange
      xt_comment xt_LOG nf_log_ipv4 ipt_REJECT r8188eu crc32c_generic"
# crc32c_generic: libcrc32c (nf_conntrack) asks for the crc32c hash by name
# (modules.softdep), which no symbol dependency brings along

TMP=build/modstage; rm -rf "$TMP"
make -C build/linux O="$PWD/$O" ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- -s \
     INSTALL_MOD_PATH="$PWD/$TMP" INSTALL_MOD_STRIP=1 DEPMOD=/bin/true modules_install
M="$TMP/lib/modules/$KVER"
# the USB camera's drivers, built beside this kernel (build_cam.sh)
[ -f "build/cam-$FLAVOR/uvcvideo.ko" ] || ./build_cam.sh "$FLAVOR"
mkdir -p "$M/kernel/drivers/media"
cp "build/cam-$FLAVOR"/*.ko "$M/kernel/drivers/media/"
# the receiver's short reads (build_ring.sh)
[ -f "build/ring-$FLAVOR/dsomod_ring.ko" ] || ./build_ring.sh "$FLAVOR"
mkdir -p "$M/kernel/drivers/spi"
cp "build/ring-$FLAVOR"/*.ko "$M/kernel/drivers/spi/"
# room for a hub at the USB port (build_hub.sh)
[ -f "build/hub-$FLAVOR/dsomod_usbhub.ko" ] || ./build_hub.sh "$FLAVOR"
mkdir -p "$M/kernel/drivers/usb"
cp "build/hub-$FLAVOR"/*.ko "$M/kernel/drivers/usb/"

# Dependencies come from the whole build's modules.dep: depmod run on the
# shipped subset alone just leaves out a module that is not there (rfkill
# under cfg80211 was lost that way), so the list is closed here.
/sbin/depmod -b "$PWD/$TMP" "$KVER" 2>&1 | grep -v modules.builtin.modinfo || true
SHIP=""
for w in $WANT; do
  f=$(find "$M/kernel" -name "$w.ko" | head -1)
  [ -n "$f" ] || { echo "module $w not built" >&2; exit 1; }
  rel=${f#$M/}
  SHIP="$SHIP $rel $(grep "^$rel:" "$M/modules.dep" | sed 's/^[^:]*://')"
done
rm -rf "$GEN"; D="$GEN/lib/modules/$KVER"; mkdir -p "$D"
for rel in $(echo $SHIP | tr ' ' '\n' | sort -u); do
  mkdir -p "$D/$(dirname "$rel")"; cp "$M/$rel" "$D/$rel"
done
cp "$M/modules.order" "$M/modules.builtin" "$D/" 2>/dev/null || true
# -e -F: every symbol a shipped module needs must be in the kernel or in
# another shipped module
unres=$(/sbin/depmod -e -F "$O/System.map" -b "$GEN" "$KVER" 2>&1 | grep -v modules.builtin.modinfo || true)
[ -z "$unres" ] || { echo "unresolved symbols in shipped modules:" >&2; echo "$unres" >&2; exit 1; }

if [ "$FLAVOR" = fw ]; then
  # the set's own place: S01kmodset.sh mounts it over /lib/modules/<kver>
  # while the firewall kernel runs (modules.dep's paths are relative)
  mkdir -p "$GEN/lib/modules/$SET"; mv "$D" "$GEN/lib/modules/$SET$KVER"; D="$GEN/lib/modules/$SET$KVER"
  # RTL8188EU(S): r8188eu asks for rtlwifi/rtl8188eufw.bin (linux-firmware,
  # LICENCE.rtlwifi_firmware.txt, like the rtl8xxxu files 70-network ships)
  mkdir -p "$GEN/lib/firmware/rtlwifi" "$GEN/usr/share/dsomod-fw" "$GEN/etc/init.d"
  cp dl/firmware/rtlwifi/rtl8188eufw.bin "$GEN/lib/firmware/rtlwifi/"
  cp dl/firmware/LICENCE.rtlwifi_firmware.txt "$GEN/usr/share/dsomod-fw/"
  cp ../mods/70-network/rootfs/etc/init.d/S01kmodset.sh "$GEN/etc/init.d/"
  cp ../mods/70-network/rootfs/etc/init.d/S01kmodset.sh "$GEN/usr/share/dsomod-fw/"   # uninstall keeps it
  echo "$KVER" > "$GEN/usr/share/dsomod-fw/kernel_release"
  sha256sum "$O/arch/arm/boot/uImage" | cut -d' ' -f1 > "$GEN/usr/share/dsomod-fw/uImage.sha256"
  rm -rf "$TMP"
  echo "[fw] staged for $KVER: $(find "$D" -name '*.ko' | wc -l) modules, $(du -sh "$GEN" | cut -f1)"
  grep -E '^kernel/.*(iptable_filter|xt_conntrack|r8188eu|ath9k_htc)\.ko:' "$D/modules.dep"
  exit 0
fi

mkdir -p "$GEN/lib/firmware/ath9k_htc"
cp dl/firmware/ath9k_htc/htc_9271-1.4.0.fw "$GEN/lib/firmware/ath9k_htc/"
cp dl/firmware/rt2870.bin "$GEN/lib/firmware/"
# rtl8xxxu asks for rtlwifi/rtl8723bu_bt.bin too, but linux-firmware has never
# had it (8723BU with Bluetooth); every other name it asks for is here
mkdir -p "$GEN/lib/firmware/rtlwifi"
for f in dl/firmware/rtlwifi/*.bin; do        # rtl8188eufw.bin: the firewall kernel's
  [ "${f##*/}" = rtl8188eufw.bin ] || cp "$f" "$GEN/lib/firmware/rtlwifi/"
done
cp dl/firmware/mt7601u.bin "$GEN/lib/firmware/"
# wireless-regdb (ISC): country channel/power rules for cfg80211. Signed with
# the key the kernel trusts (CONFIG_CFG80211_REQUIRE_SIGNED_REGDB), so the
# .p7s must come with it. Without it cfg80211 stays on the world domain.
cp dl/firmware/regulatory.db dl/firmware/regulatory.db.p7s "$GEN/lib/firmware/"
mkdir -p "$GEN/usr/share/dsomod-net"
cp dl/firmware/LICENCE.open-ath9k-htc-firmware dl/firmware/LICENCE.ralink-firmware.txt \
   dl/firmware/LICENSE.wireless-regdb dl/firmware/LICENCE.rtlwifi_firmware.txt \
   dl/firmware/LICENCE.ralink_a_mediatek_company_firmware \
   "$GEN/usr/share/dsomod-net/"
echo "$KVER" > "$GEN/usr/share/dsomod-net/kernel_release"
rm -rf "$TMP"
echo "[net] staged for $KVER: $(find "$D" -name '*.ko' | wc -l) modules, $(du -sh "$GEN" | cut -f1)"
grep -E '^kernel/.*(ath9k_htc|rt2800usb|rtl8xxxu|mt7601u|usbnet|asix)\.ko:' "$D/modules.dep"
