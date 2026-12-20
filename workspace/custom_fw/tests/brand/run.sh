#!/bin/sh
# run.sh OUTDIR: host render of the boot splash with dsomod's artwork
# (splash.c, brand.c) for every theme of the 60-dsomod mod into OUTDIR,
# through fb_flush() into a 16 bpp framebuffer like the scope's (PPM, and
# PNG when ImageMagick is there). Fails if the artwork is not drawn.
# Check the pictures by eye; keep them out of the repository.
set -e
OUT=${1:?usage: run.sh OUTDIR}
T=$(cd "$(dirname "$0")/../.." && pwd)
S=$T/src/dsomod
ROOT=$OUT/root
mkdir -p "$OUT" "$ROOT/etc/dsomod/themes" "$ROOT/usr/share/dsomod/themes"
cp "$T"/mods/60-dsomod/rootfs/usr/share/dsomod/themes/*.theme "$ROOT/usr/share/dsomod/themes/"
gcc -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -I"$S" \
  -DUI_THEME_ROOT="\"$ROOT\"" -DDSOMOD_VERSION='"0.9.0"' -o "$OUT/brand_render" \
  "$(dirname "$0")/brand_render.c" "$S/splash.c" "$S/brand.c" "$S/fb.c" "$S/mouse.c" "$S/uitheme.c" "$S/conf.c"
THEMES=$(cd "$ROOT/usr/share/dsomod/themes" && ls *.theme | sed 's/\.theme$//')
"$OUT/brand_render" "$OUT" $THEMES
if command -v magick >/dev/null 2>&1; then
  for f in "$OUT"/*.ppm; do magick "$f" "${f%.ppm}.png"; done
fi
