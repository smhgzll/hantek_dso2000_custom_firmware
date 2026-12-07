#!/usr/bin/env bash
# Stage the network kernel's modules + firmware for the 70-network mod.
# Runs in dsomod-env after "./build.sh net".
#   -> ../build/generated/70-network/lib/modules/<kver>/...  (+ modules.dep, depmod)
#   -> ../build/generated/70-network/lib/firmware/ath9k_htc/htc_9271-1.4.0.fw
#   -> ../build/generated/70-network/lib/firmware/rt2870.bin
#   -> ../build/generated/70-network/lib/firmware/rtlwifi/*.bin, mt7601u.bin
#   -> ../build/generated/70-network/lib/firmware/regulatory.db(.p7s)
set -euo pipefail
cd "$(dirname "$0")"
O=build/out-net
GEN=../build/generated/70-network
[ -f "$O/arch/arm/boot/uImage" ] || { echo "net kernel not built: run 'make kernel' (kernel/build.sh net)" >&2; exit 1; }
KVER=$(cat "$O/include/config/kernel.release")

# Shipped drivers. Only what is useful on the front USB port; everything else
# stays in the kernel build. WiFi: ath9k_htc (AR9271, TL-WN722N v1, open
# firmware) and rt2800usb (Ralink RT5370 etc., rt2870.bin, Ralink's binary
# licence allows redistribution). rtl8xxxu (RTL8188CU/8192CU/8192EU/8723AU/
# 8723BU) and mt7601u (MT7601U) are packaged too, firmware from linux-firmware
# 20241210, but they are not tested with real hardware (docs/NETWORK.md).
WANT="cfg80211 mac80211 ath ath9k_hw ath9k_common ath9k_htc
      crc-ccitt rt2x00lib rt2x00usb rt2800lib rt2800usb rtl8xxxu mt7601u
      mii usbnet asix ax88179_178a r8152 cdc_ether libphy"

TMP=build/modstage; rm -rf "$TMP"
make -C build/linux O="$PWD/$O" ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- -s \
     INSTALL_MOD_PATH="$PWD/$TMP" INSTALL_MOD_STRIP=1 DEPMOD=/bin/true modules_install
M="$TMP/lib/modules/$KVER"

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

mkdir -p "$GEN/lib/firmware/ath9k_htc"
cp dl/firmware/ath9k_htc/htc_9271-1.4.0.fw "$GEN/lib/firmware/ath9k_htc/"
cp dl/firmware/rt2870.bin "$GEN/lib/firmware/"
# rtl8xxxu asks for rtlwifi/rtl8723bu_bt.bin too, but linux-firmware has never
# had it (8723BU with Bluetooth); every other name it asks for is here
mkdir -p "$GEN/lib/firmware/rtlwifi"
cp dl/firmware/rtlwifi/*.bin "$GEN/lib/firmware/rtlwifi/"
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
