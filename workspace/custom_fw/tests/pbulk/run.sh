#!/bin/sh
# run.sh OUTDIR: how the fast reader of the FPGA's memory decides between its
# ways (src/dsomod/pbulk.c: mark(), pbulk_check(), pbulk_unsure()), with a
# made-up port under it.
set -e
OUT=${1:?usage: run.sh OUTDIR}
T=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$OUT"
sed -n '/^static uint32_t mark(/,/^}/p; /^HIDDEN int pbulk_check(/,/^}/p; /^HIDDEN int pbulk_unsure(/p' "$T/src/dsomod/pbulk.c" > "$OUT/check_cut.h"
[ "$(grep -c '^HIDDEN\|^static uint32_t mark' "$OUT/check_cut.h")" = 3 ] || { echo "pbulk.c has other functions now"; exit 1; }
cc -O2 -Wall -Wextra -fsanitize=undefined -fsanitize-undefined-trap-on-error -I"$OUT" -o "$OUT/check_host" "$T/tests/pbulk/check_host.c"
"$OUT/check_host"
