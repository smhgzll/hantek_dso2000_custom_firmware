#!/bin/sh
# run.sh OUTDIR: the DAB decoder (src/dsomod/dab.c) on made-up blocks (dab_host
# test, four parts side by side) and on nonsense (fuzz), the sound of a station
# (dabsnd.c) in the same two ways (snd_host, fuzz_snd), then its screens in every theme of the
# 60-dsomod mod as pictures into OUTDIR/THEME (PPM, and PNG when ImageMagick
# is there). Look at them by eye; keep them out of the repository.
set -e
OUT=${1:?usage: run.sh OUTDIR}
T=$(cd "$(dirname "$0")/../.." && pwd)
S=$T/src/dsomod
H=$T/tests/dab
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
PURE="$S/dab.c $S/rds.c $S/sdr.c $S/fmh.c $S/spec_dsp.c $S/sfft.c"
cc -O2 -Wall -Wextra -Wno-missing-field-initializers -fsanitize=undefined -fsanitize-undefined-trap-on-error -o "$OUT/dab_host" "$H/dab_host.c" $PURE -lm
cc -O2 -Wall -Wextra -D_GNU_SOURCE -fsanitize=undefined -fsanitize-undefined-trap-on-error -o "$OUT/fuzz" "$H/fuzz.c" $PURE -lm
cc -O2 -Wall -Wextra -Wno-missing-field-initializers -fsanitize=undefined -fsanitize-undefined-trap-on-error -o "$OUT/snd_host" "$H/snd_host.c" "$S/dabsnd.c" $PURE -lm
cc -O2 -Wall -Wextra -D_GNU_SOURCE -fsanitize=undefined -fsanitize-undefined-trap-on-error -o "$OUT/fuzz_snd" "$H/fuzz_snd.c" $PURE -lm
P=
"$OUT/fuzz" > "$OUT/part8.txt" & P="$P $!"
"$OUT/fuzz_snd" > "$OUT/part9.txt" & P="$P $!"
for i in 0 1 2 3; do "$OUT/dab_host" test $i > "$OUT/part$i.txt" & P="$P $!"; "$OUT/snd_host" test $i > "$OUT/part$((i + 4)).txt" & P="$P $!"; done
BAD=0
for p in $P; do wait "$p" || BAD=1; done
cat "$OUT"/part?.txt
[ $BAD = 0 ] || { echo "dab_host, snd_host or fuzz: FAILED"; exit 1; }
ROOT=$OUT/root
mkdir -p "$ROOT/etc/dsomod/themes" "$ROOT/usr/share/dsomod/themes"
cp "$T"/mods/60-dsomod/rootfs/usr/share/dsomod/themes/*.theme "$ROOT/usr/share/dsomod/themes/"
cc -O2 -Wall -Wextra -D_GNU_SOURCE -Wno-unused-parameter -Wno-missing-field-initializers -I"$S" \
  -DUI_THEME_ROOT="\"$ROOT\"" -o "$OUT/ui_render" "$H/ui_render.c" "$S/dab_ui.c" $PURE \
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
