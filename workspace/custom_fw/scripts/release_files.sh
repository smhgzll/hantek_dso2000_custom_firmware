#!/usr/bin/env bash
# out/SHA256SUMS and out/compatibility.json for the packages in out/
# ("make release"; docs/COMPATIBILITY.md explains the fields).
# Reads config.mk values from the environment (exported by the Makefile).
set -euo pipefail
FW="$(cd "$(dirname "$0")/.." && pwd)"          # custom_fw/
WS="$(cd "$FW/.." && pwd)"                       # workspace/
OUT="$FW/out"
: "${FW_NAME:?}" "${FW_VERSION:?}" "${BASE_FW:?}"

cd "$OUT"
shopt -s nullglob
UPKS=(dso3kb_*.upk)
[ ${#UPKS[@]} -gt 0 ] || { echo "no packages in $OUT - run make first" >&2; exit 1; }
for f in "${UPKS[@]}"; do      # an old version's package would be listed as this one's
  case "$f" in
    dso3kb_${FW_NAME}_${FW_VERSION}.upk|dso3kb_${FW_NAME}_backup.upk|dso3kb_${FW_NAME}_restore.upk|dso3kb_${FW_NAME}_gencal.upk|\
    dso3kb_${FW_NAME}_usbfix.upk|dso3kb_${FW_NAME}_adapters.upk|dso3kb_${FW_NAME}_uninstall.upk|\
    dso3kb_${FW_NAME}_kernel_net.upk|dso3kb_${FW_NAME}_kernel_fw.upk|dso3kb_${FW_NAME}_kernel_stock.upk) ;;
    *) echo "out/$f is not a $FW_VERSION package: move it away first" >&2; exit 1 ;;
  esac
done
sha256sum "${UPKS[@]}" > SHA256SUMS

BASE="$WS/extracted/official/$BASE_FW/package/root"
hash_of() { [ -f "$1" ] && sha256sum "$1" | cut -d' ' -f1 || echo unknown; }
PHOENIX=$(hash_of "$BASE/dso/app/phoenix")
ANOLIS=$(hash_of "$BASE/dso/lib/libanolis.so.0.0.0")

kind_of() {
  case "$1" in
    *_backup.upk) echo backup ;;
    *_gencal.upk) echo "signal generator calibration; writes only what dsomod_gencal.txt on the stick asks for" ;;
    *_restore.upk) echo "restore from a backup; writes only what dsomod_restore.txt on the stick lists" ;;
    *_usbfix.upk) echo "USB fix; changes only what dsomod_usbfix.txt on the stick asks for" ;;
    *_adapters.upk) echo "drivers for more WiFi and Ethernet adapters and the iPhone; needs the install package first" ;;
    *_uninstall.upk) echo uninstall ;;
    *_kernel_net.upk) echo "kernel (network); writes the kernel partition" ;;
    *_kernel_fw.upk) echo "kernel (network with the packet filter) and its modules; writes the kernel partition" ;;
    *_kernel_stock.upk) echo "kernel (stock #156); writes the kernel partition" ;;
    *) echo "install (phoenix $BASE_FW + mods)" ;;
  esac
}

{
  printf '{\n'
  printf '  "name": "%s",\n  "version": "%s",\n' "$FW_NAME" "$FW_VERSION"
  printf '  "family": "dso3kb",\n'
  printf '  "models": ["DSO2C10", "DSO2C15", "DSO2D10", "DSO2D15"],\n'
  printf '  "tested": {\n'
  printf '    "emulator": "suniv QEMU machine hantek-dso2c10",\n'
  printf '    "hardware": "see docs/IMPLEMENTATION_STATUS.md (per feature)"\n'
  printf '  },\n'
  printf '  "phoenix": {"base": "%s", "sha256": "%s"},\n' "$BASE_FW" "$PHOENIX"
  printf '  "libanolis": {"base": "%s", "sha256": "%s"},\n' "$BASE_FW" "$ANOLIS"
  printf '  "kernel": {\n'
  printf '    "main_package": "stock 5.2.0-licheepi-nano (#127 or #156) or the dsomod network kernel",\n'
  printf '    "network": "the dsomod network kernel (dso3kb_%s_kernel_net.upk)",\n' "$FW_NAME"
  printf '    "max_uimage_bytes": 3145728\n'
  printf '  },\n'
  printf '  "mods": "%s",\n' "$(echo ${MODS:-})"
  printf '  "packages": [\n'
  n=${#UPKS[@]}; i=0
  for f in "${UPKS[@]}"; do
    i=$((i + 1))
    printf '    {"file": "%s", "sha256": "%s", "bytes": %s, "kind": "%s"}%s\n' \
      "$f" "$(sha256sum "$f" | cut -d' ' -f1)" "$(stat -c %s "$f")" "$(kind_of "$f")" \
      "$([ $i -lt $n ] && echo , || true)"
  done
  printf '  ]\n}\n'
} > compatibility.json

if command -v python3 >/dev/null; then
  python3 -I -c 'import json,sys; json.load(open(sys.argv[1]))' compatibility.json \
    || { echo "compatibility.json is not valid JSON" >&2; exit 1; }
fi
echo "out/SHA256SUMS, out/compatibility.json:"
cat SHA256SUMS
