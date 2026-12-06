#!/usr/bin/env bash
# Hantek DSO2x1x (dso3kb) UPK extractor
#
# UPK format:  gpg symmetric (AES, pass "dso3000c")
#                └─ tar.gz
#                     └─ dso3kb.upk.tar
#                          └─ package/ (Manifest.xml, do_update.sh, payload...)
#
# Usage: upk_extract.sh <file.upk> <output_dir>
#   output_dir/package/...   extracted payload
#   output_dir/.upk_info     metadata (md5, source name, layer info)
set -euo pipefail

PASS="${UPK_PASS:-dso3000c}"
UPK="${1:?usage: upk_extract.sh <file.upk> <out_dir>}"
OUT="${2:?usage: upk_extract.sh <file.upk> <out_dir>}"

[ -f "$UPK" ] || { echo "not found: $UPK" >&2; exit 1; }
UPK="$(realpath "$UPK")"
mkdir -p "$OUT"
OUT="$(realpath "$OUT")"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

gpg --batch --yes --quiet --pinentry-mode loopback --passphrase "$PASS" \
    --output "$TMP/layer1" --decrypt "$UPK" 2>"$TMP/gpg.log" || {
  cat "$TMP/gpg.log" >&2; exit 2; }

# layer1 is normally tar.gz containing dso3kb.upk.tar.
# Some community packages are plain tar or have the package dir directly.
mkdir -p "$TMP/l2"
case "$(file -b "$TMP/layer1")" in
  gzip*)     tar -xzf "$TMP/layer1" -C "$TMP/l2" ;;
  *tar*)     tar -xf  "$TMP/layer1" -C "$TMP/l2" ;;
  *) echo "unknown inner format: $(file -b "$TMP/layer1")" >&2; exit 3 ;;
esac

if [ -f "$TMP/l2/dso3kb.upk.tar" ]; then
  tar -xf "$TMP/l2/dso3kb.upk.tar" -C "$OUT"
  LAYOUT="gpg>tar.gz>dso3kb.upk.tar"
else
  cp -a "$TMP/l2/." "$OUT/"
  LAYOUT="gpg>tar(.gz) (no inner dso3kb.upk.tar)"
fi

{
  echo "source=$(basename "$UPK")"
  echo "md5=$(md5sum "$UPK" | cut -d' ' -f1)"
  echo "size=$(stat -c %s "$UPK")"
  echo "layout=$LAYOUT"
  echo "extracted=$(date -Iseconds)"
} > "$OUT/.upk_info"

echo "[ok] $(basename "$UPK") -> $OUT ($LAYOUT)"
