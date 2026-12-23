#!/bin/sh
# run.sh OUTDIR: the receiver's arithmetic on made-up stations (sdr_host
# test), then its screens in every theme of the 60-dsomod mod as pictures
# into OUTDIR/THEME (PPM, and PNG when ImageMagick is there). Look at them by
# eye; keep them out of the repository.
set -e
OUT=${1:?usage: run.sh OUTDIR}
T=$(cd "$(dirname "$0")/../.." && pwd)
S=$T/src/dsomod
H=$T/tests/sdr
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
ROOT=$OUT/root
mkdir -p "$ROOT/etc/dsomod/themes" "$ROOT/usr/share/dsomod/themes"
cp "$T"/mods/60-dsomod/rootfs/usr/share/dsomod/themes/*.theme "$ROOT/usr/share/dsomod/themes/"
cc -O2 -Wall -Wextra -fsanitize=undefined -fsanitize-undefined-trap-on-error -o "$OUT/sdr_host" "$H/sdr_host.c" \
  "$S/sdr.c" "$S/fmh.c" "$S/rds.c" "$S/spec_dsp.c" "$S/sfft.c" -lm
"$OUT/sdr_host" test
cc -O2 -Wall -Wextra -fsanitize=undefined -fsanitize-undefined-trap-on-error -o "$OUT/gen_host" "$H/gen_host.c" -lm
"$OUT/gen_host"
cc -O2 -Wall -Wextra -fsanitize=undefined -fsanitize-undefined-trap-on-error -I"$S" -o "$OUT/rdec_host" "$H/rdec_host.c" -lm
"$OUT/rdec_host"
cc -O2 -Wall -Wextra -fsanitize=undefined -fsanitize-undefined-trap-on-error -I"$S" -o "$OUT/rtl_fake" "$H/rtl_fake.c" "$T/src/rtlsdr/tuner_r82xx.c" "$S/spec_dsp.c" "$S/sfft.c" -lm 2>"$OUT/rtl_fake.txt" || { cat "$OUT/rtl_fake.txt"; exit 1; }
"$OUT/rtl_fake"
cc -O2 -Wall -Wextra -D_GNU_SOURCE -Wno-unused-parameter -Wno-missing-field-initializers -I"$S" \
  -DUI_THEME_ROOT="\"$ROOT\"" -o "$OUT/ui_render" "$H/ui_render.c" "$S/sdr_ui.c" "$S/sdr_band.c" "$S/sdr.c" "$S/fmh.c" "$S/rds.c" "$S/spec_dsp.c" "$S/sfft.c" \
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
