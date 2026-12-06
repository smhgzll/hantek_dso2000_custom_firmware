#!/usr/bin/env bash
# Hantek DSO2x1x (dso3kb) UPK builder - inverse of upk_extract.sh
#
# Usage: upk_build.sh <dir_containing_package/> <output.upk>
# The directory must contain "package/Manifest.xml" and "package/do_update.sh".
# The scope's updater requires the file name to start with "dso3kb_" and end in ".upk".
set -euo pipefail

PASS="${UPK_PASS:-dso3000c}"
SRC="${1:?usage: upk_build.sh <src_dir> <out.upk>}"
OUT="${2:?usage: upk_build.sh <src_dir> <out.upk>}"

[ -f "$SRC/package/Manifest.xml" ] || { echo "missing $SRC/package/Manifest.xml" >&2; exit 1; }
[ -f "$SRC/package/do_update.sh" ] || { echo "missing $SRC/package/do_update.sh" >&2; exit 1; }
case "$(basename "$OUT")" in dso3kb_*.upk) ;; *) echo "warning: scope expects name dso3kb_*.upk" >&2 ;; esac

SRC="$(realpath "$SRC")"
mkdir -p "$(dirname "$OUT")"
OUT="$(realpath "$OUT")"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

chmod +x "$SRC/package/do_update.sh"
# owner root, deterministic order; busybox tar on the scope handles ustar/gnu
tar --owner=0 --group=0 --numeric-owner --sort=name -C "$SRC" -cf "$TMP/dso3kb.upk.tar" package
tar --owner=0 --group=0 --numeric-owner -C "$TMP" -czf "$TMP/inner.tar.gz" dso3kb.upk.tar
rm -f "$OUT"
gpg --batch --yes --quiet --pinentry-mode loopback --passphrase "$PASS" \
    --cipher-algo AES --s2k-mode 3 --s2k-digest-algo SHA1 --s2k-count 65536 \
    --compress-algo none --force-mdc --set-filename dso3kb.upk.tar.gz \
    --symmetric --output "$OUT" "$TMP/inner.tar.gz"
# Packet layout now matches the official Hantek UPKs:
#   symkey v4, AES128-CFB, S2K iterated+salted SHA1, MDC, no AEAD, no compression

echo "[ok] built $OUT ($(stat -c %s "$OUT") bytes, md5 $(md5sum "$OUT" | cut -d' ' -f1))"
