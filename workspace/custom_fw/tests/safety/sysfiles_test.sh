#!/bin/sh
# sysfiles_test.sh - the mods' edits of boot and system files (docs/RECOVERY.md
# U8, B4, B16): inittab, mdev.conf, passwd, shadow and the font backup are
# replaced only by a checked, synced new file.
#
#   sh tests/safety/sysfiles_test.sh [MODS_DIR]
#
# Runs the real install/uninstall scripts with every absolute path moved under
# a new temporary root, and sync, killall and umount replaced by no-ops, so it
# touches nothing outside that root. Meant for a throwaway container or the
# emulator (BusyBox), e.g.
#   podman run --rm --network none -v "$PWD:/w:ro" localhost/dsomod-env \
#     sh /w/tests/safety/sysfiles_test.sh /w/mods
M=${1:-$(cd "$(dirname "$0")/../../mods" && pwd)}
R=$(mktemp -d)
fail=0
ok()  { echo "ok   $*"; }
bad() { echo "FAIL $*"; fail=1; }

# copy SCRIPT with its absolute paths moved under $R
moved() {
  sed -e "s#\\([ =\"'(;]\\)/\\(etc\\|usr\\|lib\\|dso\\|tmp\\|proc\\|mnt\\)/#\\1$R/\\2/#g" \
      -e "s#^/\\(etc\\|usr\\|lib\\|dso\\|tmp\\|proc\\|mnt\\)/#$R/\\1/#" "$1" > "$R/run.sh"
}
# run a mod script (sourced, as the installer does) in a subshell
run() {
  moved "$1"
  ( sync() { :; }; killall() { :; }; umount() { :; }; cd "$R" && . "$R/run.sh" ) > "$R/out.txt" 2>&1
}

fresh() {
  rm -rf "$R/etc" "$R/dso"
  mkdir -p "$R/etc/dsomod" "$R/etc/init.d" "$R/etc/acm_module" "$R/dso/app/font"
  printf '::sysinit:/etc/init.d/rcS\nttyS0::respawn:/sbin/getty -L ttyS0 115200 vt100\n' > "$R/etc/inittab"
  printf 'sd[a-z].*\t0:0\t0660\t*/etc/mdev/mount.sh\nwlan[0-9]\t0:0\t0660\t@/etc/mdev/mount.sh\n' > "$R/etc/mdev.conf"
  printf 'root:x:0:0:root:/root:/bin/sh\nadmin:x:0:0:dsomod admin:/root:/bin/sh\n' > "$R/etc/passwd"
  printf 'root:*:1:0:99999:7:::\nadmin:*::0:99999:7:::\n' > "$R/etc/shadow"
  chmod 644 "$R/etc/inittab" "$R/etc/mdev.conf" "$R/etc/passwd"
  chmod 600 "$R/etc/shadow"
  printf 'stock font' > "$R/dso/app/font/lan_english.so"
}
mode() { ls -l "$1" | cut -c1-10; }

# --- 10-usb-console
fresh
run "$M/10-usb-console/install.sh"
grep -q 'ttyGS0' "$R/etc/inittab" && grep -q '^::sysinit:' "$R/etc/inittab" \
  && ok "usb-console install: getty on ttyGS0 added" || bad "usb-console install: $(cat "$R/out.txt")"
[ "$(mode "$R/etc/inittab")" = "-rw-r--r--" ] && ok "inittab keeps its mode" || bad "inittab mode $(mode "$R/etc/inittab")"
[ -e "$R/etc/inittab.new" ] && bad "inittab.new left over" || ok "no inittab.new left"
n=$(grep -c ttyGS0 "$R/etc/inittab")
run "$M/10-usb-console/install.sh"
[ "$(grep -c ttyGS0 "$R/etc/inittab")" = "$n" ] && ok "usb-console install again: no second line" || bad "second ttyGS0 line"
run "$M/10-usb-console/uninstall.sh"
! grep -q 'ttyGS0' "$R/etc/inittab" && grep -q '^::sysinit:' "$R/etc/inittab" && [ ! -d "$R/etc/acm_module" ] \
  && ok "usb-console uninstall: getty removed, the rest kept" || bad "usb-console uninstall: $(cat "$R/out.txt")"
# the console was off before the install (usb-console.off): the line goes
fresh
echo 'console::respawn:/sbin/getty -L ttyGS0 0 linux' >> "$R/etc/inittab"
: > "$R/etc/dsomod/usb-console.off"; : > "$R/etc/init.d/S30_usb_serial.sh"; : > "$R/etc/acm_module/acm_gadget.sh"
run "$M/10-usb-console/install.sh"
! grep -q 'ttyGS0' "$R/etc/inittab" && grep -q '^::sysinit:' "$R/etc/inittab" \
  && ok "usb-console install with the console off: getty removed" || bad "console off: $(cat "$R/out.txt")"
# a damaged inittab (no sysinit line) is not replaced by an edited copy of itself
fresh
printf 'garbage\nconsole::respawn:/sbin/getty -L ttyGS0 0 linux\n' > "$R/etc/inittab"
: > "$R/etc/dsomod/usb-console.off"
run "$M/10-usb-console/install.sh"
grep -q 'ttyGS0' "$R/etc/inittab" && grep -q 'looked wrong' "$R/out.txt" && [ ! -e "$R/etc/inittab.new" ] \
  && ok "an edit without a sysinit line is refused, the old file stays" || bad "refusal: $(cat "$R/out.txt")"

# --- 70-network mdev.conf
fresh
run "$M/70-network/install.sh"
head -1 "$R/etc/mdev.conf" | grep -q '^# dsomod 70-network' && grep -q '^sd\[a-z\]' "$R/etc/mdev.conf" \
  && ok "network install: wlan rule in front of mdev.conf" || bad "mdev install: $(cat "$R/out.txt")"
[ "$(mode "$R/etc/mdev.conf")" = "-rw-r--r--" ] && ok "mdev.conf keeps its mode" || bad "mdev.conf mode"
lines=$(wc -l < "$R/etc/mdev.conf")
run "$M/70-network/install.sh"
[ "$(wc -l < "$R/etc/mdev.conf")" = "$lines" ] && ok "network install again: no second rule" || bad "second rule"
run "$M/70-network/uninstall.sh"
! grep -q 'dsomod' "$R/etc/mdev.conf" && [ "$(wc -l < "$R/etc/mdev.conf")" = 2 ] \
  && ok "network uninstall: mdev.conf as before" || bad "mdev uninstall: $(cat "$R/etc/mdev.conf")"
# passwd / shadow: our admin goes, root stays, shadow stays 600
fresh
sed -i 's/^admin:x:0:0:dsomod admin:/admin:x:0:0:dsomod admin:/' "$R/etc/passwd"
run "$M/70-network/uninstall.sh"
! grep -q '^admin:' "$R/etc/passwd" && grep -q '^root:' "$R/etc/passwd" \
  && ok "network uninstall: admin removed from passwd" || bad "passwd: $(cat "$R/out.txt")"
! grep -q '^admin:' "$R/etc/shadow" && grep -q '^root:' "$R/etc/shadow" \
  && ok "network uninstall: admin removed from shadow" || bad "shadow"
[ "$(mode "$R/etc/shadow")" = "-rw-------" ] && ok "shadow stays 600" || bad "shadow mode $(mode "$R/etc/shadow")"
# an admin line that is not ours is left alone
fresh
sed -i 's/dsomod admin/someone/' "$R/etc/passwd"
run "$M/70-network/uninstall.sh"
grep -q '^admin:' "$R/etc/passwd" && ok "an admin that is not ours stays" || bad "foreign admin removed"

# --- 40-small-english-font
fresh
run "$M/40-small-english-font/preinstall.sh"
[ "$(cat "$R/dso/app/font/lan_english.so.dsomod_bak" 2>/dev/null)" = "stock font" ] \
  && ok "font: stock copy kept" || bad "font backup: $(cat "$R/out.txt")"
printf 'small font' > "$R/dso/app/font/lan_english.so"
run "$M/40-small-english-font/preinstall.sh"
[ "$(cat "$R/dso/app/font/lan_english.so.dsomod_bak")" = "stock font" ] \
  && ok "font: a second install keeps the stock copy" || bad "font backup overwritten"
run "$M/40-small-english-font/uninstall.sh"
[ "$(cat "$R/dso/app/font/lan_english.so")" = "stock font" ] && [ ! -e "$R/dso/app/font/lan_english.so.dsomod_bak" ] \
  && ok "font uninstall: stock font back" || bad "font uninstall"
# an empty copy (power cut) is never put back
printf 'small font' > "$R/dso/app/font/lan_english.so"; : > "$R/dso/app/font/lan_english.so.dsomod_bak"
run "$M/40-small-english-font/uninstall.sh"
[ "$(cat "$R/dso/app/font/lan_english.so")" = "small font" ] && ok "font uninstall: an empty copy is not put back" \
  || bad "empty font copy put back"

rm -rf "$R"
[ $fail = 0 ] && echo "all passed" || echo "FAILED"
exit $fail
