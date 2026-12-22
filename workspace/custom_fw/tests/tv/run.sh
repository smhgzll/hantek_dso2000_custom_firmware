#!/bin/sh
# run.sh OUTDIR: the PAL TV decoder (src/dsomod/tv.c) on a made-up station,
# sampled in runs as the roll ring gives them (tv_host test), then its
# pictures as PPM files into OUTDIR (PNG too when ImageMagick is there).
# Look at them by eye; keep them out of the repository.
set -e
OUT=${1:?usage: run.sh OUTDIR}
T=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
cc -O2 -Wall -Wextra -Wno-missing-field-initializers -fsanitize=undefined -fsanitize-undefined-trap-on-error -o "$OUT/tv_host" \
  "$T/tests/tv/tv_host.c" "$T/src/dsomod/tv.c" -lm
TV_PPMDIR="$OUT" "$OUT/tv_host" test
if command -v magick >/dev/null 2>&1; then
  for f in "$OUT"/*.ppm; do magick "$f" "${f%.ppm}.png"; done
fi
