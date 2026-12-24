#!/bin/sh
# run.sh OUTDIR: the screen savers (src/dsomod/saver_draw.c, vg.c) as pictures
# into OUTDIR (PPM, and PNG when ImageMagick is there; look at them by eye and
# keep them out of the repository), with checks that nothing is left behind by
# what moves, and the reading of the weather (weather.c), whole and broken.
set -e
OUT=${1:?usage: run.sh OUTDIR}
T=$(cd "$(dirname "$0")/../.." && pwd)
S=$T/src/dsomod
H=$T/tests/saver
mkdir -p "$OUT/pictures"
OUT=$(cd "$OUT" && pwd)
F="-O2 -Wall -Wextra -D_GNU_SOURCE -Wno-missing-field-initializers -Wno-unused-parameter -fsanitize=undefined -fno-sanitize=shift -fsanitize-undefined-trap-on-error"
F="$F -DWX_TEST -DWX_CONF=\"$OUT/saver.conf\" -DWX_FILE=\"$OUT/weather.json\" -I$S"
cc $F -o "$OUT/weather_test" "$H/weather_test.c" "$S/weather.c" "$S/conf.c" &
A=$!
cc $F -o "$OUT/render" "$H/render.c" "$S/saver_draw.c" "$S/vg.c" "$S/weather.c" "$S/fb.c" "$S/mouse.c" "$S/uitheme.c" "$S/conf.c" "$S/brand.c"
wait $A
"$OUT/weather_test"
"$OUT/render" "$OUT/pictures" > "$OUT/render.txt" || { cat "$OUT/render.txt"; echo "screen savers: FAILED"; exit 1; }
if command -v magick >/dev/null 2>&1; then
  for f in "$OUT/pictures"/*.ppm; do magick "$f" "${f%.ppm}.png" & done
  wait
fi
echo "screen savers: $(ls "$OUT/pictures"/*.ppm | wc -l) pictures in $OUT/pictures"
