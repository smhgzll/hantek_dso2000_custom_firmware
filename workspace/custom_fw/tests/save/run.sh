#!/bin/sh
# run.sh - make test-save: the files of the Save to USB key and of Save CSV (src/dsomod/savefmt.h)
set -e
cd "$(dirname "$0")/../.."
B=build/tests-save; mkdir -p $B
cc -O2 -Wall -Wextra -Wno-unused-function -Wno-cast-function-type -Isrc/dsomod -o $B/save_test tests/save/save_test.c -lz -lm
$B/save_test $B
python3 -I tests/save/read_back.py $B
