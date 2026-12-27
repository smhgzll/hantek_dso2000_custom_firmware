#!/bin/bash
# build_wifi6.sh: the WiFi 6 sticks with MediaTek's MT7921AU (mt7921u), run
# inside the image as the other build scripts:
#
#   ./build_wifi6.sh [net|fw]  -> build/wifi6-<flavor>/ko/*.ko
#
# This driver is from 2022 and needs a newer WiFi stack than Linux 5.2 has. The
# kernel project's backports package brings one along: netdrv/wifi6/*.tar.xz is
# backports-6.1.145-1 without the drivers that are not built. Its cfg80211 and
# mac80211 cannot be loaded beside the kernel's own, and must not be mistaken
# for them: they get names of their own (w6_...), and so do its mt76 modules
# (the adapters package has the ones of 5.2 too). dsomod-net changes from one
# stack to the other (wifi_stack).
#
# build/wifi6-<flavor>/test/w6_hwsim.ko: two made-up WiFi adapters on the new
# stack, for the emulator; it is not shipped.
set -e
cd "$(dirname "$0")"
FL=${1:-net}
case "$FL" in net|fw) ;; *) echo "usage: build_wifi6.sh [net|fw]" >&2; exit 1 ;; esac
O=$PWD/build/out-$FL; W=build/wifi6-$FL
[ -f "$O/Module.symvers" ] || { echo "$FL kernel not built: run 'kernel/build.sh $FL'" >&2; exit 1; }
rm -rf "$W"; mkdir -p "$W/ko" "$W/test"
tar -xJf netdrv/wifi6/backports-6.1.145-mt7921u.tar.xz -C "$W"
B=$W/backports
# names of their own
sed -i 's/^cfg80211-/w6_cfg80211-/; s/+= cfg80211\.o/+= w6_cfg80211.o/' "$B/net/wireless/Makefile"
sed -i 's/^mac80211-/w6_mac80211-/; s/+= mac80211\.o/+= w6_mac80211.o/' "$B/net/mac80211/Makefile"
sed -i 's/^compat-/w6_compat-/; s/+= compat\.o/+= w6_compat.o/' "$B/compat/Makefile"
sed -i 's/^mt76-/w6_mt76-/; s/+= mt76\([.-]\)/+= w6_mt76\1/' "$B/drivers/net/wireless/mediatek/mt76/Makefile"
# sticks that Linux learned about later (drivers/net/wireless/mediatek/mt76/mt7921/usb.c in 7.x)
sed -i 's|^\(\t{ USB_DEVICE_AND_INTERFACE_INFO(\)0x0e8d, 0x7961, 0xff, 0xff, 0xff) },|&\
\10x3574, 0x6211, 0xff, 0xff, 0xff) },	/* Comfast CF-952AX */\
\10x0846, 0x9060, 0xff, 0xff, 0xff) },	/* Netgear A8000 */\
\10x0846, 0x9065, 0xff, 0xff, 0xff) },	/* Netgear A7500 */\
\10x35bc, 0x0107, 0xff, 0xff, 0xff) },	/* TP-Link TXE50UH */|' "$B/drivers/net/wireless/mediatek/mt76/mt7921/usb.c"
[ "$(grep -c 'USB_DEVICE_AND_INTERFACE_INFO' "$B/drivers/net/wireless/mediatek/mt76/mt7921/usb.c")" = 5 ] || { echo "the list of sticks did not take the new ones" >&2; exit 1; }
# freeing nothing: fine with the kfree_rcu() of newer kernels, a crash with the
# one of 5.2, whenever an adapter is taken out (the backports do not cover it)
H=$B/backport-include/linux/rcupdate.h
[ "$(tail -n 1 "$H")" = '#endif /* __BACKPORT_LINUX_RCUPDATE_H */' ] || { echo "rcupdate.h is not the one expected" >&2; exit 1; }
sed -i '$d' "$H"
cat >> "$H" <<'EOH'
#undef kfree_rcu
#define kfree_rcu(ptr, rhf) do {						\
		typeof(ptr) ___p = (ptr);					\
		if (___p)							\
			__kfree_rcu(&___p->rhf, offsetof(typeof(*(ptr)), rhf));	\
	} while (0)

#endif /* __BACKPORT_LINUX_RCUPDATE_H */
EOH
mkdir -p "$B/defconfigs"
cat > "$B/defconfigs/scope" <<'EOC'
CPTCFG_CFG80211=m
CPTCFG_CFG80211_DEFAULT_PS=n
CPTCFG_CFG80211_CRDA_SUPPORT=n
CPTCFG_MAC80211=m
CPTCFG_MAC80211_RC_MINSTREL=y
CPTCFG_WLAN=y
CPTCFG_WLAN_VENDOR_MEDIATEK=y
CPTCFG_MT7921U=m
CPTCFG_MAC80211_HWSIM=m
EOC
mk() { make -s -C "$B" ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- KLIB_BUILD="$O" "$@"; }
{ mk defconfig-scope && mk -j"${JOBS:-$(nproc)}" modules; } > "$W/build.log" 2>&1 || { tail -n 30 "$W/build.log" >&2; exit 1; }
if grep -q "undefined!" "$W/build.log"; then grep "undefined!" "$W/build.log" >&2; exit 1; fi
find "$B" -name '*.ko' ! -name 'mac80211_hwsim.ko' -exec cp {} "$W/ko/" \;
cp "$(find "$B" -name mac80211_hwsim.ko)" "$W/test/w6_hwsim.ko"
arm-linux-gnueabi-strip --strip-debug "$W"/ko/*.ko "$W"/test/*.ko
rm -rf "$B"
echo "[$FL] WiFi 6: $(ls "$W"/ko/*.ko | wc -l) modules, $(du -ch "$W"/ko/*.ko | tail -n 1 | cut -f1): $(cd "$W/ko"; ls | tr '\n' ' ')"
