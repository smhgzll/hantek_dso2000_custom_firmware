#!/bin/sh
# run.sh OUTDIR [FILES]: the picture decoder (mjpeg.c) against Pillow's, on
# made-up and damaged pictures (FILES: more JPEGs or a camera's .mjpg stream),
# then the camera's screen in every theme of the 60-dsomod mod as pictures
# into OUTDIR/THEME (PPM, and PNG when ImageMagick is there). Look at them by
# eye; keep them out of the repository.
set -e
OUT=${1:?usage: run.sh OUTDIR [FILES]}
shift
T=$(cd "$(dirname "$0")/../.." && pwd)
S=$T/src/dsomod
H=$T/tests/cam
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
ROOT=$OUT/root
mkdir -p "$ROOT/etc/dsomod/themes" "$ROOT/usr/share/dsomod/themes"
cp "$T"/mods/60-dsomod/rootfs/usr/share/dsomod/themes/*.theme "$ROOT/usr/share/dsomod/themes/"
cc -O2 -Wall -Wextra -fsanitize=undefined -fsanitize-undefined-trap-on-error -I"$S" -o "$OUT/mjpeg_dec" "$H/mjpeg_dec.c" "$S/mjpeg.c"
python3 "$H/test_mjpeg.py" "$OUT/mjpeg_dec" "$@"
cc -O2 -Wall -Wextra -D_GNU_SOURCE -Wno-unused-parameter -Wno-missing-field-initializers -I"$S" \
  -DUI_THEME_ROOT="\"$ROOT\"" -o "$OUT/ui_render" "$H/ui_render.c" "$S/cam_ui.c" \
  "$S/meter_ui.c" "$S/mcalc.c" "$S/mpart.c" "$S/fb.c" "$S/mouse.c" "$S/uitheme.c" "$S/conf.c" "$S/brand.c" -lm
for t in $(cd "$ROOT/usr/share/dsomod/themes" && ls *.theme | sed 's/\.theme$//'); do
  echo "THEME=$t" > "$ROOT/etc/dsomod/theme.conf"
  mkdir -p "$OUT/$t"
  "$OUT/ui_render" "$OUT/$t"
  if command -v magick >/dev/null 2>&1; then
    for f in "$OUT/$t"/*.ppm; do magick "$f" "${f%.ppm}.png"; done
  fi
  echo "$t: $(ls "$OUT/$t"/*.ppm | wc -l) screens"
done
