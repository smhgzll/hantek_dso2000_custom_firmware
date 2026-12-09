#!/bin/sh
# Plugin signatures on the host (plugsig.c, docs/PLUGINS.md#signatures):
#   sh tests/platform/plugsig_test.sh [BUILD_DIR]
# Builds the PC's tool plugin-sign, signs copies of the example plugins and
# checks: a good signature; the manifest's SHA-512 against sha512sum; the
# signature against OpenSSL's Ed25519 (when openssl has it); and that every
# change after signing is caught.
set -e
T=$(cd "$(dirname "$0")" && pwd)
S=$T/../../src/dsomod
P=$T/../../../plugins
B=${1:-$(mktemp -d)}
mkdir -p "$B"
HOSTCC=${HOSTCC:-gcc}
$HOSTCC -O2 -w -c -o "$B/tweetnacl.o" "$S/tweetnacl.c"
$HOSTCC -O2 -Wall -Wextra -DPLUGSIG_MAIN -o "$B/plugin-sign" "$S/plugsig.c" "$B/tweetnacl.o"
PS=$B/plugin-sign
W=$B/work
rm -rf "$W"
mkdir -p "$W/keys"
fails=0
ok()   { printf '%-58s ok\n' "$1"; }
bad()  { printf '%-58s FAILED\n' "$1"; fails=$((fails + 1)); }
expect() {      # expect RC TEXT -- command...: its exit code and a word of its output
    want=$1 word=$2 what=$3; shift 4
    out=$("$@" 2>&1) && rc=0 || rc=$?
    if [ "$rc" = "$want" ] && printf '%s' "$out" | grep -q -- "$word"; then ok "$what"; else bad "$what ($rc: $out)"; fi
}

$PS keygen "$W/keys/one" >/dev/null
$PS keygen "$W/keys/two" >/dev/null
[ "$(stat -c %a "$W/keys/one.key")" = 600 ] && ok "keygen: the secret key file is mode 600" || bad "keygen: key mode"
expect 1 "" "keygen refuses to overwrite a key" -- $PS keygen "$W/keys/one"

for n in hello pulse; do
    cp -r "$P/$n" "$W/$n"
    expect 0 "signed" "sign $n" -- $PS sign "$W/keys/one.key" "$W/$n"
    expect 0 "good: signed by" "$n: good signature with its key" -- $PS verify "$W/$n" "$W/keys/one.pub"
    expect 1 "not one of the keys" "$n: refused for another key" -- $PS verify "$W/$n" "$W/keys/two.pub"
done
expect 1 "not signed" "an unsigned folder" -- $PS verify "$P/hello"

# the manifest's hashes are SHA-512 of the files
$PS manifest "$W/hello" > "$W/manifest"
n=0; m=0
while read -r x h f; do
    [ "$x" = dsomod-plugin-manifest ] && continue
    n=$((n + 1))
    [ "$(sha512sum "$W/hello/$f" | cut -d' ' -f1)" = "$h" ] && m=$((m + 1))
done < "$W/manifest"
[ "$n" -gt 0 ] && [ "$n" = "$m" ] && ok "manifest: $n files, SHA-512 as sha512sum" || bad "manifest hashes ($m of $n)"
[ "$(sed -n 2p "$W/manifest" | cut -c1)" = x ] && ok "manifest: bin/hello marked a program" || bad "manifest: x flag"

# the signature, checked by OpenSSL's own Ed25519
if openssl version >/dev/null 2>&1; then
    pk=$(sed -n 's/^key ed25519 //p' "$W/hello/plugin.sig")
    sg=$(sed -n 's/^sig //p' "$W/hello/plugin.sig")
    printf '302a300506032b6570032100%s' "$pk" | xxd -r -p > "$W/pub.der"
    printf '%s' "$sg" | xxd -r -p > "$W/sig.bin"
    if openssl pkeyutl -verify -pubin -inkey "$W/pub.der" -keyform DER -rawin -in "$W/manifest" -sigfile "$W/sig.bin" >/dev/null 2>&1; then
        ok "OpenSSL verifies the signature (Ed25519)"
    elif openssl list -public-key-algorithms 2>/dev/null | grep -qi ed25519; then
        bad "OpenSSL does not verify the signature"
    else
        echo "(OpenSSL without Ed25519: that check skipped)"
    fi
fi

# every change after signing is caught
tamper() {      # tamper NAME COMMAND...: on a fresh signed copy
    what=$1; shift
    rm -rf "$W/t"
    cp -r "$W/hello" "$W/t"
    (cd "$W/t" && "$@")
    expect 1 "BAD" "caught: $what" -- $PS verify "$W/t" "$W/keys/one.pub"
}
tamper "a changed byte" sed -i 's/Hello/Hallo/' bin/hello
tamper "a file added" sh -c 'echo x > extra'
tamper "a file removed" rm www/web.js
tamper "a file renamed" mv menu menu2
tamper "a file made a program" chmod +x plugin.conf
tamper "a symlink added" ln -s /etc/passwd link
tamper "the key swapped (another key's valid sig)" sh -c "
    $PS sign '$W/keys/two.key' . >/dev/null
    sed -i 's/^key ed25519 .*/key ed25519 $(sed -n 's/^key ed25519 //p' "$W/hello/plugin.sig")/' plugin.sig"
tamper "a damaged signature line" sed -i 's/^sig ....../sig 000000/' plugin.sig
tamper "a short signature line" sed -i 's/^sig \(.\{20\}\).*/sig \1/' plugin.sig
rm -rf "$W/t"; cp -r "$W/hello" "$W/t"; chmod -x "$W/t/bin/hello"
expect 0 "good" "bin/ files count as programs without the x bit (FAT)" -- $PS verify "$W/t" "$W/keys/one.pub"
# a folder signed by "two" with "one" not given: valid, key not trusted
rm -rf "$W/t"; cp -r "$P/hello" "$W/t"; $PS sign "$W/keys/two.key" "$W/t" >/dev/null
expect 1 "not one of the keys" "signed by another key: not trusted" -- $PS verify "$W/t" "$W/keys/one.pub"

if [ "$fails" = 0 ]; then echo "plugsig: PASS"; else echo "plugsig: $fails FAILED"; exit 1; fi
