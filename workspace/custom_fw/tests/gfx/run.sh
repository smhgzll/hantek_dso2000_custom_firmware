#!/bin/sh
# run.sh OUTDIR [WHAT]: host render of dsomod's splash / screens for every
# theme of the 60-dsomod mod into OUTDIR (PPM, and PNG when ImageMagick is
# there). Check the pictures by eye; keep them out of the repository.
set -e
OUT=${1:?usage: run.sh OUTDIR [splash]}
WHAT=${2:-splash}
T=$(cd "$(dirname "$0")/../.." && pwd)
S=$T/src/dsomod
ROOT=$OUT/root
mkdir -p "$OUT" "$ROOT/etc/dsomod/themes" "$ROOT/usr/share/dsomod/themes"
cp "$T"/mods/60-dsomod/rootfs/usr/share/dsomod/themes/*.theme "$ROOT/usr/share/dsomod/themes/"
gcc -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -I"$S" \
  -DUI_THEME_ROOT="\"$ROOT\"" -DDSOMOD_VERSION='"0.9.0"' -o "$OUT/gfx_render" \
  "$(dirname "$0")/gfx_render.c" "$S/fb.c" "$S/mouse.c" "$S/uitheme.c" "$S/splash.c" "$S/conf.c"
THEMES=$(cd "$ROOT/usr/share/dsomod/themes" && ls *.theme | sed 's/\.theme$//')
"$OUT/gfx_render" "$OUT" "$WHAT" $THEMES
if command -v magick >/dev/null 2>&1; then
  for f in "$OUT"/"$WHAT"_*.ppm; do magick "$f" "${f%.ppm}.png"; done
fi
