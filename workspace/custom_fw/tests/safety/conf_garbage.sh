#!/bin/sh
# conf_garbage.sh save|garbage|empty|restore - dsomod's settings files damaged
# on purpose, for safety.py's "conf" test (docs/RECOVERY.md B8). Runs in the
# emulator as root.
#   save     keeps the present files in /root/confsafe
#   garbage  every file: binary bytes, each of its keys with a binary value,
#            a huge number, nothing, no "=", spaces, a hex number; a key it
#            does not know, lines with only "=", a 5000-character line, a
#            section header, more binary bytes. A menu file with broken items.
#   empty    every file empty
#   restore  the saved files back, the ones that were not there removed
# The garbage is the same every time (bytes of /bin/busybox).
D=/etc/dsomod
B=/root/confsafe
FILES="arb.conf bode.conf colors.conf curve.conf dsomod.conf features.conf la.conf logger.conf
mqtt.conf network.conf oc.conf plugins.conf scpi_auth.conf theme.conf boot/count usbnet_mac
web_password menu.d/99-garbage.menu"
bytes() { dd if=/bin/busybox bs=1 skip="$1" count="$2" 2>/dev/null; }

garbage() {   # FILE
  k=$(sed -n 's/^[[:space:]]*\([A-Za-z0-9_]*\)[[:space:]]*=.*/\1/p' "$B/$1" 2>/dev/null | sort -u)
  bytes 8192 400; echo
  for x in $k BOGUS_KEY; do
    printf '%s=' "$x"; bytes 20000 60 | tr -d '\n' | tr -d '\000'; echo
    printf '%s=-99999999999999999999\n%s=\n%s\n  %s  =  1e999\n%s=0x7fffffff\n' "$x" "$x" "$x" "$x" "$x"
  done
  case "$1" in *.menu)
    printf 'item\nmenu = utility_menu.xml\ntype = choice\ntext = '; head -c 300 /dev/zero | tr '\0' 'M'; echo
    printf 'exec =\nitem\nmenu = no_such_menu.xml\ntype = ???\nitem\nitem\nmenu =\ntype = button\n'
    printf 'text = x\nexec = /no/such/program\nitem\nmenu = utility_menu.xml\ntype = apps\n'
    printf 'text =\nfeature = NO_SUCH_FEATURE\n' ;;
  esac
  printf '=\n==\n\r\n[section]\n\t\n'
  head -c 5000 /dev/zero | tr '\0' 'A'; echo
  bytes 30000 300
}

case "$1" in
save)
  rm -rf $B; mkdir -p $B; : > $B/absent
  for f in $FILES; do
    if [ -e $D/$f ]; then mkdir -p "$(dirname $B/$f)"; cp -p $D/$f $B/$f; else echo "$f" >> $B/absent; fi
  done
  echo "saved $(find $B -type f | grep -vc absent) files" ;;
garbage|empty)
  [ -d $B ] || { echo "save first"; exit 1; }
  for f in $FILES; do
    mkdir -p "$(dirname $D/$f)"
    if [ "$1" = garbage ]; then garbage "$f" > $D/$f; else : > $D/$f; fi
  done
  sync
  echo "$1: $(echo $FILES | wc -w) files" ;;
restore)
  [ -d $B ] || { echo "nothing saved"; exit 1; }
  for f in $FILES; do
    if grep -qx "$f" $B/absent; then rm -f $D/$f; else cp -p $B/$f $D/$f; fi
  done
  sync; rm -rf $B
  echo restored ;;
*) echo "usage: conf_garbage.sh save|garbage|empty|restore" >&2; exit 2 ;;
esac
