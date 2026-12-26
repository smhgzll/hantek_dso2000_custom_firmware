#!/bin/sh
# run.sh OUTDIR: the TV screen's decoders on a PC.
#  - tv_host: the PAL TV decoder (src/dsomod/tv.c) on a made-up station, sampled
#    in runs as the roll ring gives them;
#  - cv_host: composite video (src/dsomod/cvbs.c), 28 made-up signals: PAL, NTSC,
#    SECAM and black and white, broadcast timing and home computers', with noise,
#    hum, a wrong level;
#  - cv_fuzz: the same decoder with noise, square waves and broken video;
#  - tv_live: the screen's job (src/dsomod/tv_job.c) with a stream in real time
#    and a decoder as slow as a scope's.
# Then their pictures as PPM files into OUTDIR (PNG too when ImageMagick is there).
# Look at them by eye; keep them out of the repository.
set -e
OUT=${1:?usage: run.sh OUTDIR}
T=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$OUT/live"
OUT=$(cd "$OUT" && pwd)
W="-O2 -Wall -Wextra -Wno-missing-field-initializers"
U="-fsanitize-undefined-trap-on-error -fsanitize=undefined"
cc $W $U -o "$OUT/tv_host" "$T/tests/tv/tv_host.c" "$T/src/dsomod/tv.c" -lm &
cc $W $U -o "$OUT/cv_host" "$T/tests/tv/cv_host.c" "$T/src/dsomod/cvbs.c" -lm &
cc $W $U,bounds,float-cast-overflow -o "$OUT/cv_fuzz" "$T/tests/tv/cv_fuzz.c" "$T/src/dsomod/cvbs.c" -lm &
cc $W $U -Wno-unused-function -DDSOMOD_VERSION='"test"' -I"$T/src/dsomod" -o "$OUT/tv_live" "$T/tests/tv/tv_live.c" "$T/src/dsomod/tv.c" "$T/src/dsomod/cvbs.c" -lm &
wait
for f in tv_host cv_host cv_fuzz tv_live; do [ -x "$OUT/$f" ] || { echo "$f was not built"; exit 1; }; done

# (with set -e a program that fails would end its subshell before the result is written, and the one of an earlier run
# would be read: so nothing old is left, and the result is taken with ||)
rm -f "$OUT"/*.rc
# side by side, four programs at a time; the live cases by themselves afterwards: they run against the clock
(TV_PPMDIR="$OUT" "$OUT/tv_host" test > "$OUT/tv_host.txt" 2>&1 && echo 0 > "$OUT/tv_host.rc" || echo 1 > "$OUT/tv_host.rc") &
seq 0 $(($("$OUT/cv_host" list | wc -l) - 1)) | xargs -P 3 -I{} sh -c '"$1/cv_host" test "$2" > "$1/cv_$2.txt" 2>&1; echo $? > "$1/cv_$2.rc"' sh "$OUT" {}
wait
n=$("$OUT/tv_live" list)
for i in 1 2; do ("$OUT/cv_fuzz" $i 12 > "$OUT/fuzz_$i.txt" 2>&1 && echo 0 > "$OUT/fuzz_$i.rc" || echo 1 > "$OUT/fuzz_$i.rc") & done
i=0
while [ $i -lt "$n" ]; do
  ("$OUT/tv_live" $i "$OUT/live" > "$OUT/live_$i.txt" 2>&1 && echo 0 > "$OUT/live_$i.rc" || echo 1 > "$OUT/live_$i.rc") &
  i=$((i + 1))
done
wait
bad=0
for f in tv_host $(cd "$OUT" && ls cv_*.rc | sed 's/\.rc$//' | sort -t_ -k2n) fuzz_1 fuzz_2 $(cd "$OUT" && ls live_*.rc | sed 's/\.rc$//'); do
  cat "$OUT/$f.txt"
  [ "$(cat "$OUT/$f.rc" 2>/dev/null)" = 0 ] || { echo "FAILED: $f"; bad=$((bad + 1)); }
done
"$OUT/cv_host" pic 0 "$OUT/video_pal.ppm" > /dev/null
if command -v magick >/dev/null 2>&1; then
  for f in "$OUT"/*.ppm; do magick "$f" "${f%.ppm}.png"; done
fi
echo "$bad failed"
[ $bad = 0 ]
