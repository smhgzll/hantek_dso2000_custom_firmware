#!/bin/sh
# Host tests of the platform parts of dsomod (no scope, no emulator):
#   sh tests/platform/run_host_tests.sh [BUILD_DIR]
# Builds each test with the host's gcc into BUILD_DIR (default: a new
# temporary directory) and runs it.
set -e
T=$(cd "$(dirname "$0")" && pwd)
S=$T/../../src/dsomod
B=${1:-$(mktemp -d)}
mkdir -p "$B"
HOSTCC=${HOSTCC:-gcc}
$HOSTCC -Wall -Wextra -O1 -o "$B/netacl_test" "$T/netacl_test.c" "$S/netacl.c"
"$B/netacl_test"
sh "$T/plugsig_test.sh" "$B/plugsig"
