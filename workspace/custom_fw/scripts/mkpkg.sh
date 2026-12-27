#!/usr/bin/env bash
# Assemble a UPK package directory and build the .upk
#   mkpkg.sh install|adapters|uninstall|backup|restore|gencal|usbfix|kernel|kernel-fw|kernel-stock
# Reads config.mk values from the environment (exported by the Makefile).
set -euo pipefail
KIND="${1:?install|adapters|uninstall|backup|restore|gencal|usbfix|kernel|kernel-fw|kernel-stock}"

FW="$(cd "$(dirname "$0")/.." && pwd)"          # custom_fw/
WS="$(cd "$FW/.." && pwd)"                       # workspace/
B="$FW/build"
OUTDIR="$FW/out"
DSOMOD_BIN="$B/dsomod/dsomod"
: "${FW_NAME:?}" "${FW_VERSION:?}"
BASE_FW="${BASE_FW:-}"
MODS="${MODS:-}"
BUILD_DATE="$(date +%Y-%m-%d)"

[ -x "$DSOMOD_BIN" ] || { echo "missing $DSOMOD_BIN - run 'make dsomod' first" >&2; exit 1; }

STAGE="$B/pkg_$KIND"
rm -rf "$STAGE"; mkdir -p "$STAGE/package/tools" "$OUTDIR"
P="$STAGE/package"

# Manifest: identical to the official one (the updater checks it)
MANIFEST="$WS/extracted/official/${BASE_FW:-20250418}/package/Manifest.xml"
[ -f "$MANIFEST" ] || MANIFEST="$(ls "$WS"/extracted/official/*/package/Manifest.xml | tail -1)"
cp "$MANIFEST" "$P/Manifest.xml"
cp "$DSOMOD_BIN" "$P/tools/dsomod"
# every package: the lock and the board check (docs/RECOVERY.md B14, B15)
sed "s|@FW_NAME@|$FW_NAME|g" "$FW/templates/pkgcheck.sh" > "$P/tools/pkgcheck.sh"
sh -n "$P/tools/pkgcheck.sh"

subst() {   # template -> do_update.sh
  sed -e "s|@FW_NAME@|$FW_NAME|g" -e "s|@FW_VERSION@|$FW_VERSION|g" \
      -e "s|@BASE_FW@|${BASE_FW:-none}|g" -e "s|@MODS@|$MODS|g" \
      -e "s|@BUILD_DATE@|$BUILD_DATE|g" -e "s|@KDESC@|${KDESC:-network kernel}|g" \
      -e "s|@KREC@|${KREC:-net}|g" "$1" > "$P/do_update.sh"
  chmod 755 "$P/do_update.sh"
}

case "$KIND" in
install)
  subst "$FW/templates/do_update_install.sh"
  # ---- official base, run with its own do_update.sh (WORKPATH re-pointed)
  if [ -n "$BASE_FW" ]; then
    SRC="$WS/extracted/official/$BASE_FW/package"
    [ -f "$SRC/do_update.sh" ] || { echo "official $BASE_FW not extracted (run tools/extract_all.sh)" >&2; exit 1; }
    if grep -q 'backup.tar.gz' "$SRC/do_update.sh"; then
      echo "BASE_FW=$BASE_FW is a full /dso backup image, not a regular official update - refusing" >&2; exit 1
    fi
    mkdir -p "$P/official"
    cp -a "$SRC" "$P/official/package"
    rm -f "$P/official/package/.upk_info"
    sed -i 's|^WORKPATH=/dso/var/run$|WORKPATH=/dso/var/run/package/official|' "$P/official/package/do_update.sh"
    grep -q '^WORKPATH=/dso/var/run/package/official$' "$P/official/package/do_update.sh" \
      || { echo "could not re-point WORKPATH in official do_update.sh" >&2; exit 1; }
    # its files go in through dsomod-switch (staged, then renamed), not its cp
    python3 -I "$FW/scripts/official_files.py" "$P/official/package" > "$P/official/files.list"
    echo "[ok] official $BASE_FW: $(wc -l < "$P/official/files.list") files"
  fi
  # the switch tool and its boot finisher, used before 60-dsomod is in place
  cp "$FW/mods/60-dsomod/rootfs/usr/sbin/dsomod-switch" "$FW/mods/60-dsomod/rootfs/etc/init.d/S03dsomod-switch.sh" "$P/tools/"
  # ---- mods
  for m in $MODS; do
    SRC="$FW/mods/$m"; DST="$P/mods/$m"
    [ -d "$SRC" ] || { echo "unknown mod: $m" >&2; exit 1; }
    mkdir -p "$DST"
    cp "$SRC"/*.sh "$SRC/mod.conf" "$DST/" 2>/dev/null || true
    ROOT="$B/rootfs_$m"; rm -rf "$ROOT"; mkdir -p "$ROOT"
    [ -d "$SRC/rootfs" ] && cp -a "$SRC/rootfs/." "$ROOT/"
    [ -d "$B/generated/$m" ] && cp -a "$B/generated/$m/." "$ROOT/"
    if [ -n "$(ls -A "$ROOT")" ]; then
      find "$ROOT" -path '*/init.d/*' -type f -exec chmod 755 {} +
      # files/links only: never touch permissions of existing dirs on the scope
      (cd "$ROOT" && find . ! -type d -print0 | sort -z | \
        tar --owner=0 --group=0 --numeric-owner --no-recursion --null -T - -cf "$DST/rootfs.tar")
    fi
  done
  # Everything but the script goes into one packed file: the updater has the .upk,
  # its tar and the unpacked folder on the flash at once. xz as BusyBox reads it
  # (CRC32, no filters). The order matters twice: tools/dsomod is also in
  # mods/60-dsomod, and the 8 MiB window sees that only while the two are close
  # together; payload.end is last and tells that the unpacking came to its end.
  : > "$P/payload.end"
  parts=(mods tools payload.end); [ -d "$P/official" ] && parts=(official "${parts[@]}")
  (cd "$P" && tar --owner=0 --group=0 --numeric-owner -cf - "${parts[@]}") \
    | xz --check=crc32 --lzma2=preset=9e,dict=8MiB > "$B/payload.tar.xz"
  # the round trip, before the tree goes
  rm -rf "$B/verify_payload"; mkdir -p "$B/verify_payload"
  xz -dc "$B/payload.tar.xz" | tar -xf - -C "$B/verify_payload"
  for d in official mods tools payload.end; do [ ! -e "$P/$d" ] || diff -r "$P/$d" "$B/verify_payload/$d"; done
  echo "[ok] contents: $(du -sk "$P" | cut -f1) KB, packed $(($(stat -c %s "$B/payload.tar.xz") / 1024)) KB"
  rm -rf "$B/verify_payload" "$P/official" "$P/mods" "$P/tools" "$P/payload.end"
  mv "$B/payload.tar.xz" "$P/payload.tar.xz"
  sed -i "s|@PAYLOAD_MD5@|$(md5sum < "$P/payload.tar.xz" | cut -c1-32)|" "$P/do_update.sh"
  NAME="dso3kb_${FW_NAME}_${FW_VERSION}"
  ;;
adapters)
  # drivers for more network adapters, firmware, the iPhone program: files next
  # to the main package's, which must be installed (its dsomod is used here)
  G="$B/generated/adapters"
  [ -f "$G/usr/share/dsomod-net/adapters/modules.dep" ] || { echo "adapters not staged: run 'make net-modules'" >&2; exit 1; }
  subst "$FW/templates/do_update_adapters.sh"
  rm "$P/tools/dsomod"
  cp "$FW/mods/60-dsomod/rootfs/usr/sbin/dsomod-switch" "$P/tools/"
  cp "$FW/templates/adapters_uninstall.sh" "$P/tools/adapters.uninstall"
  sh -n "$P/tools/adapters.uninstall"
  mkdir -p "$P/rootfs"; cp -a "$G/." "$P/rootfs/"
  echo "$FW_VERSION ($BUILD_DATE)" > "$P/rootfs/usr/share/dsomod-net/adapters/version"
  : > "$P/payload.end"
  (cd "$P" && find rootfs tools payload.end ! -type d | LC_ALL=C sort | grep -v payload.end > ../list
   echo payload.end >> ../list
   tar --owner=0 --group=0 --numeric-owner --no-recursion -T ../list -cf - | xz --check=crc32 --lzma2=preset=9e,dict=8MiB > "$B/payload.tar.xz")
  echo "[ok] contents: $(du -sk "$P" | cut -f1) KB, packed $(($(stat -c %s "$B/payload.tar.xz") / 1024)) KB"
  rm -rf "$P/rootfs" "$P/tools" "$P/payload.end" "$STAGE/list"
  mv "$B/payload.tar.xz" "$P/payload.tar.xz"
  sed -i "s|@PAYLOAD_MD5@|$(md5sum < "$P/payload.tar.xz" | cut -c1-32)|" "$P/do_update.sh"
  NAME="dso3kb_${FW_NAME}_adapters"
  ;;
uninstall)
  subst "$FW/templates/do_update_uninstall.sh"
  NAME="dso3kb_${FW_NAME}_uninstall"
  ;;
backup)
  subst "$FW/templates/do_update_backup.sh"
  cp "$FW/mods/60-dsomod/rootfs/usr/share/dsomod/backup.sh" "$P/tools/backup.sh"
  NAME="dso3kb_${FW_NAME}_backup"
  ;;
restore)
  subst "$FW/templates/do_update_restore.sh"
  cp "$FW/mods/60-dsomod/rootfs/usr/share/dsomod/restore.sh" "$P/tools/restore.sh"
  # its files go in through the same switch as the main package's (B17)
  cp "$FW/mods/60-dsomod/rootfs/usr/sbin/dsomod-switch" "$P/tools/dsomod-switch"
  sh -n "$P/tools/restore.sh"
  NAME="dso3kb_${FW_NAME}_restore"
  ;;
usbfix)
  # the narrow USB fix: only /dso/app/Square_cusp.tmp, saved first, undoable
  subst "$FW/templates/do_update_usbfix.sh"
  cp "$FW/templates/usbfix.sh" "$P/tools/usbfix.sh"
  sh -n "$P/tools/usbfix.sh"
  NAME="dso3kb_${FW_NAME}_usbfix"
  ;;
gencal)
  subst "$FW/templates/do_update_gencal.sh"
  cp "$FW/mods/60-dsomod/rootfs/usr/share/dsomod/gencal.sh" "$P/tools/gencal.sh"
  sh -n "$P/tools/gencal.sh"
  NAME="dso3kb_${FW_NAME}_gencal"
  ;;
kernel|kernel-fw|kernel-stock)
  # kernel partition packages. The image is checked here too (CRC, name,
  # U-Boot's 3 MiB read limit); the scope's flasher repeats every check.
  if [ "$KIND" != kernel-stock ]; then
    OUTK=out-net; NAME="dso3kb_${FW_NAME}_kernel_net"; SUFFIX=+net
    if [ "$KIND" = kernel-fw ]; then
      # the firewall kernel: its own module set and files come along
      # (kernel/stage_modules.sh fw), installed before the kernel is written
      OUTK=out-fw; NAME="dso3kb_${FW_NAME}_kernel_fw"; SUFFIX=+fw
      export KDESC="firewall kernel" KREC=fw
      G="$B/generated/kernel-fw"
      [ -f "$G/usr/share/dsomod-fw/uImage.sha256" ] || { echo "firewall kernel modules not staged: run 'make kernel-fw'" >&2; exit 1; }
      [ "$(sha256sum "$FW/kernel/build/out-fw/arch/arm/boot/uImage" | cut -d' ' -f1)" = "$(cat "$G/usr/share/dsomod-fw/uImage.sha256")" ] \
        || { echo "the staged modules are from another firewall kernel build: run 'make kernel-fw'" >&2; exit 1; }
      cmp -s "$G/etc/init.d/S01kmodset.sh" "$FW/mods/70-network/rootfs/etc/init.d/S01kmodset.sh" \
        || { echo "staged S01kmodset.sh differs from 70-network's: run 'make kernel-fw'" >&2; exit 1; }
      mkdir -p "$P/rootfs"; cp -a "$G/." "$P/rootfs/"
      (cd "$P/rootfs" && find . -type f | sort | xargs md5sum) > "$P/rootfs.md5"
    fi
    subst "$FW/templates/do_update_kernel.sh"
    IMG="$FW/kernel/build/$OUTK/arch/arm/boot/uImage"; DSTN=uImage
    [ -f "$IMG" ] || { echo "kernel not built: run 'make kernel' or 'make kernel-fw'" >&2; exit 1; }
    LC_ALL=C grep -qa "Linux-5.2.0-licheepi-nano$SUFFIX" "$IMG" || { echo "$IMG is not named ...$SUFFIX" >&2; exit 1; }
    # every SPI NAND Hantek's newest kernel (#156) knows must be in ours too, or
    # the scope cannot mount its rootfs (kernel/patches/0001, docs/NETWORK.md)
    for chip in GD5F1GQ4xA GD5F2GQ4xA GD5F4GQ4xA GD5F1GQ4UExxG GD5F1GQ5UExxG W25N01GV \
                MX35LF1GE4AB MX35LF2GE4AB MT29F2G01ABAGD TC58CVG0S3 TC58CVG1S3 TC58CVG2S0 \
                TC58CYG0S3 TC58CYG1S3 TC58CYG2S0; do
      LC_ALL=C grep -qa "$chip" "$FW/kernel/build/$OUTK/vmlinux" \
        || { echo "network kernel lacks SPI NAND $chip - it would not boot on scopes with that chip" >&2; exit 1; }
    done
  else
    subst "$FW/templates/do_update_kernel_stock.sh"
    # last-resort image (the package prefers the scope's own saved kernel):
    # Hantek's #156 knows every NAND the scopes use; #127 (platform-tools)
    # cannot read the GD5F1GQ5UExxG of newer scopes and would not boot there
    IMG="$WS/extracted/dumps/hantek-kernel-156/uImage"; DSTN=stock.uImage; NAME="dso3kb_${FW_NAME}_kernel_stock"
    [ -f "$IMG" ] || { echo "missing $IMG (Hantek kernel #156, see docs/NETWORK.md)" >&2; exit 1; }
  fi
  python3 - "$IMG" "$KIND" <<'PY'
import struct, sys, zlib
d = open(sys.argv[1], 'rb').read()
m, hc, t, size, load, ep, dc, os_, arch, typ, comp = struct.unpack('>IIIIIIIBBBB', d[:32])
name = d[32:64].split(b'\0')[0].decode()
h = bytearray(d[:64]); h[4:8] = b'\0' * 4
ok = (m == 0x27051956 and zlib.crc32(bytes(h)) & 0xffffffff == hc and zlib.crc32(d[64:64 + size]) & 0xffffffff == dc
      and (os_, arch, typ, comp) == (5, 2, 2, 0) and load == ep == 0x80008000 and size + 64 <= 0x300000
      and name.startswith('Linux-5.2.0-licheepi-nano') and (('+' in name) == (sys.argv[2] != 'kernel-stock')))
print(f"[{'ok' if ok else 'BAD'}] {name}: {size + 64} bytes (U-Boot limit 3145728)")
sys.exit(0 if ok else 1)
PY
  mkdir -p "$P/kernel"; cp "$IMG" "$P/kernel/$DSTN"
  ;;
*) echo "unknown kind $KIND" >&2; exit 1 ;;
esac

sh -n "$P/do_update.sh"                     # syntax check
"$WS/tools/upk_build.sh" "$STAGE" "$OUTDIR/$NAME.upk"
# round-trip check: the upk must extract back to the same tree
CHK="$B/verify_$KIND"; rm -rf "$CHK"
"$WS/tools/upk_extract.sh" "$OUTDIR/$NAME.upk" "$CHK" >/dev/null
diff -r "$P" "$CHK/package" >/dev/null && echo "[ok] verified $NAME.upk"
rm -rf "$CHK"
