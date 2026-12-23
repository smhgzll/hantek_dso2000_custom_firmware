#!/bin/sh
# build.sh: aac.wasm.gz, the web page's decoder for DAB+ sound, out of FAAD2's
# sources in this folder. Needs podman (Debian 12's clang and lld, once from the
# network); the result does not depend on the computer. Only needed after a change
# of aacweb.c or libc.c: aac.wasm.gz is in the repository.
set -e
cd "$(dirname "$0")"
podman image exists localhost/dsomod-wasm || printf '%s\n' 'FROM docker.io/library/debian:12-slim' \
  'RUN apt-get update && apt-get install -y --no-install-recommends clang lld && rm -rf /var/lib/apt/lists/*' | podman build -t localhost/dsomod-wasm -
podman run --rm --network=none --security-opt label=disable -v "$PWD":/w -w /w localhost/dsomod-wasm sh -c '
set -e
mkdir /b && tar -xzf faad2-2.11.2.tar.gz -C /b && F=/b/faad2-2.11.2
clang --target=wasm32 -Os -flto -w -nostdlib -ffreestanding -fno-builtin-memcpy -fno-builtin-memset -mbulk-memory -Iinc \
  -DHAVE_STDINT_H -DHAVE_STRING_H -DHAVE_MEMCPY -DHAVE_LRINTF -DSTDC_HEADERS -DNDEBUG -DPACKAGE_VERSION="\"2.11.2\"" \
  -I$F/include -I$F/libfaad -Wl,--no-entry -Wl,--lto-O3 -Wl,--strip-all -Wl,-z,stack-size=131072 -Wl,--allow-undefined \
  -o /b/aac.wasm aacweb.c libc.c $F/libfaad/*.c
gzip -9 -n -c /b/aac.wasm > aac.wasm.gz'
ls -l aac.wasm.gz
