#!/usr/bin/env bash
# Extract every official firmware UPK and every mod UPK in the project into
# workspace/extracted/. Duplicates (same md5) are extracted only once.
# Re-runnable: already extracted targets are skipped unless FORCE=1.
set -uo pipefail

ROOT="$(realpath "$(dirname "$0")/../..")"     # project root
WS="$ROOT/workspace"
EX="$WS/extracted"
X="$WS/tools/upk_extract.sh"
declare -A SEEN

extract() {  # $1=upk  $2=outdir
  local md5; md5=$(md5sum "$1" | cut -d' ' -f1)
  if [ -n "${SEEN[$md5]:-}" ]; then
    echo "[dup] $(basename "$1") == ${SEEN[$md5]}"; return; fi
  SEEN[$md5]="$2"
  if [ -d "$2" ] && [ "${FORCE:-0}" != 1 ]; then echo "[skip] $2"; return; fi
  rm -rf "$2"; "$X" "$1" "$2" || echo "[FAIL] $1"
}

# ---- official firmwares --------------------------------------------------
R="$ROOT/resources"   # downloaded material (see ../README.md, "Klasörler")
for f in "$R"/firmware/*/dso3kb_*.upk \
         "$R/community/Hantek DSO2x1x/Firmware/System updates/"*.upk; do
  [ -f "$f" ] || continue
  n=$(basename "$f" .upk); n=${n#dso3kb_}
  extract "$f" "$EX/official/$n"
done

# ---- community mods ------------------------------------------------------
for d in "$R/community/Mods" "$R/community/Hantek DSO2x1x/Mods"; do
  while IFS= read -r -d '' f; do
    mod=$(basename "$(dirname "$f")")
    n=$(basename "$f" .upk); n=${n#dso3kb_}
    extract "$f" "$EX/mods/$mod/$n"
  done < <(find "$d" -name '*.upk' -print0 | sort -z)
done
echo done
